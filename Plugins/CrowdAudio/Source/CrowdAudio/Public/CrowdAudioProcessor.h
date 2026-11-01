#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdAudioVoices.h"
#include "CrowdAudioProcessor.generated.h"

/**
 * Feeds the ambient crowd audio: a few times a second, scores how many agents are close to the camera and hands
 * the result to UCrowdAudioSubsystem.
 *
 * Each agent within UCrowdAudioSettings::Radius of the camera adds an inverse square law weight computed from the
 * squared distance (no square root): (1 - d^2/Radius^2) / (1 + d^2/NearRadius^2). That is 1 at the camera, about 0.5
 * at NearRadius and 0 at Radius, so agents next to the camera count far more than agents at the edge. Agents within
 * NearRadius are also summed separately.
 *
 * When the discrete voices are on, the same pass also picks the nearest agents (UCrowdAudioSettings::MaxDiscreteVoices)
 * within DiscreteRadius as voice candidates. Agents that already have a voice stay candidates out to the release
 * radius and rank slightly closer than they are (DiscreteStickiness), so voices don't flicker. In Footsteps mode
 * agents slower than FootstepMinSpeed only stay candidates if they already have a voice.
 */
UCLASS()
class CROWDAUDIO_API UCrowdAudioProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdAudioProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	// Seconds between counts
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "0.0"))
	float SampleInterval = 0.1f;

private:
	FMassEntityQuery EntityQuery;
	float TimeSinceSample{};

	// Voice candidates of the current sample, kept between samples so it isn't reallocated every time
	TArray<CrowdAudio::FCandidate> Nearest;
};
