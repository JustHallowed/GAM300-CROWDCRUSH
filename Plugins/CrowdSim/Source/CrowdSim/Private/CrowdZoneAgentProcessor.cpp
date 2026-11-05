#include "CrowdZoneAgentProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdZoneSubsystem.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"

namespace CrowdZoneAgents {
	// An agent moving slower than this (cm/s) is heading where its move target faces, not where its velocity points
	constexpr double MinHeadingSpeed{ 10. };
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
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
}

void UCrowdZoneAgentProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(ExecutionContext.GetWorld()) };
	if (!Zones) return;
	const bool bBelts{ Zones->HasBelts() };
	const bool bCount{ Zones->WantsAgentLocations() };
	if (!bBelts && !bCount) return;
	const float DeltaTime{ ExecutionContext.GetDeltaTimeSeconds() };
	TArray<FVector> Locations;

	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& ChunkContext) {
		const auto Transforms{ ChunkContext.GetMutableFragmentView<FTransformFragment>() };
		const auto Velocities{ ChunkContext.GetFragmentView<FMassVelocityFragment>() };
		const auto MoveTargets{ ChunkContext.GetFragmentView<FMassMoveTargetFragment>() };

		for (int32 i{}; i < ChunkContext.GetNumEntities(); ++i) {
			FTransform& Transform{ Transforms[i].GetMutableTransform() };
			const bool bMoving{ !Velocities.IsEmpty() && Velocities[i].Value.SizeSquared2D() > FMath::Square(CrowdZoneAgents::MinHeadingSpeed) };
			// Only agents going through count as in it: one standing there (lingering, at a waypoint) would keep a gantry
			// from ever switching; one that then wants through is let out anyway (its route starts in the zone)
			if (bCount && bMoving) Locations.Add(Transform.GetLocation());
			if (!bBelts) continue;
			// Which way it's going: the way it moves, or the way its path goes when it stands (on a two-way belt)
			FVector Heading{ FVector::ZeroVector };
			if (bMoving) Heading = Velocities[i].Value;
			else if (!MoveTargets.IsEmpty()) Heading = MoveTargets[i].Forward;

			FVector Belt;
			if (Zones->GetBeltVelocity(Transform.GetLocation(), Heading, Belt)) Transform.AddToTranslation(Belt * DeltaTime);
		}
	});
	if (bCount) Zones->CountAgents(Locations);
}
