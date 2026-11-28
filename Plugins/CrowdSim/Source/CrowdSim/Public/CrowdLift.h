#pragma once

#include "CoreMinimal.h"
#include "CrowdLaneTuning.h"

struct FCrowdRoutePreference;

/**
 * What using a lift costs an agent deciding whether to take it (smart pathing). Pure numbers in, numbers out, no world: UCrowdLiftSubsystem
 * fills an FView with what an agent can see of a lift, and the agent's own FCrowdRoutePreference weighs the result,
 * as CrowdRouteChoice does for gantries and escalators. The tunables are FCrowdLiftTuning's.
 *
 * What an agent weighs, in the seconds it feels them:
 *   Wait     until the doors open at its stop: the cabin coming from wherever it is (the rest of what it is doing now, the stops it
 *            makes for others on the way), the people who board first, and a whole trip for each cabinful ahead of it
 *   Ride     doors closing, the trip (distance at the lift's speed, accelerating), stops for others, doors opening
 *   Crowd    how full the cabin is when it boards (those who stay in it, those ahead of it, itself): a full cabin is felt, most by the
 *            nervous
 *   Lift     a share it would rather not: a person who could use an escalator or the stairs mostly does (not a disabled agent, who has
 *            no other way, and boards first)
 * The distance to the lift is not here: it is the walk to its door, which the agent's path search already costs like any walk.
 * The estimate is a little optimistic: it counts a stop for each waiting person between the stops (StopsBetween), but a cabin picks its next
 * stop only when it sets off (FCabin), so someone who calls it from between after it left waits for the whole leg and back.
 */
namespace CrowdLift {
	// What the cabin is doing
	enum class EPhase : uint8 {
		// Stopped at a stop with its doors shut and nothing to do
		Idle,
		// Stopped at a stop with its doors open: people get out and in
		DoorsOpen,
		DoorsClosing,
		// Moving to the stop it is heading for
		Travelling,
		DoorsOpening,
	};

	/**
	 * The chance (0..1) that an agent queued at a stop goes in while StillLeaving of those riding to it are not out yet (the cabin holds Capacity): 1 if
	 * none are. Otherwise (1 - Patience) times the room they leave (1 less their share of the cabin) times FCrowdLiftTuning::RushChanceScale, so a patient
	 * agent seldom pushes in and a less patient one the likelier, the fewer are left inside
	 */
	CROWDSIM_API float RushChance(float Patience, int32 StillLeaving, int32 Capacity, const FCrowdLiftTuning& Tuning);

	/**
	 * Whether it goes in now: Roll (0..1) is the agent's own for this opening of the doors (a fixed number: as those leaving thin out, the chance
	 * rises past it and the agent goes in, and the same agent rolls the same each time, which the replay relies on) and goes in if it falls under RushChance
	 */
	CROWDSIM_API bool MayEnterNow(float Patience, int32 StillLeaving, int32 Capacity, float Roll, const FCrowdLiftTuning& Tuning);

	// The priority a disabled agent asks with in a lift's queue (FCrowdQueueAsk::Priority): let in before any other
	constexpr int32 DisabledPriority{ 1 };

	// What an agent can see of the lift now
	struct CROWDSIM_API FView {
		// The floors it serves (cm, ascending)
		TArray<float> StopHeightsCm;
		// The stop it is at, or moving to
		int32 CabinStop{ 0 };
		EPhase Phase{ EPhase::Idle };
		// How long (s) it will go on doing what it does now: the dwell left, the doors' time left, or the trip left
		float PhaseSecondsLeft{ 0.f };
		// How many people are in the cabin, and how many it takes
		int32 Riders{ 0 };
		int32 Capacity{ 8 };
		float SpeedCmPerSecond{ 100.f };
		// People waiting at each stop (any destination), indexed like StopHeightsCm; empty: nobody
		TArray<int32> Waiting;
		// How many of them are disabled (they board first), indexed the same
		TArray<int32> DisabledWaiting;
		// Out of service: nobody can use it
		bool bInService{ true };

		int32 NumStops() const { return StopHeightsCm.Num(); }
		int32 WaitingAt(int32 Stop) const { return Waiting.IsValidIndex(Stop) ? Waiting[Stop] : 0; }
		int32 DisabledWaitingAt(int32 Stop) const { return DisabledWaiting.IsValidIndex(Stop) ? DisabledWaiting[Stop] : 0; }
		bool IsValidStop(int32 Stop) const { return StopHeightsCm.IsValidIndex(Stop); }
	};

	// One trip from a stop to another, as one agent would have it
	struct FTrip {
		// False: out of service, or no such stops, or the same one twice (the rest is not filled in)
		bool bAvailable{ false };
		// Seconds until the doors are open at its stop and it is aboard (the cabin coming, those boarding first, whole trips for those
		// beyond the cabin's room), and from there to the doors open at its destination
		double WaitSeconds{};
		double RideSeconds{};
		// How full the cabin is when it boards (0..1, itself counted)
		double FullShare{};
		// How many cabinfuls are ahead of it
		int32 CabinsAhead{};
	};

	// Which way a trip along a lift's link goes: from the lower stop up, or from the upper stop down
	enum class ELiftDirection : uint8 { Up = 0, Down = 1 };

	/**
	 * How well the two ends of a link (A and B: the points a path or the navmesh gives for it, on the navmesh a little above the floor and a cell or
	 * two in from an edge) fit a lift's lobbies at its lower and upper stop: the sum of how far each end is from its lobby (cm, 0 the best fit), or a
	 * negative number if an end is not at its lobby (Lobby reach, in CrowdLift.cpp). bOutAIsLow: A is the end at the lower lobby. One rule for the
	 * path search's cost (FCrowdAgentCostFilter) and for which lift a route rides (UCrowdLiftSubsystem::FindLeg), so they never pick different lifts
	 */
	CROWDSIM_API double MatchLink(const FVector& A, const FVector& B, const FVector& LowLobby, const FVector& HighLobby, bool& bOutAIsLow);

	// A route that goes by a lift: walk to the lobby of FromStop, ride to ToStop and go on from Exit (where the lift lets it out)
	struct FLeg {
		int32 LiftId{ INDEX_NONE };
		int32 FromStop{ INDEX_NONE };
		int32 ToStop{ INDEX_NONE };
		FVector Lobby{ FVector::ZeroVector };
		FVector Exit{ FVector::ZeroVector };

		bool IsValid() const { return LiftId != INDEX_NONE; }
	};

	// How long (s) the cabin takes to go from a height to another: the distance at its speed and the acceleration, none for no distance
	CROWDSIM_API double TravelSeconds(float FromHeightCm, float ToHeightCm, float SpeedCmPerSecond, const FCrowdLiftTuning& Tuning);

	// How long (s) until the doors are open at Stop, the cabin as View has it: what it is doing finished, the stops it makes for others
	// between, the trip, the doors opening. 0 when they are open there now
	CROWDSIM_API double SecondsUntilOpenAt(const FView& View, int32 Stop, const FCrowdLiftTuning& Tuning);

	/**
	 * The trip of an agent at FromStop for ToStop, with QueueAhead people queuing before it (DisabledAhead of them disabled): a disabled
	 * agent has only the disabled ahead of it count where the tuning has them board first
	 */
	CROWDSIM_API FTrip EstimateTrip(const FView& View, int32 FromStop, int32 ToStop, int32 QueueAhead, int32 DisabledAhead, bool bDisabled,
		const FCrowdLiftTuning& Tuning);

	// What a cabin that full (0..1) costs, unweighted (s): nothing until it is CrowdedShare full, FullCabinDiscomfortSeconds when full
	CROWDSIM_API double DiscomfortSeconds(double FullShare, const FCrowdLiftTuning& Tuning);

	// What Trip costs an agent with Preference, in weighted seconds: its wait and ride (its weights of waiting and of time), the
	// discomfort (its Crowd weight) and, if it isn't disabled, the reluctance. Only for an available trip
	CROWDSIM_API double TripCostSeconds(const FTrip& Trip, bool bDisabled, const FCrowdRoutePreference& Preference, const FCrowdLiftTuning& Tuning);
}
