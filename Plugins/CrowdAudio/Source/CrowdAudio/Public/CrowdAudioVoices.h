#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"

/**
 * Pure helpers for the discrete crowd voices: picking the nearest agents, keeping each one on a stable voice slot,
 * fading voices in and out, and counting footsteps. No engine state, so they are unit-tested directly
 * (CrowdCrush.Audio.*). Used by UCrowdAudioProcessor (selection) and UCrowdAudioSubsystem (slots, fades, steps).
 */
namespace CrowdAudio {
	/** An agent that could get a voice, as sampled by the processor. */
	struct FCandidate {
		FMassEntityHandle Entity;
		FVector Location{ FVector::ZeroVector };
		// Lower is more important (see RankKey)
		double RankKey{};
		// cm/s, 0 if the agent has no velocity fragment
		float Speed{};
	};

	/** One voice of the pool. Entity is unset while the slot is free. */
	struct FVoiceSlot {
		FMassEntityHandle Entity;
		// The last two sampled positions; the voice moves from one to the other between samples
		FVector From{ FVector::ZeroVector };
		FVector To{ FVector::ZeroVector };
		// Fade, 0-1
		float Gain{};
		// The agent was among the nearest in the latest sample. False = the voice is fading out.
		bool bWanted{};
		// Newly given to an agent: the subsystem (re)starts it
		bool bNeedsStart{};
		// Smoothed agent speed, cm/s
		float Speed{};
		// Footsteps: fraction of the current stride walked, 0-1
		float StepPhase{};
		// Footsteps: index of the last sound played, so the same one isn't played twice in a row
		int32 LastSoundIndex{ INDEX_NONE };
	};

	/**
	 * Ranking key for the nearest-agent selection, lower is better. Agents that already have a voice rank as if they
	 * were Stickiness times their distance away, so a newcomer has to be clearly closer to take the voice; otherwise
	 * two agents at almost the same distance would swap the voice back and forth.
	 */
	CROWDAUDIO_API double RankKey(double DistanceSquared, bool bVoiced, float Stickiness);

	/**
	 * Distance gate for voice candidates (squared distances): a new agent has to come within the acquire radius, one
	 * that already has a voice keeps competing out to the larger release radius, so voices don't flicker at the edge.
	 */
	CROWDAUDIO_API bool IsVoiceCandidate(double DistanceSquared, bool bVoiced, double AcquireSquared, double ReleaseSquared);

	/**
	 * Keeps the MaxCount best candidates in Heap (a max-heap on RankKey, so the worst kept one is on top and most
	 * agents are rejected with one comparison). Call FinishNearest once all agents are in.
	 */
	CROWDAUDIO_API void InsertNearest(TArray<FCandidate>& Heap, const FCandidate& Candidate, int32 MaxCount);

	/** Turns the heap into a list sorted best first. */
	CROWDAUDIO_API void FinishNearest(TArray<FCandidate>& Heap);

	/**
	 * A fading-out voice is only handed to a newcomer once it is quieter than this, so departing voices aren't cut off.
	 * 0.05 is about -26 dB: low enough that the cut isn't heard, high enough that a newcomer doesn't wait for the full fade.
	 */
	inline constexpr float MaxStealGain{ 0.05f };

	/**
	 * Gives the candidates (best first) voice slots. An agent that already has a slot keeps it, also while it is
	 * fading out, so the fade simply reverses. New agents take a free slot, or else the quietest fading-out slot whose
	 * gain is below MaxStealGain; if there is none they wait for a later sample. Slots whose agent isn't a candidate
	 * any more are marked not wanted and fade out; the caller frees a slot once its gain reaches 0.
	 */
	CROWDAUDIO_API void AssignVoices(TArray<FVoiceSlot>& Slots, TConstArrayView<FCandidate> Candidates);

	/** Linear fade towards 1 (wanted) or 0. A fade time of 0 or less is instant. */
	CROWDAUDIO_API float StepGain(float Gain, bool bWanted, float FadeInTime, float FadeOutTime, float DeltaTime);

	/**
	 * Exponential smoothing towards Target with separate rise (Attack) and fall (Release) time constants; 0 or less is
	 * instant. Used for the ambience intensity and the measured space.
	 */
	CROWDAUDIO_API float StepToward(float Current, float Target, float DeltaTime, float Attack, float Release);

	/**
	 * Footstep cadence from distance walked: Phase advances by Speed * DeltaTime / Stride and every whole stride is
	 * one step. Returns the number of steps taken this update (more than 1 after a long frame). Below MinSpeed the
	 * agent counts as standing: no steps and the phase is kept. Speeds and lengths in cm(/s).
	 */
	CROWDAUDIO_API int32 AdvanceStepPhase(float& Phase, float Speed, float MinSpeed, float Stride, float DeltaTime);

	/**
	 * Picks one of Num sounds from Random01 (0-1), never Last, so the same footstep isn't played twice in a row.
	 * Last = INDEX_NONE (or out of range) picks among all of them. Num 1 always gives 0, Num 0 or less INDEX_NONE.
	 */
	CROWDAUDIO_API int32 PickOtherIndex(int32 Last, int32 Num, float Random01);
}
