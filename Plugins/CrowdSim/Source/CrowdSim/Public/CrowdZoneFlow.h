#pragma once

#include "CoreMinimal.h"
#include "CrowdZoneTypes.h"

/**
 * An alternating zone's state: the way it goes now and its switching. Direction is the way its lanes go, or are about to:
 * a requested switch turns it at once (UCrowdZoneSubsystem::SwitchAlternatingZones) and the lanes follow at the next build,
 * until which bSwitchRequested keeps everyone out.
 */
struct FCrowdAlternatingState {
	// +1 along its line, -1 against
	int32 Direction{ 1 };
	// When agents started waiting for the other way, and when one last did (world seconds; -1: none)
	double OppositeWaitingSince{ -1. };
	double OppositeLastWaited{ -1. };
	// It's empty and an agent wants the other way: its lanes are rebuilt that way (until then nobody new is let in)
	bool bSwitchRequested{ false };
	// When it last turned (world seconds)
	double TurnedAt{ TNumericLimits<double>::Lowest() };
};

// Whether a zone lets an agent through its way now
enum class ECrowdZoneAccess : uint8 {
	Allowed,
	// A one-way zone the other way: never
	WrongWay,
	// An alternating zone going the other way, emptying or switching: later
	Wait,
};

/**
 * Who a corridor zone lets through which way (its ECrowdLaneFlow), and an alternating zone's switching. No world needed:
 * UCrowdZoneSubsystem::CheckAccess gives it what the world knows. Phase 4's queueing (how long agents wait, cutting in)
 * builds on this.
 */
namespace CrowdZoneFlow {
	// Agents waiting for the other way count for this long (s) after the last one asked: those still waiting ask again when
	// they retry, well within it; once they've all gone another way, the zone's current way isn't held up for them
	constexpr double WaitingLapseSeconds{ 10. };

	// After turning, a zone keeps its new way at least this long (s; at most its MaxHoldSeconds) before the old way can turn
	// it back, so the agents who were waiting for it get in
	constexpr double MinOpenSeconds{ 5. };

	/**
	 * Whether a zone of this flow lets an agent through going Direction (+1 along its line, -1 against) now. LanesDirection:
	 * the way a one-way zone's lanes go. bInIt: the agent is already in it or going through it (its route starts or ends in
	 * it, or its last route goes through it): always let through, so it gets out and the zone empties. OthersInIt: other
	 * agents in it or heading into it.
	 * An alternating zone's State is updated: an agent wanting the other way waits, starting the hold (after MaxHoldSeconds
	 * nobody new is let in its current way), and asks it to switch once it's empty (unless it turned within MinOpenSeconds).
	 * Doesn't take the agent in (BuildRoute's lane claims do)
	 */
	CROWDSIM_API ECrowdZoneAccess DecideAccess(const FCrowdZoneSettings& Settings, int32 LanesDirection, FCrowdAlternatingState& State,
		int32 Direction, bool bInIt, int32 OthersInIt, double Now);

	// After a zone's lanes were built going Direction: a fresh start that way (TurnedAt = Now if it turned)
	CROWDSIM_API void OnBuilt(FCrowdAlternatingState& State, int32 Direction, int32 PreviousDirection, double Now);
}
