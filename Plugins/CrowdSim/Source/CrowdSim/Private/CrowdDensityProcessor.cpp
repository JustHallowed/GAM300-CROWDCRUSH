#include "CrowdDensityProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdDensityField.h"
#include "CrowdDensitySubsystem.h"
#include "CrowdLaneSettings.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"

UCrowdDensityProcessor::UCrowdDensityProcessor() : EntityQuery(*this) {
	// Reads the world's time and publishes to a world subsystem
	bRequiresGameThreadExecution = true;

	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
}

void UCrowdDensityProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
}

void UCrowdDensityProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	UWorld* World{ ExecutionContext.GetWorld() };
	UCrowdDensitySubsystem* Density{ World ? World->GetSubsystem<UCrowdDensitySubsystem>() : nullptr };
	const FCrowdRouteChoiceTuning& Tuning{ UCrowdLaneSettings::Get().RouteChoice };
	if (!Density || !Tuning.bEnabled) return;
	// Once per sample time, not every frame
	const double Now{ World->GetTimeSeconds() };
	if (FMath::Abs(Now - Density->GetPublishedTime()) < double(Tuning.DensitySampleSeconds)) return;

	const TSharedRef<FCrowdDensityField> Counted{ MakeShared<FCrowdDensityField>() };
	Counted->CellCm = FMath::Max(Tuning.DensityCellCm, 1.f);
	Counted->FloorHeightCm = FMath::Max(Tuning.DensityFloorHeightCm, 1.f);
	int32 Agents{};
	EntityQuery.ForEachEntityChunk(ExecutionContext, [&Counted, &Agents](FMassExecutionContext& ChunkContext) {
		const TConstArrayView<FTransformFragment> Transforms{ ChunkContext.GetFragmentView<FTransformFragment>() };
		for (const FTransformFragment& Transform : Transforms) Counted->Count(Transform.GetTransform().GetLocation());
		Agents += Transforms.Num();
	});
	if (Agents == 0) {
		Density->Clear();
		return;
	}
	Counted->ToPerSquareMetre();
	Density->Publish(Counted);
}
