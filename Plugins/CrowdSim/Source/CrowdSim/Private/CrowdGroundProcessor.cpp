#include "CrowdGroundProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdGroundFragment.h"
#include "CrowdLiftRiderTag.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "NavigationSystem.h"
#include "WaypointHandlerSubsystem.h"
#include "HAL/IConsoleManager.h"

namespace CrowdGround {
	// Off: every agent's ground is looked up every frame, standing or not (as before CanKeepCrowdGround), to measure what
	// keeping it saves (profiling)
	TAutoConsoleVariable<bool> CVarKeepStandingGround(TEXT("crowd.perf.GroundKeepStanding"), true,
		TEXT("Agents standing where their ground was found keep it without a navmesh query (0: query every agent every frame, for profiling)"));

	// A nearest navmesh point closer than this (cm) to where the agent last was can't be past an obstacle: an obstacle's
	// navmesh hole is at least two agent radii (80 cm) wide. Agents sliding along a wall skip the raycast
	constexpr double ObstacleCheckDistance{ 50. };

	// An agent brought back onto the navmesh is put this far (cm) inside its edge, not on it, so UCrowdCollisionProcessor's
	// wall test sees which side it's on
	constexpr double InsideMargin{ 0.1 };
}

FCrowdGroundStep StepCrowdGround(FCrowdGroundFragment& Ground, const FVector& Location, float DeltaTime,
	const FCrowdGroundLimits& Limits, const FCrowdGroundQueries& Queries) {
	FCrowdGroundStep Step;
	FVector OnNavmesh;

	if (!Ground.bHasGround) {
		// Ground not known: look around the engine's height. None under the agent: leave it alone
		if (!Queries.Project(Location, FVector(1., 1., Limits.GroundSearchHeight), OnNavmesh)) return Step;
	}
	else {
		// Searched at last frame's ground height, not the engine's, which can be far off on a ramp (see UCrowdGroundProcessor)
		// and would find the top of a wall the agent was pushed into
		const FVector Probe{ Location.X, Location.Y, Ground.LastGround.Z };
		const FVector UnderExtent{ 1., 1., Limits.StepSearchHeight };

		if (Queries.Project(Probe, UnderExtent, OnNavmesh)) {
			// On the navmesh, or up to 1 cm off its edge (steering presses agents into walls): the nearest point is on the edge
			// then, so it's put just inside it like an agent brought back from further out
			const FVector Off{ (Probe - OnNavmesh) * FVector(1., 1., 0.) };
			if (!Off.IsNearlyZero(UE_KINDA_SMALL_NUMBER)) OnNavmesh -= Off.GetSafeNormal2D() * CrowdGround::InsideMargin;
		}
		else if (Queries.Project(Probe, FVector(Limits.MaxPullBack, Limits.MaxPullBack, Limits.StepSearchHeight), OnNavmesh)) {
			// Off the navmesh: pushed into a wall or off an edge. The nearest point on it slides the agent along the wall,
			// but past more than half a thin barrier's hole the nearest point is on its far side. Then the agent goes back to
			// where it left the navmesh. Not when its last ground is off the navmesh itself (a wall was placed on it, and the
			// raycast would stop where it starts): then the nearest point is the way out
			const bool bFarFromLast{ FVector::Dist2D(OnNavmesh, Ground.LastGround) > CrowdGround::ObstacleCheckDistance };
			FVector Unused;
			FVector Hit;
			if (bFarFromLast && Queries.Project(Ground.LastGround, UnderExtent, Unused)
				&& Queries.Raycast(Ground.LastGround, OnNavmesh, Hit)) {
				// Raycast towards the agent: it leaves the navmesh (the agent is off it), at the edge it was pushed over
				if (Queries.Raycast(Ground.LastGround, Probe, Hit)) OnNavmesh = Hit;
				else OnNavmesh = Ground.LastGround;
			}
			Step.Out = (Probe - OnNavmesh).GetSafeNormal2D();
			OnNavmesh -= Step.Out * CrowdGround::InsideMargin;
		}
		else {
			// Too far out (or its navmesh tile is being rebuilt): hold it on last frame's floor. For long, its floor has gone:
			// look for its ground from scratch next frame
			Ground.LostTime += DeltaTime;
			if (Ground.LostTime >= Limits.LostGroundTimeout) Ground.bHasGround = false;
			Step.bMove = true;
			Step.Location = Probe;
			return Step;
		}
	}

	// The height is set exactly, not smoothed: the engine pulls it back towards the path every frame before this runs, so
	// smoothing here would leave agents settled part way up. The navmesh surface is continuous
	Ground.LastGround = OnNavmesh;
	Ground.LostTime = 0.f;
	Ground.bHasGround = true;
	Step.bMove = true;
	Step.Location = OnNavmesh;
	return Step;
}

namespace CrowdGround {
	// Its ground was found on the navmesh, not held where it was lost
	bool IsOnFoundGround(const FCrowdGroundFragment& Ground) {
		return Ground.bHasGround && Ground.LostTime == 0.f;
	}
}

bool CanKeepCrowdGround(const FCrowdGroundFragment& Ground, const FVector& Location, int32 NavGeneration) {
	// Moved by less than this (cm) across: where its ground was found. Put exactly there, so anything that moved it moved
	// it by more
	constexpr double StillDistanceSquared{ 0.01 * 0.01 };
	return NavGeneration != INDEX_NONE && CrowdGround::IsOnFoundGround(Ground) && Ground.GroundNavGeneration == NavGeneration
		&& FVector::DistSquared2D(Location, Ground.LastGround) <= StillDistanceSquared;
}

void RecordCrowdGroundGeneration(FCrowdGroundFragment& Ground, int32 NavGeneration) {
	Ground.GroundNavGeneration = CrowdGround::IsOnFoundGround(Ground) ? NavGeneration : INDEX_NONE;
}

void RemoveOutwardVelocity(FVector& Velocity, const FVector& Out) {
	const double Outwards{ Velocity | Out };
	if (Outwards > 0.) Velocity -= Out * Outwards;
}

UCrowdGroundProcessor::UCrowdGroundProcessor() : EntityQuery(*this) {
	// Navmesh queries need the game thread: the Dynamic navmesh swaps in rebuilt tiles there
	bRequiresGameThreadExecution = true;

	// Last word on position: after the engine's movement and height smoothing and after agents are pushed apart
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	ExecutionOrder.ExecuteAfter.Add(TEXT("MassNavigationSmoothHeightProcessor"));
	ExecutionOrder.ExecuteAfter.Add(TEXT("CrowdCollisionProcessor"));
}

void UCrowdGroundProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FCrowdGroundFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	// Agents a lift has aboard stand in its cabin, which is not on the navmesh (UCrowdLiftRiderProcessor)
	EntityQuery.AddTagRequirement<FCrowdLiftRiderTag>(EMassFragmentPresence::None);
}

void UCrowdGroundProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	UWorld* World{ ExecutionContext.GetWorld() };
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	const ANavigationData* NavData{ NavSys ? NavSys->GetDefaultNavDataInstance() : nullptr };
	if (!NavData) return;

	const FCrowdGroundLimits Limits{ GetLimits() };
	const auto Project = [NavData](const FVector& Point, const FVector& Extent, FVector& OutOnNavmesh) {
		return ProjectToCrowdNavmesh(NavData, Point, Extent, OutOnNavmesh);
	};
	const auto Raycast = [World](const FVector& From, const FVector& To, FVector& OutHit) {
		return UNavigationSystemV1::NavigationRaycast(World, From, To, OutHit);
	};
	const FCrowdGroundQueries Queries{ Project, Raycast };
	const float DeltaTime{ ExecutionContext.GetDeltaTimeSeconds() };
	// Agents found on this navmesh that haven't moved since keep their ground: no query (a rebuild bumps it, so they look
	// again once the navmesh under them may have changed). Not while it's rebuilding: its tiles are swapped in one by one,
	// before the rebuild bumps it, and an agent standing where a wall just went in is brought out as soon as its tile is
	const UWaypointHandlerSubsystem* Waypoints{ World->GetSubsystem<UWaypointHandlerSubsystem>() };
	const int32 NavGeneration{ Waypoints ? Waypoints->GetNavGeneration() : INDEX_NONE };
	const bool bKeepStanding{ CrowdGround::CVarKeepStandingGround.GetValueOnGameThread() && !NavSys->IsNavigationBuildInProgress() };

	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& ChunkContext) {
			const auto Transforms{ ChunkContext.GetMutableFragmentView<FTransformFragment>() };
			const auto Grounds{ ChunkContext.GetMutableFragmentView<FCrowdGroundFragment>() };
			const auto Velocities{ ChunkContext.GetMutableFragmentView<FMassVelocityFragment>() };

			for (int32 i{}; i < ChunkContext.GetNumEntities(); ++i) {
				FTransform& Transform{ Transforms[i].GetMutableTransform() };
				FCrowdGroundFragment& Ground{ Grounds[i] };
				if (bKeepStanding && CanKeepCrowdGround(Ground, Transform.GetLocation(), NavGeneration)) {
					Transform.SetLocation(Ground.LastGround);
					continue;
				}
				const FCrowdGroundStep Step{ StepCrowdGround(Ground, Transform.GetLocation(), DeltaTime, Limits, Queries) };
				// Found on this navmesh: still there next frame, it keeps it
				RecordCrowdGroundGeneration(Ground, NavGeneration);
				if (!Step.bMove) continue;

				Transform.SetLocation(Step.Location);
				// Its velocity no longer heads out through the wall
				if (!Velocities.IsEmpty()) RemoveOutwardVelocity(Velocities[i].Value, Step.Out);
			}
		});
}
