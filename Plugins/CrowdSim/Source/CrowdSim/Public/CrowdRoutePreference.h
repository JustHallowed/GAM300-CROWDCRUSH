#pragma once

#include "CoreMinimal.h"
#include "CrowdZoneTypes.h"
#include "CrowdZoneTypes.h"

struct FCrowdAgentFragment;
class UCrowdLaneSettings;
struct FCrowdPersonality;
struct FCrowdRouteChoiceTuning;

/**
 * How one agent weighs the cost of a route (smart pathing, CrowdRouteChoice): what a second of walking, a second in a queue, a
 * metre of climbing and a crowd are worth to it, and how much it misjudges what it can't see. Made once when it plans a route
 * (FromPersonality: a few multiplications), and read by its path search's cost function (FCrowdAgentCostFilter), like
 * FCrowdLanePreference by lane planning.
 *
 * Time, wait and effort follow how much of a hurry it is (Pace × (1 - Patience), CrowdTuning::Hurry): a commuter values time
 * and minds queues, and spends effort to save them (walks up the escalator, takes the stairs when it is jammed); the slow or
 * patient don't (they stand on it, and queue for it rather than climb). Crowds are weighed by Nervousness, and how much it
 * misjudges each zone by Curiosity (PerceptionNoise, from its Seed).
 */
struct CROWDSIM_API FCrowdRoutePreference {
	// Its own walking pace (cm/s): how long a stretch takes it, and how much of a belt's way it walks
	float WalkSpeedCmPerSecond{ 150.f };

	// What a second of each is worth to it (1: as it is)
	float TimeWeight{ 1.f };
	float WaitWeight{ 1.f };
	float EffortWeight{ 1.f };
	float CrowdWeight{ 1.f };

	// The share (0..1) of a zone's cost it gets wrong, each zone by its own factor within 1 +- this (CrowdRouteChoice::NoiseFactor
	// of Seed and the zone): 0, it judges every zone as it is
	float PerceptionNoise{ 0.f };

	// How defiant it is (0..1, its personality's Defiance): its chance of considering going against a zone's flow where the zone allows
	// it (FCrowdRouteChoiceTuning::AgainstFlowChanceByDefiance). 0: never
	float Defiance{ 0.f };

	// Whether it is disabled (its personality's), and the kinds of zone it never goes through (its BlockedZones): such a zone is not a way
	// at all for it (CrowdRouteChoice::JudgeZoneWay)
	bool bDisabled{ false };
	ECrowdZoneKind BlockedZones{ ECrowdZoneKind::None };

	// What its factors come from: its decision seed (FCrowdAgentFragment::DecisionSeed), the same all walk to a waypoint
	int32 Seed{ 0 };

	// Whether it walks on belts (FCrowdLanePreference::bWalksOnBelts, which belt etiquette sets from Pace and Patience): a belt it
	// doesn't walk on is costed as standing on it, as it will
	bool bMayWalkOnBelts{ true };

	// Every weight 1, no misjudging: what an agent with no personality, or the tests, use
	static FCrowdRoutePreference Default() { return FCrowdRoutePreference(); }

	// From an agent's fragment: its personality, decision seed and whether its belt etiquette has it walk on belts, with the settings'
	// tuning, at WalkSpeedCmPerSecond (its own: the task knows its movement parameters)
	static FCrowdRoutePreference FromAgent(const FCrowdAgentFragment& Crowd, float WalkSpeedCmPerSecond, const UCrowdLaneSettings& Settings);

	// From the traits an agent walks by now (its hurry already applied: CrowdHurry::Effective), its seed and the settings' tuning. Unlike
	// FromPersonality it works out the belt etiquette from the traits itself. FromAgent uses it, and route checks with a typical agent of a
	// profile (UCrowdPersonalityProfile::Typical)
	static FCrowdRoutePreference FromEffectiveTraits(const FCrowdPersonality& Traits, float WalkSpeedCmPerSecond, int32 Seed, const UCrowdLaneSettings& Settings);

	// From its traits (Pace, Patience, Nervousness, Curiosity), its own walking speed (cm/s), its seed and whether its belt etiquette
	// has it walk on belts (FCrowdLanePreference::bWalksOnBelts)
	static FCrowdRoutePreference FromPersonality(const FCrowdPersonality& Personality, float WalkSpeedCmPerSecond, int32 Seed, bool bInMayWalkOnBelts,
		const FCrowdRouteChoiceTuning& Tuning);
};
