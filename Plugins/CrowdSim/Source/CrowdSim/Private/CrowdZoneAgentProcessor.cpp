#include "CrowdZoneAgentProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdZoneSubsystem.h"
#include "CrowdLaneSettings.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"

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
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassNavMeshShortPathFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
}

void UCrowdZoneAgentProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(ExecutionContext.GetWorld()) };
	if (!Zones) return;
	const bool bBelts{ Zones->HasBelts() };
	const bool bCount{ Zones->WantsAgentLocations() };
	if (!bBelts && !bCount) return;
	const float DeltaTime{ ExecutionContext.GetDeltaTimeSeconds() };
	// Slower than this an agent is standing (lingering, nudged about where it waits), not going through a zone
	const double MinMovingSpeedSquared{ FMath::Square(double(UCrowdLaneSettings::Get().Flow.MinMovingSpeed)) };
	TArray<FCrowdZoneAgentSample> Samples;

	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& ChunkContext) {
		const auto Transforms{ ChunkContext.GetMutableFragmentView<FTransformFragment>() };
		const auto Velocities{ ChunkContext.GetFragmentView<FMassVelocityFragment>() };
		const auto MoveTargets{ ChunkContext.GetMutableFragmentView<FMassMoveTargetFragment>() };
		const auto ShortPaths{ ChunkContext.GetMutableFragmentView<FMassNavMeshShortPathFragment>() };

		for (int32 i{}; i < ChunkContext.GetNumEntities(); ++i) {
			FTransform& Transform{ Transforms[i].GetMutableTransform() };
			const bool bMoving{ !Velocities.IsEmpty() && Velocities[i].Value.SizeSquared2D() > MinMovingSpeedSquared };
			if (bCount) Samples.Add({ ChunkContext.GetEntity(i), Transform.GetLocation(), bMoving });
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
