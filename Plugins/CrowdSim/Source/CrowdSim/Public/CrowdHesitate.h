#pragma once

#include "CoreMinimal.h"
#include "CrowdLaneTuning.h"

/**
 * Hesitating at a choice point, with no world and no Mass: whether an unsure agent stops to look before it goes on to a gantry, an escalator or a lift, and for
 * how long. The agent that stops is the unsure one (Nervousness), more so in a crowd; it never stops in a crowd it can't stand in or in the way of a queue (the
 * caller checks that with the Dwell facts). Walk To Destination asks at its progress checks and plans again once the pause is over, which is the second look.
 * Each choice point is rolled once for a walk, and the rolls are hashes of the agent's seed and the point (no random numbers drawn), so a replay rolls the same.
 */
namespace CrowdHesitate {
	// Whether DistanceCm (from the agent to the choice point's strip) is in the band where it may stop: outside where people queue, near enough to be deciding
	CROWDSIM_API bool IsInBand(float DistanceCm, const FCrowdHesitateTuning& Tuning);

	// The chance (0..1) that it stops at a choice point: by Nervousness, raised by how crowded it is there against what it puts up with (a crowd makes the unsure
	// stop, not the sure)
	CROWDSIM_API float Chance(const FCrowdHesitateTuning& Tuning, float Nervousness, float DensityPerM2, float DensityTolerance);

	// How long it stops (s): by Nervousness, varied by Roll (0..1) about the centre
	CROWDSIM_API float PauseSeconds(const FCrowdHesitateTuning& Tuning, float Nervousness, float Roll);

	// What the agent does at a choice point now. bRolled: the point's roll is used up (it was in the band, so this was its look at it, whatever came of it): the caller
	// remembers the point and does not ask again for it. bStops: it stops, for PauseSeconds
	struct FDecision {
		bool bRolled{ false };
		bool bStops{ false };
		float PauseSeconds{ 0.f };
	};

	// bAlreadyRolled: it has looked at this point on this walk. bAdmissible: where it stands is a place it could stand in (Dwell's rule: clear of queues, not too
	// crowded). ChanceRoll and PauseRoll are 0..1 (hashes: two different ones)
	CROWDSIM_API FDecision Decide(const FCrowdHesitateTuning& Tuning, bool bAlreadyRolled, float DistanceCm, bool bAdmissible, float Nervousness, float DensityPerM2,
		float DensityTolerance, float ChanceRoll, float PauseRoll);
}
