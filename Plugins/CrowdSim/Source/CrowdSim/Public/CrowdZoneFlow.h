#pragma once

#include "CoreMinimal.h"
#include "CrowdLanePreference.h"
#include "CrowdLaneTuning.h"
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
 * Who a corridor zone lets through which way (its ECrowdLaneFlow), an alternating zone's switching, and when an agent goes
 * against a zone's flow. No world and no settings needed: UCrowdZoneSubsystem::CheckAccess gives it what the world knows
 * and its timings (FCrowdFlowTuning, from UCrowdLaneSettings' Flow section). Phase 4's queueing (how long agents wait,
 * cutting in) builds on this.
 *
 * What each flow does is asked through the traits below, not by comparing against ECrowdLaneFlow values elsewhere: a new
 * flow (a queue, a timed gate) then means a case in DecideAccess and its answers here.
 */
namespace CrowdZoneFlow {
	// ---- What each flow does ----

	// Its lanes go both ways (half each way, walkers keeping left); otherwise they all go one way
	constexpr bool HasLanesBothWays(ECrowdLaneFlow Flow) { return Flow == ECrowdLaneFlow::TwoWay; }

	// It's closed to one way (one-way, or an alternating zone's other way): it shows an arrow, and agents may go against it
	constexpr bool IsDirectional(ECrowdLaneFlow Flow) { return !HasLanesBothWays(Flow); }

	// It turns round now and then (its lanes are rebuilt the other way), so its way is FCrowdAlternatingState's
	constexpr bool CanTurn(ECrowdLaneFlow Flow) { return Flow == ECrowdLaneFlow::Alternating; }

	// It needs the agents in it counted (UCrowdZoneSubsystem::CountAgents): it only turns once it's empty
	constexpr bool CountsAgentsInside(ECrowdLaneFlow Flow) { return CanTurn(Flow); }

	// Only routes along its lanes may go through it (a plain navmesh walk, wandering, keeps out; a route none of whose lanes
	// it can take treats it as closed): its flow is directional, it has a Max inside (a gantry) or a belt (an escalator)
	// Agents must go its one way, whoever they are (its Flow mandatory is on): a way against it is not taken
	inline bool IsMandatoryOneWay(const FCrowdZoneSettings& Settings) { return Settings.bFlowMandatory && Settings.Flow == ECrowdLaneFlow::OneWay; }

	inline bool IsLaneOnly(const FCrowdZoneSettings& Settings) {
		return IsDirectional(Settings.Flow) || Settings.MaxAgentsInside > 0 || Settings.BeltCmPerSecond > 0.f;
	}

	// Lane claims on it are timed at the slowest walk (FCrowdLaneChoiceTuning::MinClaimSpeed), not the agent's own speed:
	// claims keep it from turning while agents are on their way, so they mustn't run out before a slowed agent gets there
	constexpr bool ClaimsAtCrowdPace(ECrowdLaneFlow Flow) { return CanTurn(Flow); }

	/**
	 * What kinds of zone this one is (ECrowdZoneKind), which a personality may be kept out of: a gate (a Max inside) that is not
	 * accessible is a StandardGate, a belt climbing more than MinEscalatorRiseCm along its line (RiseCm, cm: an escalator; a flat
	 * travelator is neither) an Escalator. Accessible zones (a wide gantry, a lift) are none
	 */
	inline ECrowdZoneKind KindsOf(const FCrowdZoneSettings& Settings, double RiseCm, double MinEscalatorRiseCm) {
		ECrowdZoneKind Kinds{ ECrowdZoneKind::None };
		if (Settings.bAccessible) return Kinds;
		if (Settings.MaxAgentsInside > 0) Kinds |= ECrowdZoneKind::StandardGate;
		if (Settings.BeltCmPerSecond > 0.f && FMath::Abs(RiseCm) > MinEscalatorRiseCm) Kinds |= ECrowdZoneKind::Escalator;
		return Kinds;
	}

	// ---- Deciding ----

	/**
	 * Whether a zone of this flow lets an agent through going Direction (+1 along its line, -1 against) now. LanesDirection:
	 * the way a one-way zone's lanes go. bInIt: the agent is already in it or going through it (its route starts or ends in
	 * it, or its last route goes through it): always let through, so it gets out and the zone empties. OthersInIt: other
	 * agents in it or heading into it.
	 * An alternating zone's State is updated: an agent wanting the other way waits, starting the hold (after the zone's
	 * MaxHoldSeconds nobody new is let in its current way; waiters who stop asking for Tuning's OppositeRequestLapseSeconds
	 * hold nothing up), and asks it to switch once it's empty (unless it turned within Tuning's MinOpenSeconds).
	 * Doesn't take the agent in (BuildRoute's lane claims do)
	 */
	CROWDSIM_API ECrowdZoneAccess DecideAccess(const FCrowdZoneSettings& Settings, int32 LanesDirection, FCrowdAlternatingState& State,
		int32 Direction, bool bInIt, int32 OthersInIt, double Now, const FCrowdFlowTuning& Tuning);

	// After a zone's lanes were built going Direction: a fresh start that way (TurnedAt = Now if it turned)
	CROWDSIM_API void OnBuilt(FCrowdAlternatingState& State, int32 Direction, int32 PreviousDirection, double Now);

	/**
	 * Whether an agent closed out of a zone (going against its flow) walks through it against the flow rather than go round
	 * it or wait: only where the zone allows it (not bFlowMandatory) and the agent does it (Preference), and not against a
	 * belt faster than Tuning's MaxBeltShareAgainst of its speed. Then if there's no way round (bWayRound off), or the way
	 * round is longer (ExtraRound cm more than its route through the zone) than the agent walks rather than go against a
	 * flow. A belt it walks against counts as the extra distance it would have walked in the time it loses on the zone's
	 * Stretch (cm). Speed: the agent's own (cm/s)
	 */
	CROWDSIM_API bool ShouldGoAgainstFlow(const FCrowdZoneSettings& Settings, const FCrowdLanePreference& Preference, float Speed, double Stretch,
		bool bWayRound, double ExtraRound, const FCrowdFlowTuning& Tuning);
}
