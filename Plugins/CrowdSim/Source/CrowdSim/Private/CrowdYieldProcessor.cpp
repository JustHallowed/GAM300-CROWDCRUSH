#include "CrowdYieldProcessor.h"

#include "CrowdAgentFragment.h"
#include "CrowdHurry.h"
#include "CrowdLaneSettings.h"
#include "CrowdLiftRiderTag.h"
#include "CrowdYield.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassEntityView.h"
#include "MassExecutionContext.h"
#include "MassLODFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavigationSubsystem.h"
#include "Avoidance/MassAvoidanceFragments.h"

UCrowdYieldProcessor::UCrowdYieldProcessor() : EntityQuery(*this) {
	bAutoRegisterWithProcessingPhases = true;
	ExecutionFlags = int32(EProcessorExecutionFlags::AllNetModes);
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Avoidance;
	ExecutionOrder.ExecuteAfter.Add(TEXT("CrowdPassingProcessor"));
}

void UCrowdYieldProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	// The asked agents' forces are written through their entity views
	EntityQuery.AddRequirement<FMassForceFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddTagRequirement<FCrowdLiftRiderTag>(EMassFragmentPresence::None);
	EntityQuery.AddTagRequirement<FMassMediumLODTag>(EMassFragmentPresence::None);
	EntityQuery.AddTagRequirement<FMassLowLODTag>(EMassFragmentPresence::None);
	EntityQuery.AddTagRequirement<FMassOffLODTag>(EMassFragmentPresence::None);
	EntityQuery.AddSubsystemRequirement<UMassNavigationSubsystem>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddIndirectFragmentRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddIndirectFragmentRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddIndirectFragmentRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddIndirectFragmentRequirement<FMassForceFragment>(EMassFragmentAccess::ReadWrite);
}

void UCrowdYieldProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	const UCrowdLaneSettings& Settings{ UCrowdLaneSettings::Get() };
	const FCrowdYieldTuning& Tuning{ Settings.Yield };
	// Nobody can need room when both needs are 0
	if (!Tuning.bEnabled || (Tuning.NeedDisabled <= 0.f && Tuning.NeedHurried <= 0.f)) return;
	const float MinSpeed{ FMath::Max(Tuning.MinSpeedCmPerSecond, 1.f) };
	// Passing's convention (one rule for the whole crowd, so not a flag of its own): which side an agent exactly in line steps to
	const bool bPreferLeft{ Settings.Passing.bKeepLeft };
	TArray<FMassNavigationObstacleItem, TInlineAllocator<64>> Neighbours;

	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& Context) {
		const UMassNavigationSubsystem* Navigation{ Context.GetSubsystem<UMassNavigationSubsystem>() };
		if (!Navigation) return;
		const FNavigationObstacleHashGrid2D& Grid{ Navigation->GetObstacleGrid() };
		const TConstArrayView<FTransformFragment> Transforms{ Context.GetFragmentView<FTransformFragment>() };
		const TConstArrayView<FMassVelocityFragment> Velocities{ Context.GetFragmentView<FMassVelocityFragment>() };
		const TConstArrayView<FAgentRadiusFragment> Radii{ Context.GetFragmentView<FAgentRadiusFragment>() };
		const TConstArrayView<FCrowdAgentFragment> Crowds{ Context.GetFragmentView<FCrowdAgentFragment>() };

		for (int32 i{}; i < Context.GetNumEntities(); ++i) {
			// Cheap reject first: only an agent that needs room, and has a heading, asks anything. (The hurried check is a hash: only asked when it counts)
			const FCrowdAgentFragment& Crowd{ Crowds[i] };
			const bool bHurried{ !Crowd.Personality.bDisabled && Tuning.NeedHurried > 0.f && CrowdHurry::IsHurried(Crowd) };
			const float Need{ CrowdYield::NeedOf(Tuning, Crowd.Personality.bDisabled, bHurried) };
			if (Need <= 0.f) continue;
			const FVector& Velocity{ Velocities[i].Value };
			const float Speed{ float(Velocity.Size2D()) };
			if (Speed < MinSpeed) continue;
			const FVector Forward{ Velocity.X / Speed, Velocity.Y / Speed, 0. };
			const FVector Location{ Transforms[i].GetTransform().GetLocation() };
			// Both bodies taken as this agent's size, as passing does
			const float HalfWidth{ Radii[i].Radius * 2.f + Tuning.WidthMarginCm };
			const FVector Centre{ Location + Forward * (Tuning.ReachCm * 0.5f) };
			const float Half{ Tuning.ReachCm * 0.5f + HalfWidth };
			Neighbours.Reset();
			Grid.Query(FBox(Centre - FVector(Half, Half, 0.), Centre + FVector(Half, Half, 0.)), Neighbours);
			for (const FMassNavigationObstacleItem& Item : Neighbours) {
				if (Item.Entity == Context.GetEntity(i)) continue;
				FMassEntityView Other{ FMassEntityView::TryMakeView(EntityManager, Item.Entity) };
				if (!Other.IsValid() || Other.HasTag<FCrowdLiftRiderTag>() || Other.HasTag<FMassOffLODTag>()) continue;
				const FCrowdAgentFragment* OtherCrowd{ Other.GetFragmentDataPtr<FCrowdAgentFragment>() };
				const FMassVelocityFragment* OtherVelocity{ Other.GetFragmentDataPtr<FMassVelocityFragment>() };
				const FTransformFragment* OtherTransform{ Other.GetFragmentDataPtr<FTransformFragment>() };
				FMassForceFragment* OtherForce{ Other.GetFragmentDataPtr<FMassForceFragment>() };
				// Not a crowd agent, or one standing (waiting, queuing: not pushed about)
				if (!OtherCrowd || !OtherVelocity || !OtherTransform || !OtherForce || OtherVelocity->Value.Size2D() < MinSpeed) continue;
				// One that needs room itself is not asked (two of them work it out as any two agents; a hurried one only counts when hurried agents ask)
				if (OtherCrowd->Personality.bDisabled || (Tuning.NeedHurried > 0.f && CrowdHurry::IsHurried(*OtherCrowd))) continue;
				const CrowdYield::FAsk Ask{ CrowdYield::AskOf(Forward, OtherTransform->GetTransform().GetLocation() - Location, Tuning.ReachCm, HalfWidth) };
				if (Ask.Amount <= 0.f) continue;
				// Patience and Defiance are the baseline on purpose: giving way is a courtesy of nature, not of the step's hurry
				const float Consideration{ CrowdYield::Consideration(Tuning, OtherCrowd->Personality.Patience, OtherCrowd->Personality.Defiance) };
				OtherForce->Value += CrowdYield::SideAcceleration(Tuning, Forward, Ask, Need, Consideration, bPreferLeft);
			}
		}
	});
}
