#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdAudioVoices.h"
#include "CrowdAudioSpace.h"
#include "CrowdAudioSubsystem.generated.h"

class UAudioComponent;
class UCrowdAudioSettings;
class UReverbEffect;
class USoundAttenuation;
class USoundBase;
class USoundConcurrency;
struct FCollisionQueryParams;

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
 * It also probes the space around the camera with rays and sets the world's reverb from it (UpdateSpace): short and
 * quiet in the open, long and strong in a big enclosed hall. The ambience and voices send fully into it.
 *
 * Not tickable while paused: the game pause stops world time, and the sound pauses with the world.
 */
UCLASS()
class CROWDAUDIO_API UCrowdAudioSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	/** Where the sound is heard from: the player camera. False if there is no player yet. */
	bool GetListenerLocation(FVector& OutLocation) const;

	/** Called by UCrowdAudioProcessor with the latest scores (see UCrowdAudioSettings::ScoreForFull). */
	void SubmitCrowdScore(float Score, float NearScore);

	/** Smoothed intensity currently driving the sound, 0-1. */
	UFUNCTION(BlueprintPure, Category = "Crowd Audio")
	float GetIntensity() const { return Intensity; }

	/** Smoothed 0-1: 0 = open air, 1 = walls all around (see CrowdAudio::SummariseProbe). 0 while space reverb is off. */
	UFUNCTION(BlueprintPure, Category = "Crowd Audio")
	float GetSpaceEnclosure() const { return SmoothedSpace.Enclosure; }

	/** Smoothed median distance (m) from the listener to the surrounding walls. 0 while space reverb is off. */
	UFUNCTION(BlueprintPure, Category = "Crowd Audio")
	float GetSpaceSize() const { return SmoothedSpace.Size / 100.f; }

	/** Smoothed distance (m) from the listener to the nearest wall (the probe radius in the open). 0 while space reverb is off. */
	float GetSpaceNearestWall() const { return SmoothedSpace.NearestWall / 100.f; }

	/** The space-reverb tuning from the project settings (Project Settings -> Crowd Audio -> Space Reverb), clamped. */
	static CrowdAudio::FSpaceTuning GetProjectSpaceTuning();
	/** The tuning in use: the debug override's if it overrides, otherwise the project's. */
	CrowdAudio::FSpaceTuning GetSpaceTuning() const;

	/** Debug override for this play session (the ImGui Crowd Audio window). Never saved. */
	const CrowdAudio::FSpaceOverride& GetSpaceOverride() const { return SpaceOverride; }
	void SetSpaceOverride(const CrowdAudio::FSpaceOverride& Override);

	/** What the probe rays measured last (unsmoothed), and the reverb last sent to the engine. */
	const CrowdAudio::FSpaceProbe& GetMeasuredSpace() const { return MeasuredSpace; }
	const CrowdAudio::FReverbTarget& GetAppliedReverb() const { return AppliedReverb; }
	bool IsReverbActive() const { return bReverbActive; }
	/** True if the camera is high above the floor and the rays start from the floor below it instead. */
	bool IsProbingFromFloor() const { return bProbeFromFloor; }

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
	// Ambience (CrowdAudioSubsystem.cpp)

	/** Smooths Intensity / NearIntensity towards the latest scores. Returns the unsmoothed target intensity. */
	float UpdateIntensity(const UCrowdAudioSettings& Settings, float DeltaTime);
	/** Starts, stops and drives the ambience from the intensity, ducked by VoiceGain (see UpdateVoices). */
	void UpdateAmbience(const UCrowdAudioSettings& Settings, float TargetIntensity, float VoiceGain);
	/** The 2D ambience component, created on first use; null if the sound didn't load or there is no audio device. */
	UAudioComponent* GetOrCreateAmbienceComponent(const UCrowdAudioSettings& Settings);
	void StopSound();

	// Discrete voices (CrowdAudioSubsystem.cpp)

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

	// Space reverb (CrowdAudioSubsystem.cpp)

	/**
	 * Traces a few of the rays around the listener, smooths what they found and sets the world's reverb from it. Runs
	 * even while the crowd is silent: the reverb is world-wide, so it has to follow the camera for every sound.
	 */
	void UpdateSpace(const CrowdAudio::FSpaceTuning& Tuning, float DeltaTime);
	/** Refreshes some (or, after a reset or a jump of the origin, all) of the probe rays from around Listener. */
	void TraceProbe(const CrowdAudio::FSpaceTuning& Tuning, const FVector& Listener);
	/** Rays ignore the player's pawn and the actors it owns (the gizmo). */
	FCollisionQueryParams MakeProbeQuery() const;
	/** Distance (cm) of a ray's hit, CrowdAudio::ProbeNoHit, or CrowdAudio::ProbeStartedInside. */
	float TraceProbeRay(const FVector& Start, const FVector& End, const FCollisionQueryParams& Query, ECollisionChannel Channel) const;
	/** How far below the listener (cm) the floor is, negative if none was found. */
	float FindFloorDistance(const FVector& Listener, const FCollisionQueryParams& Query, ECollisionChannel Channel) const;
	/** Moves SmoothedSpace towards MeasuredSpace. */
	void SmoothSpace(const CrowdAudio::FSpaceTuning& Tuning, float DeltaTime);
	/** Activates Target with the tuning's priority and fade, unless it was applied recently (CrowdAudio::ShouldApplyReverb). */
	void ApplyReverb(const CrowdAudio::FReverbTarget& Target, const CrowdAudio::FSpaceTuning& Tuning);
	void DeactivateReverb();
	/** Space reverb switched off: the reverb goes, and the next measurement starts from scratch. */
	void ResetSpace();
	/** Per world, so worlds sharing an audio device (multi-client PIE) don't replace or remove each other's reverb. */
	FName GetReverbTag() const;

#if !UE_BUILD_SHIPPING
	// Debug view, console crowd.audio.debug 1 (CrowdAudioSubsystemDebug.cpp)

	/** Draws everything below if the console variable is on. */
	void DrawDebug(const UCrowdAudioSettings& Settings) const;
	/** Translucent spheres for the ambience radius and near radius around the listener. */
	void DrawDebugAmbienceRadii(const UCrowdAudioSettings& Settings, const FVector& Listener) const;
	/** Acquire / release radii and a marker above every agent with a voice. */
	void DrawDebugVoices(const UCrowdAudioSettings& Settings, const FVector& Listener) const;
	/** The space-probe rays from where they were traced. */
	void DrawDebugSpaceRays(const CrowdAudio::FSpaceTuning& Tuning, const FVector& Listener) const;
	/** On-screen lines: score / intensity / voices, and the measured space and its reverb. */
	void DrawDebugReadouts(const UCrowdAudioSettings& Settings) const;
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

	// Space detection: the latest hit distance (cm, negative = no hit) of each ray of the fan (the last one points up),
	// refreshed a few rays per frame
	TArray<float> ProbeDistances;
	int32 NextProbeRay{};
	// False until the whole fan has been traced from the current origin: the next update then traces every ray
	bool bProbeFilled{};
	// Where the fan was last traced from, and whether that is the floor below a high camera rather than the camera
	FVector ProbeOriginLocation{ FVector::ZeroVector };
	bool bProbeFromFloor{};
	// What the fan measured last, and the smoothed space the reverb follows
	CrowdAudio::FSpaceProbe MeasuredSpace;
	CrowdAudio::FSpaceProbe SmoothedSpace;
	bool bSpaceInitialised{};

	// Two effects used in turn: the engine only re-reads a reverb when it is handed a different object or wet level,
	// so a change on the same object would never be heard. New settings always go into the inactive one.
	UPROPERTY(Transient)
	TObjectPtr<UReverbEffect> ReverbEffects[2];

	int32 ActiveReverbEffect{};
	bool bReverbActive{};
	CrowdAudio::FReverbTarget AppliedReverb;
	float SecondsSinceReverbApplied{};

	CrowdAudio::FSpaceOverride SpaceOverride;

	bool bVoiceAssetsLoaded{};
	// The "voice sounds failed to load" warning is logged once per world
	bool bWarnedVoiceSoundMissing{};

	// World time of the latest candidates and the time between the last two samples, to move voices smoothly between samples
	// Long ago, so voices count as stale until the first sample arrives
	double LastCandidateTime{ -1000. };
	// The processor's default SampleInterval, until two samples have been measured
	double CandidateSpacing{ 0.1 };
};
