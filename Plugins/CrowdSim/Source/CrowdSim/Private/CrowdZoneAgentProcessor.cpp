#include "CrowdZoneAgentProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdZoneSubsystem.h"
#include "CrowdLaneSettings.h"
#include "CrowdSettingsSubsystem.h"
#include "NavigationSystem.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "MassLODFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"

namespace {
	// The longest frame UMassApplyMovementProcessor moves agents by (it caps the frame time at this)
	constexpr float EngineMaxMoveTime{ 0.1f };
}

UCrowdZoneAgentProcessor::UCrowdZoneAgentProcessor() : EntityQuery(*this) {
	// Reads and writes the zone subsystem, which lives on the game thread
	bRequiresGameThreadExecution = true;

	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	ExecutionOrder.ExecuteBefore.Add(TEXT("CrowdCollisionProcessor"));
	ExecutionOrder.ExecuteBefore.Add(TEXT("CrowdGroundProcessor"));
}

void UCrowdZoneAgentProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassNavMeshShortPathFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
}

void UCrowdZoneAgentProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(ExecutionContext.GetWorld()) };
	if (!Zones) return;
	const bool bBelts{ Zones->HasBelts() };
	const bool bCount{ Zones->WantsAgentLocations() };
	const bool bGates{ Zones->HasGates() };
	if (!bBelts && !bCount && !bGates) return;
	const float DeltaTime{ ExecutionContext.GetDeltaTimeSeconds() };
	// The frame time the engine's movement moves agents by (it caps it): queued agents' moves are taken back and made by it
	const float MoveTime{ FMath::Min(DeltaTime, EngineMaxMoveTime) };
	// Slower than this an agent is standing (lingering, nudged about where it waits), not going through a zone
	const double MinMovingSpeedSquared{ FMath::Square(double(UCrowdLaneSettings::Get().Flow.MinMovingSpeed)) };
	TArray<FCrowdZoneAgentSample> Samples;
	// The body radius of agents whose personality doesn't set one (as UCrowdCollisionProcessor), m to cm
	const UCrowdSettingsSubsystem* CrowdSettings{ ExecutionContext.GetWorld()->GetSubsystem<UCrowdSettingsSubsystem>() };
	const float DefaultBodyRadius{ (CrowdSettings ? CrowdSettings->GetSettings() : FCrowdSettings()).PersonalSpace * 100.f };
	// Queued agents walk to their place in the queue on the navmesh, and at least this fast (the slowest pace a lane claim
	// assumes)
	const UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(ExecutionContext.GetWorld()) };
	const ANavigationData* NavData{ NavSys ? NavSys->GetDefaultNavDataInstance() : nullptr };
	const float MinQueueSpeed{ UCrowdLaneSettings::Get().LaneChoice.MinClaimSpeed };

	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& ChunkContext) {
		const auto Transforms{ ChunkContext.GetMutableFragmentView<FTransformFragment>() };
		const auto Velocities{ ChunkContext.GetMutableFragmentView<FMassVelocityFragment>() };
		const auto MoveTargets{ ChunkContext.GetMutableFragmentView<FMassMoveTargetFragment>() };
		const auto ShortPaths{ ChunkContext.GetMutableFragmentView<FMassNavMeshShortPathFragment>() };
		const auto Crowd{ ChunkContext.GetFragmentView<FCrowdAgentFragment>() };
		// The engine's movement (UMassApplyMovementProcessor) moves only code-driven agents in LOD, by Velocity * Min(dt, 0.1 s)
		const bool bEngineMoved{ ChunkContext.DoesArchetypeHaveTag<FMassCodeDrivenMovementTag>() && !ChunkContext.DoesArchetypeHaveTag<FMassOffLODTag>() };

		for (int32 i{}; i < ChunkContext.GetNumEntities(); ++i) {
			FTransform& Transform{ Transforms[i].GetMutableTransform() };
			const bool bMoving{ !Velocities.IsEmpty() && Velocities[i].Value.SizeSquared2D() > MinMovingSpeedSquared };
			if (bCount) Samples.Add({ ChunkContext.GetEntity(i), Transform.GetLocation(), bMoving });

			// Queuing for a zone with a Max inside (a gantry taken): it goes to its place in the queue, and stands there until
			// it's let in or the queue moves up. Its path and move target are left alone, so it walks on along them once let in
			const float PersonalSpace{ Crowd[i].Personality.GetPersonalSpace(DefaultBodyRadius) };
			// Its own speed; without a profile its move target's (never so slow it stands pinned where it is)
			const float Speed{ FMath::Max(Crowd[i].Personality.WalkSpeed > 0.f ? Crowd[i].Personality.WalkSpeed
				: (MoveTargets.IsEmpty() ? 0.f : MoveTargets[i].DesiredSpeed.Get()), MinQueueSpeed) };
			FVector Place, Inward;
			if (bGates && !Zones->AskToWalkOn(ChunkContext.GetEntity(i), Transform.GetLocation(), PersonalSpace, Speed, Place, Inward)) {
				// Where it was before the engine's move this frame: none for agents it doesn't move
				const FVector Velocity{ bEngineMoved && !Velocities.IsEmpty() ? Velocities[i].Value : FVector::ZeroVector };
				const FVector Before{ Transform.GetLocation() - FVector(Velocity.X, Velocity.Y, 0.) * MoveTime };
				FVector Hit;
				if (!NavData || !NavData->Raycast(Before, Place, Hit, NavData->GetDefaultQueryFilter())) {
					// A clear walk to it on the navmesh: instead of the engine's move this frame (taken back), it walks there
					// at its own speed
					const FVector ToPlace{ Place.X - Before.X, Place.Y - Before.Y, 0. };
					const FVector Step{ ToPlace.GetClampedToMaxSize(double(Speed) * MoveTime) };
					Transform.SetLocation(FVector(Before.X + Step.X, Before.Y + Step.Y, Transform.GetLocation().Z));
					if (!Velocities.IsEmpty()) {
						Velocities[i].Value = MoveTime > 0.f ? FVector(Step.X, Step.Y, 0.) / MoveTime : FVector::ZeroVector;
					}
				}
				else {
					// A barrier between (the next gantry's side, a pillar): its own path takes it round, but never nearer the
					// mouth than its place
					const double Past{ FVector::DotProduct(FVector(Transform.GetLocation().X - Place.X, Transform.GetLocation().Y - Place.Y, 0.), Inward) };
					if (Past > 0.) {
						Transform.AddToTranslation(-Inward * Past);
						if (!Velocities.IsEmpty()) {
							FVector& V{ Velocities[i].Value };
							V -= Inward * FMath::Max(0., FVector::DotProduct(V, Inward));
						}
					}
				}
				continue;
			}
			if (!bBelts) continue;

			// Along the lane it's on, whichever way it walks: with the belt it goes faster, against it slower by as much
			FVector Belt;
			if (!Zones->GetBeltVelocity(Transform.GetLocation(), Belt, ChunkContext.GetEntity(i))) continue;
			const FVector Carried{ Belt * DeltaTime };
			Transform.AddToTranslation(Carried);
			if (MoveTargets.IsEmpty()) continue;
			// Its move target is carried by as much along its path. Walking, the path follower moves the target along the
			// path at the agent's own speed: carried ahead of it (or held back behind it), the agent would turn round
			// towards it and go back and forth on the belt. Standing, it would step back to where it stood
			FMassMoveTargetFragment& MoveTarget{ MoveTargets[i] };
			if (MoveTarget.GetCurrentAction() == EMassMovementAction::Move) {
				if (!ShortPaths.IsEmpty()) {
					float& Progress{ ShortPaths[i].MoveTargetProgressDistance };
					Progress = FMath::Max(0.f, Progress + float(FVector::DotProduct(Carried, MoveTarget.Forward)));
				}
			}
			else {
				MoveTarget.Center += Carried;
			}
		}
	});
	if (bCount) Zones->CountAgents(Samples);
}
