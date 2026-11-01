#pragma once

#include "CoreMinimal.h"

/**
 * Pure helpers for the crowd audio space detection: what kind of space the listener is in (open, small room, big hall)
 * from distances measured by rays around the listener, and the reverb that goes with it. No engine state, so they
 * are unit-tested directly (CrowdCrush.Audio.Space*). Used by UCrowdAudioSubsystem, which does the tracing.
 */
namespace CrowdAudio {
	/**
	 * With no ceiling above the listener, walls on only a few sides count as this fraction of an enclosed space. The
	 * layout editor has no ceiling objects, so walls on (nearly) every side still count as fully enclosed: the
	 * penalty fades out between half and all of the rays hitting.
	 */
	inline constexpr float OpenSkyEnclosure{ 0.35f };

	/**
	 * Probe distances that aren't a hit: nothing hit, and a ray that started inside geometry (camera inside a wall: it
	 * hits at 0 and would read as a tiny closed room). Both negative, so SummariseProbe counts both as misses; they
	 * are told apart only for the debug view.
	 */
	inline constexpr float ProbeNoHit{ -1.f };
	inline constexpr float ProbeStartedInside{ -2.f };

	/** A camera higher than this (cm) above the floor probes from EarHeight above the floor instead (see ProbeOrigin). */
	inline constexpr float MaxListenerHeight{ 250.f };
	inline constexpr float EarHeight{ 170.f };

	/**
	 * How often (s) and by how much the reverb may change: each re-activation starts a new crossfade, so tiny changes
	 * aren't worth it. It is re-activated anyway every ReverbRefreshInterval, in case the audio device dropped it
	 * (FAudioDevice::Flush clears every activated reverb).
	 */
	inline constexpr float ReverbUpdateInterval{ 0.2f };
	inline constexpr float ReverbRefreshInterval{ 2.f };
	inline constexpr float ReverbMinWetChange{ 0.01f };
	inline constexpr float ReverbMinDecayChange{ 0.05f };

	/**
	 * Reverb level (UReverbEffect::Gain, 0-1) unless overridden: the engine default 0.32 is barely audible on a crowd
	 * bed; how much of it is heard is then set by the wet level. The audio mixer's reverb reads no other level:
	 * LateGain is unused and ReflectionsGain only counts with early reflections, which UReverbEffect bypasses.
	 */
	inline constexpr float DefaultReverbGain{ 1.f };

	/**
	 * Everything the space reverb is tuned with, in the units of UCrowdAudioSettings (m, s): taken from the project
	 * settings, or from the debug override (see FSpaceOverride).
	 */
	struct FSpaceTuning {
		bool bEnabled{};
		float ProbeRadius{};
		int32 HorizontalRays{};
		int32 RaysPerTick{};
		float SmallSize{};
		float LargeSize{};
		float MinDecay{};
		float MaxDecay{};
		float MaxWet{};
		float AttackTime{};
		float ReleaseTime{};
		float Gain{};
	};

	/**
	 * Runtime debug override from the ImGui Crowd Audio window, for one play session (never saved): replaces the
	 * project tuning, and can pin the reverb to a fixed decay / wet whatever the space measures.
	 */
	struct FSpaceOverride {
		bool bOverrideTuning{};
		FSpaceTuning Tuning;
		bool bForceReverb{};
		float ForcedDecay{ 2.f };
		float ForcedWet{ 0.5f };
	};

	/**
	 * Tuning brought into the ranges the settings page allows (the ini and the override aren't checked): 1-64 rays
	 * and 1-65 per frame (64 horizontal plus the one up), probe radius at least 2 m, decays 0.1-20 s, wet and gain
	 * 0-1, smoothing times not negative. Pairs may still be in either order (see MakeSpaceMapping).
	 */
	CROWDAUDIO_API FSpaceTuning ClampSpaceTuning(const FSpaceTuning& Tuning);

	/** What the rays around the listener found. */
	struct FSpaceProbe {
		// Median horizontal distance (cm) to what the rays hit; rays that hit nothing count as the full probe distance.
		// The median, not the mean, so a pillar next to the camera or the open ends of a corridor don't skew it.
		float Size{};
		// 0 = open air, 1 = walls all around (and a ceiling, unless walls are on every side)
		float Enclosure{};
		// Horizontal rays that hit something, and whether the up ray did (for the debug view)
		int32 HorizontalHits{};
		bool bCeiling{};
	};

	/** The reverb for a space. */
	struct FReverbTarget {
		// Reverb tail (s)
		float DecayTime{};
		// Reverb volume, 0-1
		float Wet{};
		// 0 = small room, 1 = big hall
		float SizeAlpha{};
	};

	/** How a space maps to reverb. Sizes in cm, times in s; SmallSize <= LargeSize and MinDecay <= MaxDecay (see MakeSpaceMapping). */
	struct FSpaceMapping {
		// Sizes at or below / above which the room counts as small / big
		float SmallSize{};
		float LargeSize{};
		float MinDecay{};
		float MaxDecay{};
		// Reverb volume in a fully enclosed space
		float MaxWet{};
	};

	/**
	 * Direction of ray Index of a fan: NumHorizontal rays evenly spread around the horizon, starting along +X, and
	 * Index >= NumHorizontal straight up (to find a ceiling).
	 */
	CROWDAUDIO_API FVector ProbeDirection(int32 Index, int32 NumHorizontal);

	/**
	 * Where the fan is traced from. FloorDistance is how far below the camera the floor is (cm, negative = none found).
	 * A camera flying high above the station (the usual editing view) would send every ray over the walls and hear
	 * open air, while the crowd it listens to is inside: then the fan starts at EarHeight above the floor below.
	 */
	CROWDAUDIO_API FVector ProbeOrigin(const FVector& Listener, float FloorDistance);

	/**
	 * Summarises a fan. Horizontal and Ceiling are hit distances (cm), negative (or MaxDistance and beyond) for a ray that
	 * hit nothing. Enclosure is the fraction of horizontal rays that hit, reduced without a ceiling (see OpenSkyEnclosure).
	 */
	CROWDAUDIO_API FSpaceProbe SummariseProbe(TConstArrayView<float> Horizontal, float Ceiling, float MaxDistance);

	/**
	 * The mapping from the settings (sizes in m): either pair may be given in any order, and both sizes are capped at
	 * the probe radius, since a miss counts as the probe radius and no larger size is ever measured.
	 */
	CROWDAUDIO_API FSpaceMapping MakeSpaceMapping(float SmallSizeM, float LargeSizeM, float ProbeRadiusM, float MinDecay, float MaxDecay, float MaxWet);

	/** The reverb for a space: tail grows with the room size, volume with the enclosure. */
	CROWDAUDIO_API FReverbTarget MapToReverb(const FSpaceProbe& Probe, const FSpaceMapping& Mapping);

	/**
	 * Whether to activate Target now, Applied being what was last activated SecondsSinceApplied ago: right away when
	 * nothing is active, at most every ReverbUpdateInterval when it changed noticeably, otherwise every ReverbRefreshInterval.
	 */
	CROWDAUDIO_API bool ShouldApplyReverb(bool bActive, float SecondsSinceApplied, const FReverbTarget& Applied, const FReverbTarget& Target);
}
