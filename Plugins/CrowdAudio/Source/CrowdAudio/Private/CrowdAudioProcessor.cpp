#include "CrowdAudioProcessor.h"
#include "CrowdAudioSettings.h"
#include "CrowdAudioSubsystem.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassEntityManager.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "Engine/World.h"

UCrowdAudioProcessor::UCrowdAudioProcessor() : EntityQuery(*this) {
	// Reads the subsystem and the player camera on the game thread; nothing writes agent data
	bRequiresGameThreadExecution = true;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
}

void UCrowdAudioProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	// Footstep cadence; agents without one count as standing
	EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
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

	// Voice candidates: agents within the acquire radius, and agents that already have a voice out to the release radius
	const bool bCollectVoices{ Audio->WantsDiscreteCandidates() };
	const int32 MaxVoices{ Settings->MaxDiscreteVoices };
	const float Stickiness{ Settings->DiscreteStickiness };
	const double AcquireSquared{ FMath::Square(Settings->DiscreteRadius * 100.) };
	const double ReleaseSquared{ FMath::Square(Settings->DiscreteRadius * Settings->DiscreteReleaseScale * 100.) };
	const bool bFootsteps{ Settings->DiscreteVoiceMode == ECrowdAudioVoiceMode::Footsteps };
	// m/s to cm/s, the velocity fragment's unit
	const float MinStepSpeed{ Settings->FootstepMinSpeed * 100.f };
	Nearest.Reset();

	double Score{};
	double NearScore{};
	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& ChunkContext) {
			const TConstArrayView<FTransformFragment> Transforms{ ChunkContext.GetFragmentView<FTransformFragment>() };
			const TConstArrayView<FMassVelocityFragment> Velocities{ ChunkContext.GetFragmentView<FMassVelocityFragment>() };
			for (int32 i{}; i < ChunkContext.GetNumEntities(); ++i) {
				const FVector Location{ Transforms[i].GetTransform().GetLocation() };
				const double DistanceSquared{ FVector::DistSquared(Location, Listener) };

				// Cheap reject first: nobody beyond the release radius can be a candidate, voiced or not. IsVoiced scans
				// the voice slots, so it only runs for the few agents inside it, not for the whole crowd.
				if (bCollectVoices && DistanceSquared < ReleaseSquared) {
					const FMassEntityHandle Entity{ ChunkContext.GetEntity(i) };
					const bool bVoiced{ Audio->IsVoiced(Entity) };
					const float Speed{ Velocities.IsEmpty() ? 0.f : float(Velocities[i].Value.Size()) };
					// Footsteps: a standing agent makes no sound, so it doesn't take a voice. One that already has a
					// voice keeps it while it pauses, so voices don't flicker as agents stop and start.
					const bool bAudible{ !bFootsteps || bVoiced || Speed >= MinStepSpeed };
					if (bAudible && CrowdAudio::IsVoiceCandidate(DistanceSquared, bVoiced, AcquireSquared, ReleaseSquared)) {
						CrowdAudio::InsertNearest(Nearest,
							{ Entity, Location, CrowdAudio::RankKey(DistanceSquared, bVoiced, Stickiness), Speed }, MaxVoices);
					}
				}

				if (DistanceSquared >= RadiusSquared) continue;

				// Inverse square law on the squared distance (no square root): the weight is 1 at the camera and
				// about 0.5 at NearRadius. The window fades it to exactly 0 at Radius so agents don't pop in and out.
				const double Weight{ (1. - DistanceSquared / RadiusSquared) / (1. + DistanceSquared / NearRadiusSquared) };
				Score += Weight;
				if (DistanceSquared < NearRadiusSquared) NearScore += Weight;
			}
		});

	Audio->SubmitCrowdScore(float(Score), float(NearScore));
	if (bCollectVoices) {
		CrowdAudio::FinishNearest(Nearest);
		Audio->SubmitDiscreteCandidates(Nearest);
	}
}
