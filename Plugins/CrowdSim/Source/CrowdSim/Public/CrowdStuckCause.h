#pragma once

#include "CoreMinimal.h"
#include "CrowdLaneTuning.h"

// What an agent declared stuck (Walk To Destination's progress check) was stuck on, for finding out what the jams are: diagnostics only, nothing
// decides anything by it. Pure, free of the world: the task gathers the neighbours and the place, UCrowdAgentDiagnostics tallies the causes.
// Vectors are in the floor plane (Z ignored)

// The agent most in its way ahead, by where that one means to go (its move target's, as passing judges it)
enum class ECrowdStuckBlocker : uint8 {
	// Coming at it: a head-on stand-off (what passing is for)
	Oncoming,
	// Going its way: stuck behind a stalled stream or a queue
	SameWay,
	// Across its way
	Crossing,
	// Standing or barely meaning to move (a queue, someone dwelling)
	Standing,
	// No agent in its way: a wall, the navmesh, its path
	Nothing,
	Num
};

// Where it was stuck, by its distance from the places agents queue, pass or get on and off (ICrowdQueueOwner::GetKeepClearDistance: lane-only
// zones' strips, lift lobbies)
enum class ECrowdStuckPlace : uint8 {
	// In such a place
	InKeepClear,
	// Within Dwell's KeepClearCm of one: at a zone's mouth, by a lobby
	NearKeepClear,
	// Elsewhere
	OpenFloor,
	Num
};

// One other agent near the stuck one: where it is relative to it, and the velocity it means to walk at
struct FCrowdStuckNeighbour {
	FVector Offset{ FVector::ZeroVector };
	FVector IntendedVelocity{ FVector::ZeroVector };
};

namespace CrowdStuckCause {
	/**
	 * The agent most in the way of one heading along Forward (unit) and what it is doing: the one CrowdPassing::Ask rates highest within Reach
	 * ahead and HalfWidth to the side, judged by passing's MinSpeedCmPerSecond (under it: Standing) and MinOpposition (oncoming at or under
	 * -MinOpposition, going its way at or over it, else crossing). Nothing if none is in the way or Forward is zero.
	 * HalfWidth is meant to be the bodies' (BodyHalfWidth), narrower than passing's: with passing's margin someone walking alongside outranks
	 * someone right ahead
	 */
	CROWDSIM_API ECrowdStuckBlocker ClassifyBlocker(const FVector& Forward, TConstArrayView<FCrowdStuckNeighbour> Neighbours, float Reach, float HalfWidth,
		const FCrowdPassingTuning& Tuning);

	// How far to the side of an agent of Radius another physically blocks it: two bodies of its size touching
	inline float BodyHalfWidth(float Radius) { return Radius * 2.f; }

	// Where it is by ClearCm, its distance from the nearest place kept clear (negative inside one), and NearCm (Dwell's KeepClearCm)
	CROWDSIM_API ECrowdStuckPlace ClassifyPlace(float ClearCm, float NearCm);

	// Names for logs and tools (snake case, as the layout agent's JSON)
	CROWDSIM_API const TCHAR* NameOf(ECrowdStuckBlocker Blocker);
	CROWDSIM_API const TCHAR* NameOf(ECrowdStuckPlace Place);
}
