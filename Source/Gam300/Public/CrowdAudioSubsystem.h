#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdAudioVoices.h"
#include "CrowdAudioSubsystem.generated.h"

class UAudioComponent;
class UCrowdAudioSettings;
class USoundAttenuation;
class USoundBase;
class USoundConcurrency;

/**
 * Ambient crowd audio: one looping, non-spatial sound whose loudness follows how many Mass agents are near the camera.
 *
 * UCrowdAudioProcessor counts the agents around the listener and hands the proximity scores to SubmitCrowdScore.
 * This subsystem turns them into a smoothed 0-1 intensity (fast rise, slow fall) and drives a single audio
 * component with it. Settings: UCrowdAudioSettings (Project Settings -> Game -> Crowd Audio).
 *
 * On top of that, a small pool of spatialised discrete voices follows the nearest agents (SubmitDiscreteCandidates):
 * each voice keeps its agent while it stays among the nearest, fades in and out, and plays either a loop or one
 * footstep per stride walked. The ambience is ducked a little while voices play so the nearest agents aren't
 * heard twice.
 *
 * Not tickable while paused: the game pause stops world time, and the sound pauses with the world.
 */
UCLASS()
class GAM300_API UCrowdAudioSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	/** Where the sound is heard from: the player camera. False if there is no player yet. */
	bool GetListenerLocation(FVector& OutLocation) const;

	/** Called by UCrowdAudioProcessor with the latest scores (see UCrowdAudioSettings::ScoreForFull). */
	void SubmitCrowdScore(float Score, float NearScore);

	/** Smoothed intensity currently driving the sound, 0-1. */
	UFUNCTION(BlueprintPure, Category = "Crowd Audio")
	float GetIntensity() const { return Intensity; }

	/**
	 * True if UCrowdAudioProcessor should collect voice candidates: discrete voices on and a sound to play. False
	 * once the voice sounds turned out not to load (missing / not cooked), so agents don't hold silent voices.
	 */
	bool WantsDiscreteCandidates() const;

	/** True if the agent currently has a voice, also while it fades out. */
	bool IsVoiced(FMassEntityHandle Entity) const;

	/** Called by UCrowdAudioProcessor with the nearest agents, best first. */
	void SubmitDiscreteCandidates(TConstArrayView<CrowdAudio::FCandidate> Candidates);

	/** Number of voices currently audible (gain above 0). */
	UFUNCTION(BlueprintPure, Category = "Crowd Audio")
	int32 GetNumActiveVoices() const;

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Deinitialize() override;

private:
	void StopSound();

	/**
	 * Fades, moves and (re)starts the discrete voices. Returns the sum of the gains of the voices actually making
	 * sound (for ducking the ambience).
	 */
	float UpdateVoices(const UCrowdAudioSettings& Settings, float DeltaTime);
	void ResizeVoicePool(int32 NumVoices);
	void StopVoices();
	/** Loads the voice sounds, attenuation and concurrency once; they stay referenced so they aren't garbage collected. */
	void LoadVoiceAssets(const UCrowdAudioSettings& Settings);
	/** The loaded sound a new voice component starts with in the current mode; null if nothing loaded. */
	USoundBase* GetLoadedVoiceSound(const UCrowdAudioSettings& Settings) const;
	UAudioComponent* GetOrCreateVoiceComponent(int32 Index, USoundBase* Sound, const UCrowdAudioSettings& Settings);
	void PlayFootstep(CrowdAudio::FVoiceSlot& Slot, UAudioComponent& Component, const UCrowdAudioSettings& Settings);

#if !UE_BUILD_SHIPPING
	/** crowd.audio.debug 1: radius spheres around the camera, voice markers and a score / intensity / voices readout. */
	void DrawDebug(const UCrowdAudioSettings& Settings) const;
#endif

	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> AudioComponent;

	float Score{};
	float NearScore{};
	double LastScoreTime{ -1000. };

	float Intensity{};
	float NearIntensity{};

	// Discrete voices: one slot per voice, and its audio component at the same index (created on first use)
	TArray<CrowdAudio::FVoiceSlot> VoiceSlots;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UAudioComponent>> VoiceComponents;

	UPROPERTY(Transient)
	TObjectPtr<USoundBase> VoiceSound;

	UPROPERTY(Transient)
	TArray<TObjectPtr<USoundBase>> FootstepSounds;

	UPROPERTY(Transient)
	TObjectPtr<USoundAttenuation> VoiceAttenuation;

	UPROPERTY(Transient)
	TObjectPtr<USoundConcurrency> VoiceConcurrency;

	bool bVoiceAssetsLoaded{};
	// The "voice sounds failed to load" warning is logged once per world
	bool bWarnedVoiceSoundMissing{};

	// World time of the latest candidates and the time between the last two samples, to move voices smoothly between samples
	// Long ago, so voices count as stale until the first sample arrives
	double LastCandidateTime{ -1000. };
	// The processor's default SampleInterval, until two samples have been measured
	double CandidateSpacing{ 0.1 };
};
