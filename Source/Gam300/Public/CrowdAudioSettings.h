#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "CrowdAudioSettings.generated.h"

/**
 * Settings for the ambient crowd audio (Project Settings -> Game -> Crowd Audio). Baked into the packaged .exe.
 * See UCrowdAudioSubsystem / UCrowdAudioProcessor.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Crowd Audio"))
class GAM300_API UCrowdAudioSettings : public UDeveloperSettings {
	GENERATED_BODY()

public:
	UCrowdAudioSettings();

	virtual FName GetCategoryName() const override { return TEXT("Game"); }

	static const UCrowdAudioSettings* Get() { return GetDefault<UCrowdAudioSettings>(); }

	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio")
	bool bEnabled = true;

	// Looping ambience. A MetaSound can read the float parameters "Intensity" and "NearIntensity" (0-1);
	// a plain looping sound wave / cue just gets its volume scaled (see bScaleVolumeWithIntensity).
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio", meta = (AllowedClasses = "/Script/Engine.SoundBase"))
	TSoftObjectPtr<USoundBase> AmbienceSound;

	// Scale the sound's volume by the intensity. Turn off if the MetaSound handles its own volume from "Intensity".
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio")
	bool bScaleVolumeWithIntensity = true;

	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float MasterVolume = 1.f;

	// Agents further than this (m) from the camera don't count
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio", meta = (ClampMin = "1.0", Units = "m"))
	float Radius = 30.f;

	// Agents closer than this (m) also count towards NearIntensity
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio", meta = (ClampMin = "0.5", Units = "m"))
	float NearRadius = 5.f;

	// Proximity score at which the ambience is at full intensity. An agent right at the camera scores 1, at
	// NearRadius about 0.5 and at Radius 0 (inverse square falloff), so this is roughly "this many agents standing
	// next to the camera".
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio", meta = (ClampMin = "0.1"))
	float ScoreForFull = 15.f;

	// Same, for NearIntensity (score from agents within NearRadius only)
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio", meta = (ClampMin = "0.1"))
	float NearScoreForFull = 6.f;

	// Intensity curve exponent: below 1 makes a few agents already audible, above 1 needs a real crowd
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio", meta = (ClampMin = "0.1", ClampMax = "4.0"))
	float IntensityExponent = 0.7f;

	// Seconds for the sound to follow a rise / fall in the crowd (time constant of the smoothing)
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio", meta = (ClampMin = "0.01", Units = "s"))
	float AttackTime = 0.5f;

	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio", meta = (ClampMin = "0.01", Units = "s"))
	float ReleaseTime = 2.f;

	// Below this intensity the sound is stopped to free the voice
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio", meta = (ClampMin = "0.0", ClampMax = "0.2"))
	float SilenceThreshold = 0.01f;
};
