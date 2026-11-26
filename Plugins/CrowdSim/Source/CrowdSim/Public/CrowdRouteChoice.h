#pragma once

#include "CoreMinimal.h"

struct FCrowdRoutePreference;
struct FCrowdRouteChoiceTuning;
struct FCrowdZoneCost;

/**
 * What a stretch of walking costs one agent (smart pathing). Pure numbers in, numbers out, no world: the path search's cost
 * function (FCrowdAgentCostFilter) describes each step it takes (FStep) and the agent's FCrowdRoutePreference weighs it, so the
 * model is tested with explicit values like CrowdLaneRouting and CrowdZoneFlow. The tunables are FCrowdRouteChoiceTuning's. The
 * judgement of a whole way through a zone (JudgeZoneWay) reads a snapshot's per-zone numbers (FCrowdZoneCost), plain data.
 *
 * Nothing here knows what a gantry, an escalator or a ramp is. A step has a length, a climb, a belt under it and a crowd in its
 * lane; the cost is what it feels like to the agent, in seconds, each times a weight from its personality:
 *   Time   the walk, at its own pace; on a belt its pace plus the belt's, or the belt's alone when it stands
 *   Effort climbing under its own power (stairs, a ramp, walking up an escalator, less the steps a belt takes for it)
 *   Crowd  the discomfort of the agents heading into the same lane
 * and, once where a queue forms (the way into a lane or a gate), the Wait there. So a commuter (hurried: time dear, effort
 * cheap) walks up the escalator, takes the stairs once the walking lanes are jammed (the queue costs more than the climb), and
 * the elderly stand on it: the cheapest way for that agent, which the path search finds, not a rule.
 */
namespace CrowdRouteChoice {
	// One step of a route, in one polygon, or a whole pass through a lane (as long as the lane): how far, how much higher, what is
	// under it and who is in its way
	struct FStep {
		// How far it goes (cm)
		float LengthCm{};
		// Height gained along it (cm; negative: lost)
		float ClimbCm{};
		// A belt's speed along the agent's way (cm/s; negative: against it; 0: not a belt, or stairs and open floor)
		float BeltCmPerSecond{};
		// Agents heading into each lane it could use, per lane (their routes' claims): the walking lanes', and, on a belt, the
		// standing lanes' (an escalator's etiquette: standers keep to the left). Open floor: 0
		float WalkLoadPerLane{};
		float StandLoadPerLane{};
		// The whole lane's length (cm), which is what holds agents: 0 for open floor, which has no lane to fill
		float LaneStretchCm{};
		// Open floor only (no lane: LaneStretchCm 0): how many people per m² are where the step is (FCrowdDensityField). A crowd slows
		// walking (DensitySpeedShare) and is uncomfortable to walk through; a lane's crowd is its load instead
		float DensityPerM2{};
	};

	// What a step costs an agent, in seconds as it feels them: unweighted, for the debug view, and the weighted total
	struct FStepCost {
		float Time{};
		float Effort{};
		float Crowd{};
		float Total{};
	};

	// The wait (s) of agents that don't fit on a stretch of lane: LoadPerLane agents into a lane of StretchCm that holds
	// StretchCm / HeadwayCm of them, each one over adding the time a lane takes to pass one agent (HeadwayCm / SpeedCmPerSecond)
	CROWDSIM_API double LaneWaitSeconds(double LoadPerLane, double StretchCm, double SpeedCmPerSecond, double HeadwayCm);

	// The effort (seconds, unweighted) of gaining ClimbCm (negative: losing) under its own power, scaled by OwnSteps (the share
	// of the steps it takes itself per cm it gets along, relative to walking on the flat: 1 on stairs, less on a belt that
	// carries it, 0 standing, more against a belt: MinNetSpeedShare caps it)
	CROWDSIM_API double ClimbEffortSeconds(double ClimbCm, double OwnSteps, const FCrowdRouteChoiceTuning& Tuning);

	// How much of its pace an agent keeps walking through a crowd of DensityPerM2 people per m²: all of it with nobody, falling to
	// FCrowdRouteChoiceTuning::MinDensitySpeedShare at the jam density
	CROWDSIM_API double DensitySpeedShare(double DensityPerM2, const FCrowdRouteChoiceTuning& Tuning);

	// The speed along a stretch (cm/s): its own pace and the belt's (negative: against it, never less than
	// FCrowdRouteChoiceTuning::MinNetSpeedShare of its pace). OwnSpeed 0: standing, carried by the belt alone
	CROWDSIM_API double NetSpeed(double OwnSpeed, double BeltCmPerSecond, const FCrowdRouteChoiceTuning& Tuning);

	// What Step costs an agent with Preference, walking it (bWalking) or standing on its belt, carried (a step with no belt is
	// always walked). Time, effort and crowd; the wait is EntryWaitSeconds, paid once where the lane is entered
	CROWDSIM_API FStepCost StepCost(const FStep& Step, bool bWalking, const FCrowdRoutePreference& Preference, const FCrowdRouteChoiceTuning& Tuning);

	// A whole pass through a lane (Whole: a step as long as the lane), walked or stood: what it costs the agent in all
	struct CROWDSIM_API FPassCost {
		// The steps' cost, in weighted seconds (StepCost)
		double StepsWeighted{};
		// The wait at the way in, unweighted seconds (EntryWaitSeconds), and the speed along the pass it was worked out at
		double EntryWaitSeconds{};
		double NetCmPerSecond{};

		// What it costs in all, in weighted seconds
		double Total(const FCrowdRoutePreference& Preference) const;
	};
	CROWDSIM_API FPassCost PassCost(const FStep& Whole, bool bWalking, double GateWaitSeconds, const FCrowdRoutePreference& Preference,
		const FCrowdRouteChoiceTuning& Tuning);

	// The wait (s) at the way into a lane, unweighted: a stretch of lane holds its length / headway agents, the ones over queue
	// (LaneWaitSeconds at SpeedCmPerSecond, the speed it moves along it); a gate (Max inside) tells its own wait, which already
	// counts the queue and those on their way (FCrowdZoneGate::EstimateWait): the larger of the two, not both
	CROWDSIM_API double EntryWaitSeconds(double LoadPerLane, double LaneStretchCm, double SpeedCmPerSecond, double GateWaitSeconds,
		const FCrowdRouteChoiceTuning& Tuning);

	// Whether an agent crosses a belt walking rather than standing: the cheaper of the two for it over a whole pass (the step's
	// LengthCm the belt's length), wait at the way in included. A belt going the other way, a preference that doesn't walk on
	// belts (belt etiquette: bMayWalkOnBelts) or a belt without walking lanes (bHasWalkingLanes false): not walked
	CROWDSIM_API bool WalksBelt(const FStep& WholePass, bool bHasWalkingLanes, double GateWaitSeconds, const FCrowdRoutePreference& Preference,
		const FCrowdRouteChoiceTuning& Tuning);

	// A factor near 1 (1 +- Share) that is the same for the same Seed and Key and different for others: how an agent
	// misjudges one zone, a little, for good (its Curiosity: a share of its cost it doesn't know, like where the queue is). From
	// a hash, not a random stream: stable all walk, so planning again doesn't change its mind, and a replay, which restores the
	// seed, judges the same
	CROWDSIM_API double NoiseFactor(int32 Seed, int32 Key, double Share);

	// A number from 0 to 1 that is the same for the same Seed and Key and different for others (the hash NoiseFactor spreads): an
	// agent's own, stable chance of doing something for a zone, without drawing from its random stream
	CROWDSIM_API double HashUnit(int32 Seed, int32 Key);

	// How much of what is DistanceCm away an agent sees (0..1): all of it within VisionReachCm, less and less over VisionFadeCm,
	// none beyond. VisionReachCm 0: everything (limited vision off)
	CROWDSIM_API double Visibility(double DistanceCm, const FCrowdRouteChoiceTuning& Tuning);

	// What one way through a zone (a snapshot's FCrowdZoneCost) is to an agent as a whole: whether it walks the belt, the lane loads it
	// sees (bOwn: its own claim not counted; Seen, 0..1: how much of the queue it sees, CrowdRouteChoice::Visibility) and what getting
	// in costs it
	struct FWayJudgement {
		bool bWalks{ true };
		float WalkLoad{};
		float StandLoad{};
		// The wait at the way in in seconds (the closed way's penalty in it), and what that costs the agent: times its weight of
		// waiting and its pace (cm), and its misjudging of the zone (Noise)
		double WaitSeconds{};
		double EntryCm{};
		// Walking into the zone this way is against its flow and not allowed to this agent (the flow is mandatory, or it doesn't
		// consider going against it: AgainstFlowChanceByDefiance): a path never takes it. WaitSeconds is still filled in: the filter clears this for an agent that already
		// stands in the zone, which must be able to leave it, and then uses it
		bool bForbidden{ false };
	};
	CROWDSIM_API FWayJudgement JudgeZoneWay(const FCrowdZoneCost& Zone, int32 Way, bool bOwn, const FCrowdRoutePreference& Preference,
		const FCrowdRouteChoiceTuning& Tuning, double Noise, double Seen);

	// The way (0 along the zone's line, 1 against it) an agent at Location that heads into the zone goes: the one that is open if only
	// one is (a one-way zone: it can't be the other, wherever the approach bends), else along the line if it is nearer the start (the
	// path search finds it by each step's direction). What reconsidering a route and the debug view both use
	CROWDSIM_API int32 WayInto(const FCrowdZoneCost& Zone, const FVector& Location);

	// The seconds the agent expects to wait getting into a zone by Way as it is now, as far as it sees it: real seconds, not weighted
	// (so a margin in seconds can be compared with it), and not misjudged (the same at two moments): JudgeZoneWay's WaitSeconds with
	// Noise 1. For reconsidering a route
	CROWDSIM_API double ExpectedEntrySeconds(const FCrowdZoneCost& Zone, int32 Way, bool bOwn, const FCrowdRoutePreference& Preference,
		const FCrowdRouteChoiceTuning& Tuning, double Seen);
}
