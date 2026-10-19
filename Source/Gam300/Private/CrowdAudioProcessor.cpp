#include "CrowdAudioProcessor.h"
#include "CrowdAudioSettings.h"
#include "CrowdAudioSubsystem.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassEntityManager.h"
#include "MassExecutionContext.h"
#include "Engine/World.h"

UCrowdAudioProcessor::UCrowdAudioProcessor() : EntityQuery(*this) {
	// Reads the subsystem and the player camera on the game thread; nothing writes agent data
	bRequiresGameThreadExecution = true;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
}

void UCrowdAudioProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
}

void UCrowdAudioProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	TimeSinceSample += ExecutionContext.GetDeltaTimeSeconds();
	if (TimeSinceSample < SampleInterval) return;
	TimeSinceSample = 0.f;

	UWorld* World{ EntityManager.GetWorld() };
	UCrowdAudioSubsystem* Audio{ World ? World->GetSubsystem<UCrowdAudioSubsystem>() : nullptr };
	FVector Listener;
	if (!Audio || !Audio->GetListenerLocation(Listener)) return;

	const UCrowdAudioSettings* Settings{ UCrowdAudioSettings::Get() };
	if (!Settings->bEnabled) return;

	// m to cm
	const double Radius{ Settings->Radius * 100. };
	const double NearRadius{ Settings->NearRadius * 100. };
	const double RadiusSquared{ FMath::Square(Radius) };
	const double NearRadiusSquared{ FMath::Square(NearRadius) };

	double Score{};
	double NearScore{};
	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& ChunkContext) {
			const TConstArrayView<FTransformFragment> Transforms{ ChunkContext.GetFragmentView<FTransformFragment>() };
			for (int32 i{}; i < ChunkContext.GetNumEntities(); ++i) {
				const double DistanceSquared{ FVector::DistSquared(Transforms[i].GetTransform().GetLocation(), Listener) };
				if (DistanceSquared >= RadiusSquared) continue;

				// Inverse square law on the squared distance (no square root): the weight is 1 at the camera and
				// about 0.5 at NearRadius. The window fades it to exactly 0 at Radius so agents don't pop in and out.
				const double Weight{ (1. - DistanceSquared / RadiusSquared) / (1. + DistanceSquared / NearRadiusSquared) };
				Score += Weight;
				if (DistanceSquared < NearRadiusSquared) NearScore += Weight;
			}
		});

	Audio->SubmitCrowdScore(float(Score), float(NearScore));
}
