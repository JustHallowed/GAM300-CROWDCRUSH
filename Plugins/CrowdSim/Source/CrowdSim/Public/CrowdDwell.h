#pragma once

#include "CoreMinimal.h"
#include "CrowdLaneTuning.h"

/**
 * Where an agent stops between steps, with no world and no Mass: the judging of a place to stand (the Dwell task gathers the facts and walks the agent
 * there). One judgement covers what people do: where they stand is fine, so they pause; a better place is near, so they step aside; a place they like
 * is further off, so they go and stand there. Everything tunable is FCrowdDwellTuning, and the agent's own traits (Curiosity, Pace, Patience) set how far it
 * looks, how much a walk costs it and how crowded a place it puts up with.
 */
namespace CrowdDwell {
	// The distance (cm) of "nothing near": no place to keep clear on that floor, no wall within reach
	constexpr float NoneNear{ TNumericLimits<float>::Max() };

	// What is known of a place an agent could stand in
	struct FSpotFacts {
		// How far it is from where the agent stands (cm, a straight line: the path is not measured)
		float DistanceCm{ 0.f };
		// How far it is from the nearest place to keep clear (a queue, a mouth, a lobby: ICrowdQueueOwner::GetKeepClearDistance), cm; negative: inside one
		float ClearCm{ NoneNear };
		// How far the nearest wall is (cm); NoneNear if none is within reach
		float WallCm{ NoneNear };
		// How crowded it is there (people per m², the agent itself left out)
		float DensityPerM2{ 0.f };
	};

	// What an agent makes of the facts: from its traits and the tuning (WeightsFor)
	struct FWeights {
		float Wall;
		float Density;
		float Walk;
		// The crowd it puts up with (people per m²) and how far it looks (cm)
		float DensityTolerance;
		float ReachCm;
	};

	CROWDSIM_API FWeights WeightsFor(const FCrowdDwellTuning& Tuning, float Curiosity, float Pace, float Patience);

	// Whether a place is somewhere to stand at all: clear of the places to keep clear and not more crowded than the agent puts up with
	CROWDSIM_API bool IsAdmissible(const FSpotFacts& Facts, const FWeights& Weights, const FCrowdDwellTuning& Tuning);

	// A place's worth to the agent: the wall's appeal, less the crowd's and the walk's. Higher is better. Meaningful for admissible places
	CROWDSIM_API float Score(const FSpotFacts& Facts, const FWeights& Weights, const FCrowdDwellTuning& Tuning);

	// The worth of a place that is not somewhere to stand
	constexpr float NotAPlace{ -TNumericLimits<float>::Max() };

	// Which of Scores the agent takes: one of those within Tolerance (a difference of score) of the best, at Roll (0..1); INDEX_NONE if none is a place
	CROWDSIM_API int32 Choose(TConstArrayView<float> Scores, float Tolerance, float Roll);

	// How long it stays (s): by Patience, varied by Roll (0..1) about the centre
	CROWDSIM_API float StaySeconds(const FCrowdDwellTuning& Tuning, float Patience, float Roll);

	// The speed it walks to its place at (cm/s), from its walking speed
	CROWDSIM_API float WalkSpeed(const FCrowdDwellTuning& Tuning, float Pace, float WalkSpeedCmPerSecond);

	// Whether the agent should go on from where it stands (the look while it stays): the place is within the keep-clear distance of something (a queue formed
	// beside it: at once), or the crowd there grew past what it puts up with by more than DensityLeaveMargin (a place chosen just under the limit is not left at
	// the first look)
	CROWDSIM_API bool ShouldMoveOn(const FSpotFacts& Here, const FWeights& Weights, const FCrowdDwellTuning& Tuning);

	// A place round the agent from two rolls (0..1): uniform over the disc of radius ReachCm; the offset from where it stands (cm)
	CROWDSIM_API FVector2D CandidateOffset(float AngleRoll, float DistanceRoll, float ReachCm);

	// What it does with its choice: nothing is a place (it hovers a moment), the place is where it stands (it pauses), or it walks there
	enum class EDecision : uint8 { Nowhere, Pause, Walk };
	CROWDSIM_API EDecision Decide(int32 Chosen, float DistanceCm, float ArriveCm);
}
