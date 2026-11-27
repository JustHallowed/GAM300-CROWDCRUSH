#include "CrowdPassingProcessor.h"

#include "CrowdAgentFragment.h"
#include "CrowdLaneSettings.h"
#include "CrowdLiftRiderTag.h"
#include "CrowdPassing.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "MassLODFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavigationSubsystem.h"
#include "Avoidance/MassAvoidanceFragments.h"

UCrowdPassingProcessor::UCrowdPassingProcessor() : EntityQuery(*this) {
	bAutoRegisterWithProcessingPhases = true;
	ExecutionFlags = int32(EProcessorExecutionFlags::AllNetModes);
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Avoidance;
	ExecutionOrder.ExecuteAfter.Add(TEXT("MassMovingAvoidanceProcessor"));
}

void UCrowdPassingProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FMassForceFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	// Agents a lift has aboard stand where it puts them (UCrowdLiftRiderProcessor)
	EntityQuery.AddTagRequirement<FCrowdLiftRiderTag>(EMassFragmentPresence::None);
	EntityQuery.AddTagRequirement<FMassMediumLODTag>(EMassFragmentPresence::None);
	EntityQuery.AddTagRequirement<FMassLowLODTag>(EMassFragmentPresence::None);
	EntityQuery.AddTagRequirement<FMassOffLODTag>(EMassFragmentPresence::None);
	EntityQuery.AddSubsystemRequirement<UMassNavigationSubsystem>(EMassFragmentAccess::ReadOnly);
	// The avoidance settings (DA_CrowdAgent) that passing's reach follows
	EntityQuery.AddConstSharedRequirement<FMassMovingAvoidanceParameters>(EMassFragmentPresence::All);
	// The neighbours' fragments, read through their entity views
	EntityQuery.AddIndirectFragmentRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddIndirectFragmentRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
}

void UCrowdPassingProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	const FCrowdPassingTuning& Tuning{ UCrowdLaneSettings::Get().Passing };
	if (!Tuning.bEnabled) return;
	const uint64 Stride{ uint64(FMath::Max(1, Tuning.FrameStride)) };
	// Never under a centimetre a second: a standing agent has no heading, and the division below needs one
	const float MinSpeed{ FMath::Max(Tuning.MinSpeedCmPerSecond, 1.f) };
	// Kept between agents (and chunks) so the dense crowds that spill the inline room allocate once
	TArray<FMassNavigationObstacleItem, TInlineAllocator<64>> Neighbours;

	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& Context) {
		const UMassNavigationSubsystem* Navigation{ Context.GetSubsystem<UMassNavigationSubsystem>() };
		if (!Navigation) return;
		const FNavigationObstacleHashGrid2D& Grid{ Navigation->GetObstacleGrid() };
		const FMassMovingAvoidanceParameters& Avoidance{ Context.GetConstSharedFragment<FMassMovingAvoidanceParameters>() };
		const TArrayView<FMassForceFragment> Forces{ Context.GetMutableFragmentView<FMassForceFragment>() };
		const TConstArrayView<FTransformFragment> Transforms{ Context.GetFragmentView<FTransformFragment>() };
		const TConstArrayView<FMassVelocityFragment> Velocities{ Context.GetFragmentView<FMassVelocityFragment>() };
		const TConstArrayView<FAgentRadiusFragment> Radii{ Context.GetFragmentView<FAgentRadiusFragment>() };
		const TConstArrayView<FCrowdAgentFragment> Crowds{ Context.GetFragmentView<FCrowdAgentFragment>() };

		for (int32 i{}; i < Context.GetNumEntities(); ++i) {
			// Each agent on its own frames of every Stride (its force is scaled up to match: CrowdPassing::SideAcceleration)
			if (Stride > 1 && (uint64(Context.GetEntity(i).Index) + GFrameCounter) % Stride != 0) continue;
			// Standing agents and ones barely moving have no heading to pass on
			const FVector& Velocity{ Velocities[i].Value };
			const float Speed{ float(Velocity.Size2D()) };
			if (Speed < MinSpeed) continue;
			const FVector Forward{ Velocity.X / Speed, Velocity.Y / Speed, 0. };
			const FVector Location{ Transforms[i].GetTransform().GetLocation() };
			// How far it looks: as far as its avoidance does at this speed
			const float Reach{ CrowdPassing::ReachFor(Speed, Avoidance.PredictiveAvoidanceTime, Avoidance.ObstacleDetectionDistance, Tuning) };
			// Both bodies taken as this agent's size
			const float HalfWidth{ Radii[i].Radius * 2.f + Tuning.WidthMarginCm };

			// Only a box ahead of it is looked at: where an oncoming agent would be
			const FVector Centre{ Location + Forward * (Reach * 0.5f) };
			const float Half{ Reach * 0.5f + HalfWidth };
			Neighbours.Reset();
			Grid.Query(FBox(Centre - FVector(Half, Half, 0.), Centre + FVector(Half, Half, 0.)), Neighbours);

			float TotalAsk{};
			for (const FMassNavigationObstacleItem& Item : Neighbours) {
				if (Item.Entity == Context.GetEntity(i)) continue;
				const FMassEntityView Other{ FMassEntityView::TryMakeView(EntityManager, Item.Entity) };
				if (!Other.IsValid()) continue;
				const FMassVelocityFragment* OtherVelocity{ Other.GetFragmentDataPtr<FMassVelocityFragment>() };
				const FTransformFragment* OtherTransform{ Other.GetFragmentDataPtr<FTransformFragment>() };
				if (!OtherVelocity || !OtherTransform) continue;
				TotalAsk += CrowdPassing::AskOfNeighbour(Forward, OtherTransform->GetTransform().GetLocation() - Location, OtherVelocity->Value, HalfWidth, Reach, Tuning);
				// More asks no more than this
				if (TotalAsk >= Tuning.MaxAsk) break;
			}
			if (TotalAsk > 0.f) Forces[i].Value += CrowdPassing::SideAcceleration(Forward, TotalAsk, Crowds[i].Personality.Defiance, Tuning);
		}
	});
}
