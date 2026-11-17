#include "CrowdAgentProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdSettingsSubsystem.h"
#include "Waypoint.h"
#include "Algo/Compare.h"
#include "EngineUtils.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassNavMeshNavigationUtils.h"
#include "Mass/EntityFragments.h"
#include "NavCorridor.h"
#include "NavigationSystem.h"
#include "ControllerEndFragment.h"

namespace {
	// Same values as the engine's FMassNavMeshPathFollowTask defaults
	constexpr float CorridorWidth{ 600.f };
	constexpr float OffsetFromBoundaries{ 10.f };

	// Wait before retrying when no path could be found
	constexpr float PathRetryDelay{ 1.f };

	// How far above/below a waypoint actor to look for navmesh
	const FVector WaypointProjectExtent{ 100.f, 100.f, 300.f };

	// How far to look for walkable ground when an agent is off the navmesh, e.g. a wall was placed on top of it
	const FVector AgentProjectExtent{ 300.f, 300.f, 150.f };

	constexpr double WaypointRefreshInterval{ 1.0 };

	// A waypoint moved further than this (cm) counts as moved, and walking agents re-plan to it
	constexpr double WaypointMoveTolerance{ 10.0 };
}

UCrowdAgentProcessor::UCrowdAgentProcessor() : EntityQuery(*this) {
	// Pathfinding and reading waypoint actors both need the game thread
	bRequiresGameThreadExecution = true;
	// Switched off (Execute returns at once): not registered, so it isn't a game-thread sync point in Mass's graph every frame
	bAutoRegisterWithProcessingPhases = false;

	// Behavior runs before Tasks, where UMassNavMeshPathFollowProcessor turns the short path into move targets
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Behavior;
}

void UCrowdAgentProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FAgentHeightFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassNavMeshCachedPathFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassNavMeshShortPathFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddConstSharedRequirement<FMassMovementParameters>(EMassFragmentPresence::All);
	EntityQuery.AddRequirement<FControllerEndFragment>(EMassFragmentAccess::ReadWrite);
}

void UCrowdAgentProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	return; /*
	UWorld* World{ ExecutionContext.GetWorld() };
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	if (!World || !NavSys) return;

	if (BoundNavSys.Get() != NavSys) {
		BoundNavSys = NavSys;
		NavSys->OnNavigationGenerationFinishedDelegate.AddUniqueDynamic(this, &UCrowdAgentProcessor::HandleNavigationGenerationFinished);
	}

	RefreshWaypoints(*World, *NavSys);
	if (Waypoints.IsEmpty()) return;

	const float DeltaTime{ ExecutionContext.GetDeltaTimeSeconds() };
	int32 PathRequestsLeft{ MaxPathRequestsPerFrame };

	// Live settings (Layout Editor → Agents), converted from m and m/s to cm and cm/s
	const FCrowdSettings& Settings{ UCrowdSettingsSubsystem::Get(World) };
	const float ArrivalSpread{ Settings.ArrivalSpread * 100.f };
	const float LaneSpread{ Settings.LaneSpread * 100.f };

	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& ChunkContext) {
			const auto CrowdFragments{ ChunkContext.GetMutableFragmentView<FCrowdAgentFragment>() };
			const auto Transforms{ ChunkContext.GetFragmentView<FTransformFragment>() };
			const auto Radii{ ChunkContext.GetFragmentView<FAgentRadiusFragment>() };
			const auto Heights{ ChunkContext.GetFragmentView<FAgentHeightFragment>() };
			const auto MoveTargets{ ChunkContext.GetMutableFragmentView<FMassMoveTargetFragment>() };
			const auto CachedPaths{ ChunkContext.GetMutableFragmentView<FMassNavMeshCachedPathFragment>() };
			const auto ShortPaths{ ChunkContext.GetMutableFragmentView<FMassNavMeshShortPathFragment>() };
			const FMassMovementParameters& MovementParams{ ChunkContext.GetConstSharedFragment<FMassMovementParameters>() };

			const int32 NumEntities{ ChunkContext.GetNumEntities() };

			for (int32 i{}; i < NumEntities; ++i) {
				FCrowdAgentFragment& Crowd{ CrowdFragments[i] };
				FMassMoveTargetFragment& MoveTarget{ MoveTargets[i] };
				FMassNavMeshShortPathFragment& ShortPath{ ShortPaths[i] };

				const int32 EntityIndex{ ChunkContext.GetEntity(i).Index };

				// The agent's fixed lane across walkways: -1..1 spread evenly over agents (golden ratio sequence), scaled to cm
				const float LaneOffset{ (2.f * FMath::Frac(EntityIndex * 0.618034f) - 1.f) * LaneSpread };

				// The agent's own speed: its fixed personal variation around the live average walking speed
				const float PersonalSpeedScale{ MovementParams.GenerateDesiredSpeed(FMassMovementStyleRef(), EntityIndex)
					/ FMath::Max(MovementParams.DefaultDesiredSpeed, 1.f) };
				const float DesiredSpeed{ FMath::Min(Settings.WalkingSpeed * 100.f * PersonalSpeedScale, MovementParams.MaxSpeed) };

				// Finds a path from the agent's current location to its own spot near Waypoints[WaypointIndex] and starts walking it
				auto StartPath = [&](int32 WaypointIndex) {
					FVector Destination{ Waypoints[WaypointIndex] };
					FNavLocation Spot;
					if (ArrivalSpread > 0.f && NavSys->GetRandomReachablePointInRadius(Destination, ArrivalSpread, Spot)) {
						Destination = Spot.Location;
					}

					const bool bPathFound{ RequestPath(*World, *NavSys,
						Transforms[i].GetTransform().GetLocation(), Destination,
						Radii[i].Radius, Heights[i].Height, DesiredSpeed, LaneOffset,
						CachedPaths[i], ShortPath, MoveTarget) };

					if (bPathFound) {
						Crowd.CurrentWaypoint = WaypointIndex;
						Crowd.PathVersion = PathVersion;
						Crowd.bMovingToWaypoint = true;
					}
					return bPathFound;
				};

				auto StandAndWait = [&](float WaitTime) {
					Crowd.bMovingToWaypoint = false;
					Crowd.IdleTimeLeft = WaitTime;
					MoveTarget.CreateNewAction(EMassMovementAction::Stand, *World);
					UE::MassNavigation::ActivateActionStand(this, ChunkContext.GetEntity(i), 0.f, MoveTarget, ShortPath);
				};

				if (Crowd.bMovingToWaypoint) {
					// Walking speed changes apply straight away, not only on the next path
					MoveTarget.DesiredSpeed.Set(DesiredSpeed);

					// The navmesh or the waypoints changed since this path was found: re-plan from here
					if (Crowd.PathVersion != PathVersion && PathRequestsLeft > 0) {
						--PathRequestsLeft;
						if (!Waypoints.IsValidIndex(Crowd.CurrentWaypoint) || !StartPath(Crowd.CurrentWaypoint)) {
							// Destination is now blocked off: give up on it and pick another soon
							StandAndWait(PathRetryDelay);
						}
						continue;
					}

					if (!ShortPath.IsDone()) continue;

					// Long paths are followed a few corridor points at a time
					if (ShortPath.bPartialResult) {
						ContinuePath(Radii[i].Radius, LaneOffset, CachedPaths[i], ShortPath);
						continue;
					}

					// Arrived: stand still and idle
					StandAndWait(FMath::FRandRange(Settings.MinWaitTime, Settings.MaxWaitTime));
					continue;
				}

				Crowd.IdleTimeLeft -= DeltaTime;
				if (Crowd.IdleTimeLeft > 0.f || PathRequestsLeft <= 0) continue;
				--PathRequestsLeft;

				// Random waypoint other than the current one
				int32 NewWaypoint{ 0 };
				if (!Waypoints.IsValidIndex(Crowd.CurrentWaypoint)) {
					NewWaypoint = FMath::RandRange(0, Waypoints.Num() - 1);
				}
				else if (Waypoints.Num() > 1) {
					// Pick from the other N-1 waypoints by skipping over the current index
					NewWaypoint = FMath::RandRange(0, Waypoints.Num() - 2);
					if (NewWaypoint >= Crowd.CurrentWaypoint) {
						++NewWaypoint;
					}
				}

				if (!StartPath(NewWaypoint)) {
					Crowd.IdleTimeLeft = PathRetryDelay;
				}
			}
		}
	); */
}

void UCrowdAgentProcessor::HandleNavigationGenerationFinished(ANavigationData* NavData) {
	++PathVersion;
	UE_LOG(LogTemp, Log, TEXT("CrowdAgentProcessor: navmesh rebuilt, walking agents will re-plan their paths"));
}

void UCrowdAgentProcessor::RefreshWaypoints(UWorld& World, UNavigationSystemV1& NavSys) {
	const double Now{ World.GetTimeSeconds() };
	const bool bSameWorld{ WaypointWorld.Get() == &World };
	if (bSameWorld && !Waypoints.IsEmpty() && Now - LastWaypointRefreshTime < WaypointRefreshInterval) return;

	WaypointWorld = &World;
	LastWaypointRefreshTime = Now;

	TArray<FVector> NewWaypoints;
	for (TActorIterator<AWaypoint> It(&World); It; ++It) {
		FNavLocation Projected;
		if (NavSys.ProjectPointToNavigation(It->GetActorLocation(), Projected, WaypointProjectExtent)) {
			NewWaypoints.Add(Projected.Location);
		}
		else {
			UE_LOG(LogTemp, Warning, TEXT("CrowdAgentProcessor: waypoint %s is not on the navmesh, skipping"), *It->GetActorNameOrLabel());
		}
	}

	// Waypoints can be added, moved or deleted in the layout editor. Agents walking to one keep its index,
	// which may now be a different (or no) waypoint, so they re-plan to wherever that index is now.
	const bool bChanged{ !bSameWorld || NewWaypoints.Num() != Waypoints.Num()
		|| !Algo::Compare(NewWaypoints, Waypoints, [](const FVector& A, const FVector& B) { return A.Equals(B, WaypointMoveTolerance); }) };
	if (bChanged) {
		Waypoints = MoveTemp(NewWaypoints);
		++PathVersion;
	}
}

bool UCrowdAgentProcessor::RequestPath(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, const FVector& End,
	float AgentRadius, float AgentHeight, float DesiredSpeed, float LaneOffset,
	FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath, FMassMoveTargetFragment& MoveTarget) const {
	// Mirrors FMassNavMeshPathFollowTask::RequestPath, without needing a StateTree
	const FNavAgentProperties AgentProps(AgentRadius, AgentHeight);
	const ANavigationData* NavData{ NavSys.GetNavDataForProps(AgentProps, Start) };
	if (!NavData) return false;

	// An agent can be off the navmesh, e.g. inside a wall placed on top of it: start from the nearest walkable point
	FNavLocation StartOnNav;
	const FVector PathStart{ NavSys.ProjectPointToNavigation(Start, StartOnNav, AgentProjectExtent, NavData) ? StartOnNav.Location : Start };

	const FPathFindingQuery Query(&NavSys, *NavData, PathStart, End);
	const FPathFindingResult Result{ NavData->FindPath(AgentProps, Query) };
	if (!Result.IsSuccessful()) return false;

	Result.Path->RemoveOverlappingPoints(FNavCorridor::OverlappingPointTolerance);
	if (Result.Path->GetPathPoints().Num() < 2) return false;

	CachedPath.NavPath = Result.Path;
	CachedPath.PathSource = EMassNavigationPathSource::NavMesh;
	CachedPath.Corridor = MakeShared<FNavCorridor>();

	FNavCorridorParams CorridorParams;
	CorridorParams.SetFromWidth(CorridorWidth);
	CorridorParams.PathOffsetFromBoundaries = OffsetFromBoundaries;
	CachedPath.Corridor->BuildFromPath(*CachedPath.NavPath, NavData->GetDefaultQueryFilter(), CorridorParams);

	ShortPath.RequestShortPath(CachedPath.Corridor, /*NavCorridorStartIndex*/0, /*NumLeadingPoints*/0, ArrivalDistance);
	CachedPath.NavPathNextStartIndex = (uint16)FMath::Max(
		ShortPath.NumPoints - FMassNavMeshShortPathFragment::NumPointsBeyondUpdate - FMassNavMeshCachedPathFragment::NumLeadingPoints, 0);
	ApplyLane(AgentRadius, LaneOffset, ShortPath);

	MoveTarget.DesiredSpeed.Set(DesiredSpeed);
	MoveTarget.CreateNewAction(EMassMovementAction::Move, World);
	return true;
}

void UCrowdAgentProcessor::ContinuePath(float AgentRadius, float LaneOffset, FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath) const {
	ShortPath.RequestShortPath(CachedPath.Corridor, CachedPath.NavPathNextStartIndex, FMassNavMeshCachedPathFragment::NumLeadingPoints, ArrivalDistance);
	CachedPath.NavPathNextStartIndex += (uint16)FMath::Max(
		ShortPath.NumPoints - FMassNavMeshShortPathFragment::NumPointsBeyondUpdate - FMassNavMeshCachedPathFragment::NumLeadingPoints, 0);
	ApplyLane(AgentRadius, LaneOffset, ShortPath);
}

void UCrowdAgentProcessor::ApplyLane(float AgentRadius, float LaneOffset, FMassNavMeshShortPathFragment& ShortPath) const {
	// The last point of a complete path is the agent's destination, which is already its own spot
	const int32 NumPointsToShift{ ShortPath.bPartialResult ? ShortPath.NumPoints : ShortPath.NumPoints - 1 };

	for (int32 PointIndex{}; PointIndex < NumPointsToShift; ++PointIndex) {
		FMassNavMeshPathPoint& Point{ ShortPath.Points[PointIndex] };

		// Each point sits on a portal: the walkable cross-section from Left to Right
		const FVector Across{ Point.Right - Point.Left };
		const double Width{ Across.Size2D() };
		if (Width < 2. * AgentRadius) continue;	// Too narrow to walk side by side

		const FVector AcrossDirection{ Across / Across.Size() };
		const double Current{ FVector::DotProduct(Point.Position - Point.Left, AcrossDirection) };
		const double Offset{ FMath::Clamp(double(LaneOffset), -0.5 * Width, 0.5 * Width) };
		const double Wanted{ FMath::Clamp(Current + Offset, double(AgentRadius), Width - AgentRadius) };
		Point.Position += AcrossDirection * (Wanted - Current);
	}
}
