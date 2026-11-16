#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"

struct FCrowdGateTuning;

// An agent asking to go into a zone with a Max inside (FCrowdZoneGate::AskToEnter): where it is and who it is
struct FCrowdGateAsk {
	// How far in from the mouth it goes in by (cm, negative before it)
	double Along{};
	// The end it goes in by: +1 along the zone's line, -1 against
	int32 Direction{ 1 };
	// Its personal space (body radius kept clear, cm) and walking speed (cm/s), from its personality
	float PersonalSpace{};
	float Speed{};
};

/**
 * How many agents a zone takes at a time: its Max inside (FCrowdZoneSettings::MaxAgentsInside; a gantry: 1), and the queue
 * at its mouth. Not the Throughput Gate (AThroughputTrigger), which only counts agents crossing a plane.
 *
 * Agents whose route goes into it ask near its mouth or the back of its queue (AskToEnter). While it's full they queue in
 * single file, in the order they joined: each has a place along the zone's line, the front one FCrowdGateTuning::
 * HoldDistance before the mouth and each other one behind the one ahead by their two personal spaces, and walks there at its
 * own speed (UCrowdZoneAgentProcessor). As the zone empties the front one goes in (Update, every frame, with the agents in
 * it) and the others move up a place. One let in that didn't get in in time, asking again, keeps its turn.
 *
 * Its load is the agents in it (standing or walking, whichever way) plus those let in that haven't got in yet, so two agents
 * at the mouth aren't both let in. An agent in it near the mouth that wasn't let in (pushed in by the crowd) queues like the
 * others and walks back out to its place; queued, it isn't counted (it would keep itself out of an empty gantry), so a
 * pushing crowd can briefly put one more in than its Max inside. One let in that doesn't get in in the time it takes to walk
 * there at its speed plus AdmitSeconds (it went another way) gives its place back; one that stops asking leaves the queue
 * after AskLapseSeconds. Each queued agent's place and the way it goes in are kept with it, so it keeps its place while the
 * zone's lanes are rebuilt (an alternating gantry turning drops the lane claims that say which way it goes in).
 *
 * A queue that hasn't moved (nobody let in, nobody come out, since agents started waiting) is jammed for an agent after its
 * own patience (IsJammed; FCrowdGateTuning::GiveUpAfter): someone stands in the zone, or anything else keeps it from
 * emptying. The agent then stops counting as waiting its turn, so Walk To Destination's stuck check sends it round another
 * way.
 *
 * Needs no world: the time is passed in. Not thread-safe: UCrowdZoneSubsystem calls it under its FlowLock.
 */
class CROWDSIM_API FCrowdZoneGate {
public:
	// Agent wants to go in at Now: true if it may (let in already, or there's room and nobody queued). False: it's in the
	// queue until it's let in or stops asking, and OutPlaceAlong is its place in it (cm along the zone from the mouth it goes
	// in by, negative: before it). MaxInside 0: no limit
	bool AskToEnter(FMassEntityHandle Agent, int32 MaxInside, double Now, const FCrowdGateAsk& Ask, const FCrowdGateTuning& Tuning,
		double& OutPlaceAlong);

	// This frame's agents in the zone: those let in that got in and have come out leave, places not taken in time are given
	// back, agents that stopped asking leave the queue, the front of the queue is let in while there's room, and the others
	// move up
	void Update(TConstArrayView<FMassEntityHandle> InsideNow, int32 MaxInside, double Now, const FCrowdGateTuning& Tuning);

	// Agents in it or let in (as of the last Update or admission)
	int32 GetLoad() const { return Load; }

	// Whether it has no room for another agent now
	bool IsFull(int32 MaxInside) const { return MaxInside > 0 && Load >= MaxInside; }

	// Whether Agent was let in and hasn't been through yet
	bool IsAdmitted(FMassEntityHandle Agent) const { return Admitted.Contains(Agent); }

	// Whether Agent is waiting to be let in
	bool IsQueued(FMassEntityHandle Agent) const { return Queue.Contains(Agent); }

	// The way a queued agent goes in (as it last asked); unset if it isn't queued
	TOptional<int32> GetQueuedDirection(FMassEntityHandle Agent) const;

	// How far before the mouth the back of the queue reaches (cm; 0 with nobody queued)
	double GetQueueDepth() const { return QueueDepth; }

	// How many queued agents are ahead of Agent (all of them if it isn't queued)
	int32 CountAhead(FMassEntityHandle Agent) const;

	// How long (s) an agent with Ahead others before it in the queue waits to be let in: the turns before it, each taking
	// the time it measured between letting queued agents in (FCrowdGateTuning::ServiceSmoothing), or Fallback (s; the
	// asker's own walk through the zone) before it has measured any
	double EstimateWait(int32 Ahead, int32 MaxInside, double Fallback) const;

	// Whether its queue hasn't moved for GiveUpSeconds (an agent's patience, FCrowdGateTuning::GiveUpAfter)
	bool IsJammed(double Now, double GiveUpSeconds) const { return Now - LastMoved > GiveUpSeconds; }

	// Agent no longer goes in (its route changed, or its walk ended): out of the queue, and a place it was given is free
	void Leave(FMassEntityHandle Agent);

	// Forgets everyone (its Max inside was turned off)
	void Reset();

private:
	struct FAdmission {
		// Not in by then: its place is given back
		double Until{};
		bool bGotIn{ false };
		// When it joined the queue
		double FirstAsked{};
	};
	struct FWaiting {
		double FirstAsked{};
		double LastAsked{};
		// As it last asked
		FCrowdGateAsk Ask;
		// Its place in the queue (see AskToEnter)
		double PlaceAlong{};
	};

	TMap<FMassEntityHandle, FAdmission> Admitted;
	TMap<FMassEntityHandle, FWaiting> Queue;
	// Agents whose place let in lapsed: asking again within AskLapseSeconds (still at the mouth), they keep their turn
	struct FLapsedTurn {
		// When it joined the queue, and when its place lapsed
		double FirstAsked{};
		double Since{};
	};
	TMap<FMassEntityHandle, FLapsedTurn> Lapsed;
	// The agents in it at the last Update
	TSet<FMassEntityHandle> Inside;
	int32 Load{};
	double QueueDepth{};
	// When its queue last moved: someone let in or come out, or the first agent started waiting
	double LastMoved{};
	// The time between letting queued agents in, smoothed (0: not measured yet)
	double ServiceSeconds{};
	// When a queued agent was last let in with others still waiting: the start of the next turn measured. 0 whenever the
	// queue empties (let in, left, gave up), so idle time is never measured as a turn
	double LastAdmittedWithQueue{};

	// Lets Agent (in the queue since Joined) in now; it has as long as it takes to walk to the mouth from where it asked,
	// plus AdmitSeconds
	void Admit(FMassEntityHandle Agent, const FCrowdGateAsk& Ask, double Joined, double Now, const FCrowdGateTuning& Tuning);

	// Whether A is ahead of B in the queue: it joined first; joined together (a spawner's batch), nearer the mouth
	static bool IsAhead(const FWaiting& A, const FWaiting& B);

	// Gives every queued agent its place, in the order they joined (joined together: nearer the mouth first)
	void PlaceQueue(const FCrowdGateTuning& Tuning);
};
