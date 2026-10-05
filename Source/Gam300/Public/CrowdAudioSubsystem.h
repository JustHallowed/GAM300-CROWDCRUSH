#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdAudioSubsystem.generated.h"

class UAudioComponent;

/**
 * Ambient crowd audio: one looping, non-spatial sound whose loudness follows how many Mass agents are near the camera.
 *
 * UCrowdAudioProcessor counts the agents around the listener and hands the proximity scores to SubmitCrowdScore.
 * This subsystem turns them into a smoothed 0-1 intensity (fast rise, slow fall) and drives a single audio
 * component with it. Settings: UCrowdAudioSettings (Project Settings -> Game -> Crowd Audio).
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

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Deinitialize() override;

private:
	void StopSound();

#if !UE_BUILD_SHIPPING
	/** crowd.audio.debug 1: radius circles on the floor under the camera plus a score / intensity readout. */
	void DrawDebug(const class UCrowdAudioSettings& Settings) const;
#endif

	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> AudioComponent;

	float Score{};
	float NearScore{};
	double LastScoreTime{ -1000. };

	float Intensity{};
	float NearIntensity{};
};
