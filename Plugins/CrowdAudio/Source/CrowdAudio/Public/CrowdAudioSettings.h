#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "Curves/CurveFloat.h"
#include "CrowdAudioSettings.generated.h"

class USoundAttenuation;
class USoundBase;
class USoundConcurrency;

/** What the discrete voices play. */
UENUM()
enum class ECrowdAudioVoiceMode : uint8 {
	// A looping sound (chatter, murmur) on each of the nearest agents
	Loop,
	// One footstep sound per stride walked by each of the nearest agents
	Footsteps,
};

/**
 * Settings for the ambient crowd audio (Project Settings -> Game -> Crowd Audio). Baked into the packaged .exe.
 * See UCrowdAudioSubsystem / UCrowdAudioProcessor.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Crowd Audio"))
class CROWDAUDIO_API UCrowdAudioSettings : public UDeveloperSettings {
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

	// Spatialised sounds on the nearest agents, on top of the ambience. Inert until DiscreteSound (or, for
	// footsteps, FootstepSounds) is set.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices")
	bool bDiscreteVoices = true;

	// Loop: each voice loops DiscreteSound. Footsteps: each voice plays one footstep per stride its agent walks.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices")
	ECrowdAudioVoiceMode DiscreteVoiceMode = ECrowdAudioVoiceMode::Loop;

	// Loop mode: the looping sound each voice plays. Footsteps mode: used when FootstepSounds is empty.
	// A MetaSound also gets the float parameter "Speed" (m/s, both modes) and, per footstep, the trigger "Step".
	// Every footstep restarts the sound and then fires "Step", so a footstep MetaSound must play its step from only
	// one of On Play or the Step trigger, otherwise each step is heard twice.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices", meta = (AllowedClasses = "/Script/Engine.SoundBase"))
	TSoftObjectPtr<USoundBase> DiscreteSound;

	// Unset: built-in sphere, full volume within 1 m and silent at the release radius, blending from spatialised to
	// non-spatialised between 1.5 m and 0.5 m from the camera. Its falloff distance is taken from the radius settings
	// when a voice's component is created (once per world). When using an asset, give it a small (1-2 m)
	// non-spatialised radius so voices next to the camera don't flip between the ears.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices", meta = (AllowedClasses = "/Script/Engine.SoundAttenuation"))
	TSoftObjectPtr<USoundAttenuation> DiscreteAttenuation;

	// Optional safety net on top of the nearest-agent limit, e.g. Stop Farthest Then Oldest with a short voice
	// steal release time
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices", meta = (AllowedClasses = "/Script/Engine.SoundConcurrency"))
	TSoftObjectPtr<USoundConcurrency> DiscreteConcurrency;

	// How many of the nearest agents get a voice
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices", meta = (ClampMin = "0", ClampMax = "32"))
	int32 MaxDiscreteVoices = 8;

	// Agents closer than this (m) to the camera can get a voice
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices", meta = (ClampMin = "0.5", Units = "m"))
	float DiscreteRadius = 8.f;

	// An agent keeps its voice until it is this many times DiscreteRadius away, so voices don't flicker at the edge
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices", meta = (ClampMin = "1.0", ClampMax = "3.0"))
	float DiscreteReleaseScale = 1.25f;

	// An agent with a voice ranks as if it were this fraction of its distance away: a newcomer has to be clearly
	// closer to take the voice. 1 = no bias.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices", meta = (ClampMin = "0.1", ClampMax = "1.0"))
	float DiscreteStickiness = 0.8f;

	// Volume of each voice at full fade-in, before attenuation. Random volume / pitch per voice belongs in the MetaSound.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float DiscreteVolume = 0.6f;

	// Loop mode: start each voice at a random point of the sound, so voices playing the same sound don't line up
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices")
	bool bDiscreteRandomStartTime = true;

	// Seconds for a voice to fade in when its agent gets it (linear, 0 = instant)
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices", meta = (ClampMin = "0.0", Units = "s"))
	float DiscreteFadeInTime = 0.3f;

	// Seconds for a voice to fade out when its agent loses it (linear, 0 = instant)
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices", meta = (ClampMin = "0.0", Units = "s"))
	float DiscreteFadeOutTime = 0.6f;

	// Scales the ambience volume down by up to this fraction: the full amount when every voice is audible, in
	// proportion to how many are, because the nearest agents are then heard twice (in the ambience score and as
	// voices). Voices that make no sound (no component, stopped, or a standing agent in Footsteps mode) don't count.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float AmbienceDuck = 0.3f;

	// Footsteps mode: one of these is picked at random per step (never the same twice in a row). Empty: DiscreteSound.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices|Footsteps", meta = (AllowedClasses = "/Script/Engine.SoundBase"))
	TArray<TSoftObjectPtr<USoundBase>> FootstepSounds;

	// Distance (m) walked per footstep
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices|Footsteps", meta = (ClampMin = "0.1", Units = "m"))
	float FootstepStrideLength = 0.75f;

	// Agents slower than this (m/s) count as standing and make no steps
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Discrete Voices|Footsteps", meta = (ClampMin = "0.0", Units = "m/s"))
	float FootstepMinSpeed = 0.3f;

	// Probe the space around the camera with rays (walls, ceiling) and set the reverb from it: a small closed room gets a
	// short reverb, a big hall a long one, open air almost none. Walls placed in the layout editor count.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb")
	bool bSpaceReverb = true;

	// Rays longer than this (m) count as hitting nothing
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "2.0", Units = "m"))
	float SpaceProbeRadius = 30.f;

	// Rays spread around the horizon (one more goes straight up to find a ceiling)
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "4", ClampMax = "64"))
	int32 SpaceHorizontalRays = 16;

	// Rays traced per frame (plus a floor check below the camera); the whole fan is refreshed over a few frames to keep
	// the cost low. At most 65: 64 horizontal rays plus the one up.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "1", ClampMax = "65"))
	int32 SpaceRaysPerTick = 4;

	// Median wall distance (m) at or below which the room counts as small (shortest reverb)
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "0.5", Units = "m"))
	float SpaceSmallSize = 3.f;

	// Median wall distance (m) at or above which the room counts as a big hall (longest reverb). Capped at
	// SpaceProbeRadius, the furthest a ray can measure.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "1.0", Units = "m"))
	float SpaceLargeSize = 20.f;

	// Reverb tail (s) of a small / big room
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "0.1", ClampMax = "20.0", Units = "s"))
	float SpaceMinDecay = 0.6f;

	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "0.1", ClampMax = "20.0", Units = "s"))
	float SpaceMaxDecay = 4.f;

	// Reverb volume in a fully enclosed space; less the fewer sides have walls, none in the open
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SpaceMaxWet = 0.5f;

	// Seconds (time constant) for the space to follow a change, going into / out of a more enclosed space.
	// Slow on purpose, so walking through a door fades the reverb rather than switching it.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "0.0", Units = "s"))
	float SpaceAttackTime = 1.f;

	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "0.0", Units = "s"))
	float SpaceReleaseTime = 2.f;

	// Level of the reverb effect itself (the engine's default 0.32 is barely audible on a crowd bed). How much is heard
	// also follows SpaceMaxWet and the enclosure.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SpaceReverbGain = 1.f;

	// Below this enclosure (0-1) the tail shortens towards SpaceMinDecay, reaching it in the open: open air measures
	// as the biggest room there is, but has no tail. 0 = off (the tail follows the size alone).
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SpaceOpenDecayEnclosure = 0.5f;

	// Optional: reverb tail (Y, s) by room size (X, median wall distance in m), instead of the straight line from
	// SpaceMinDecay at SpaceSmallSize to SpaceMaxDecay at SpaceLargeSize. Used when it has keys. An External Curve
	// asset must be in a folder that is always cooked (/Game/Audio) to reach the .exe.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb")
	FRuntimeFloatCurve SpaceSizeToDecayCurve;

	// Optional: reverb volume (Y, 0-1) by enclosure (X, 0 = open air, 1 = walls all around), instead of
	// SpaceMaxWet x enclosure. Used when it has keys.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb")
	FRuntimeFloatCurve SpaceEnclosureToWetCurve;

	// How fast the high frequencies of the tail die away compared to the low ones, in a small room / a big hall
	// (lower = darker; the engine's default is 0.83)
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Tone", meta = (ClampMin = "0.1", ClampMax = "2.0"))
	float SpaceSmallDecayHFRatio = 0.83f;

	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Tone", meta = (ClampMin = "0.1", ClampMax = "2.0"))
	float SpaceLargeDecayHFRatio = 0.5f;

	// Density of the tail (how closely its echoes follow each other) in the open / with walls all around
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Tone", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SpaceOpenDensity = 0.6f;

	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Tone", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SpaceEnclosedDensity = 1.f;

	// Diffusion of the tail (how smeared its echoes are) in the open / with walls all around
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Tone", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SpaceOpenDiffusion = 0.6f;

	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Tone", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SpaceEnclosedDiffusion = 1.f;

	// Early reflections: the first echo off the nearest wall, delayed by the way there and back, so a small room
	// sounds tight. Off = the engine's default (tail only).
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Early Reflections")
	bool bSpaceEarlyReflections = true;

	// Level of the early reflections with walls all around; less the fewer sides have walls
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Early Reflections", meta = (ClampMin = "0.0", ClampMax = "3.16", EditCondition = "bSpaceEarlyReflections"))
	float SpaceReflectionsMaxGain = 0.3f;

	// Longest delay (s) of the early reflections, however far the nearest wall is
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Early Reflections", meta = (ClampMin = "0.0", ClampMax = "0.3", Units = "s", EditCondition = "bSpaceEarlyReflections"))
	float SpaceReflectionsMaxDelay = 0.1f;

	// What the rays collide with. Visibility: level geometry and layout-editor walls, not the crowd.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Advanced")
	TEnumAsByte<ECollisionChannel> SpaceTraceChannel = ECC_Visibility;

	// Priority of the reverb: it wins over an Audio Volume reverb of a lower priority (their default is 0), and a
	// volume of this priority or more overrides it
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Advanced", meta = (ClampMin = "0.0"))
	float SpaceReverbPriority = 1.f;

	// Crossfade (s) each time the reverb changes
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Advanced", meta = (ClampMin = "0.0", Units = "s"))
	float SpaceReverbFadeTime = 0.3f;

	// With no ceiling above the camera, walls on half the sides or fewer count as this fraction of an enclosed
	// space; the penalty fades out with walls on every side (the layout editor has no ceilings). 1 = no penalty.
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Advanced", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SpaceOpenSkyEnclosure = 0.35f;

	// A camera higher than this (m) above the floor probes from SpaceEarHeight above the floor below it instead, so
	// the top-down editing view hears the station and not open air
	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Advanced", meta = (ClampMin = "0.0", Units = "m"))
	float SpaceMaxListenerHeight = 2.5f;

	UPROPERTY(Config, EditAnywhere, Category = "Crowd Audio|Space Reverb|Advanced", meta = (ClampMin = "0.0", Units = "m"))
	float SpaceEarHeight = 1.7f;

	/** True if the discrete voices have something to play in the current mode. */
	bool HasDiscreteSound() const;
};
