#include "CrowdLiftRiderProcessor.h"
#include "CrowdGroundFragment.h"
#include "CrowdLiftRiderTag.h"
#include "CrowdLiftSubsystem.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"

UCrowdLiftRiderProcessor::UCrowdLiftRiderProcessor() : EntityQuery(*this) {
	bAutoRegisterWithProcessingPhases = true;
	ExecutionFlags = int32(EProcessorExecutionFlags::AllNetModes);
	// The subsystem is a game-thread world subsystem
	bRequiresGameThreadExecution = true;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	ExecutionOrder.ExecuteAfter.Add(TEXT("CrowdCollisionProcessor"));
	ExecutionOrder.ExecuteAfter.Add(TEXT("CrowdGroundProcessor"));
}

void UCrowdLiftRiderProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddTagRequirement<FCrowdLiftRiderTag>(EMassFragmentPresence::All);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FCrowdGroundFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
}

void UCrowdLiftRiderProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	UCrowdLiftSubsystem* Lifts{ ExecutionContext.GetWorld() ? ExecutionContext.GetWorld()->GetSubsystem<UCrowdLiftSubsystem>() : nullptr };
	if (!Lifts) return;

	// Who is let go and who boarded since the last frame: the releases first, so an agent let go and boarding again ends tagged. Agents that are gone
	// (despawned meanwhile) have nothing to tag
	TArray<FMassEntityHandle> Changed;
	Lifts->TakePendingReleases(Changed);
	for (const FMassEntityHandle Agent : Changed) {
		if (EntityManager.IsEntityValid(Agent)) ExecutionContext.Defer().RemoveTag<FCrowdLiftRiderTag>(Agent);
	}
	Changed.Reset();
	Lifts->TakePendingRiders(Changed);
	for (const FMassEntityHandle Agent : Changed) {
		if (EntityManager.IsEntityValid(Agent)) ExecutionContext.Defer().AddTag<FCrowdLiftRiderTag>(Agent);
	}

	const float DeltaTime{ ExecutionContext.GetDeltaTimeSeconds() };
	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& Context) {
		const TArrayView<FTransformFragment> Transforms{ Context.GetMutableFragmentView<FTransformFragment>() };
		const TArrayView<FMassVelocityFragment> Velocities{ Context.GetMutableFragmentView<FMassVelocityFragment>() };
		const TArrayView<FCrowdGroundFragment> Grounds{ Context.GetMutableFragmentView<FCrowdGroundFragment>() };
		for (int32 i{}; i < Context.GetNumEntities(); ++i) {
			FTransform& Transform{ Transforms[i].GetMutableTransform() };
			FVector Location;
			bool bRelease{ false };
			// Not aboard any lift (its lift was removed or edited): its own again, where it stands
			const bool bRides{ Lifts->StepRider(Context.GetEntity(i), DeltaTime, Transform.GetLocation(), Location, bRelease) };
			if (bRides) {
				Transform.SetLocation(Location);
				// Nothing of the engine's movement carries on from here
				if (!Velocities.IsEmpty()) Velocities[i].Value = FVector::ZeroVector;
			}
			if (!bRides || bRelease) {
				Context.Defer().RemoveTag<FCrowdLiftRiderTag>(Context.GetEntity(i));
				// The floor it came out on is looked for afresh
				if (!Grounds.IsEmpty()) Grounds[i].bHasGround = false;
			}
		}
	});
}
