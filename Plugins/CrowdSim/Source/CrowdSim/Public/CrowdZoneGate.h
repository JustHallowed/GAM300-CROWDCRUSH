#pragma once

#include "CoreMinimal.h"
#include "CrowdQueue.h"

struct FCrowdGateTuning;

// An agent in a zone with a Max inside (FCrowdZoneGate::Update): how far it is from either end, along the zone (cm)
struct FCrowdGateOccupant {
	FMassEntityHandle Agent;
	// From the first end (the mouth of agents going along the zone's line) and from the last
	double DepthForward{};
	double DepthBackward{};
};

/**
 * How many agents a zone takes at a time: its Max inside (FCrowdZoneSettings::MaxAgentsInside; a gantry: 1), and the queue
 * at its mouth. Not the Throughput Gate (AThroughputTrigger), which only counts agents crossing a plane.
 *
 * The queue's shared bookkeeping only: who waits, in what turn, at what place, and who goes in next. How each agent
 * queues (walking to its place, when and how it steps up as its place moves on) is its own behaviour, in its StateTree
 * (FQueueAtGateTask); agents whose place moved, that joined or were let in are woken for it (TakeAgentsToWake).
 *
 * Agents whose route goes into it ask near its mouth or the back of its queue (AskToEnter). While it's full they queue, in
 * turn: the front one FCrowdGateTuning::HoldDistance before the mouth, each other one behind the one ahead by their two
 * personal spaces and a gap of its own (impatient agents tailgate), and to one side of the line by a sway of its own, more
 * the further back it stands (a queue isn't a straight line). Its turn is when it joined; an impatient, brisk agent may cut
 * in ahead of some who joined shortly before it (never ahead of the front one).
 *
 * As the zone makes room the front one goes in (Update, every frame, with the agents in it). An agent let in takes up room
 * until it's the zone's pass depth into it (FCrowdZoneSettings::PassDepth, the zone's own: past a gantry's paddles; 0 until
 * it's out): the next one follows it in a step behind, usually let in while still walking up, and never closer behind it
 * than FCrowdGateTuning::EntrySpacing (from wherever it stands), so the spacing is the same at every gantry. Nothing here is about
 * gantries: the zone says how deep its gate is. One let in that didn't get in in time, asking again, keeps its turn.
 *
 * Its load is the agents in it short of the pass depth (and any not let in, pushed in) plus those let in that haven't got in yet,
 * so two agents at the mouth aren't both let in. An agent in it near the mouth that wasn't let in (pushed in by the crowd)
 * queues like the others and walks back out to its place; queued, it isn't counted (it would keep itself out of an empty
 * gantry), so a pushing crowd can briefly put one more in than its Max inside. One let in that doesn't get in in the time it
 * takes to walk there at its speed plus AdmitSeconds (it went another way) gives its place back; one that stops asking
 * leaves the queue after AskLapseSeconds. Each queued agent's place and the way it goes in are kept with it, so it keeps its
 * place while the zone's lanes are rebuilt (an alternating gantry turning drops the lane claims that say which way it goes
 * in).
 *
 * A queue that hasn't moved (nobody let in, nobody come out, since agents started waiting) is jammed for an agent after its
 * own patience (IsJammed; FCrowdGateTuning::GiveUpAfter): someone stands in the zone, or anything else keeps it from
 * emptying. The agent then stops counting as waiting its turn, so Walk To Destination's stuck check sends it round another
 * way.
 *
 * The queueing itself (turns, places, cutting in, giving a turn back) is the generic FCrowdQueue, shared with the lift; this class says what a zone
 * lets in: its room (Max inside, Load) and the spacing behind the one let in ahead.
 *
 * Needs no world: the time is passed in. Not thread-safe: UCrowdZoneSubsystem calls it under its FlowLock.
 */
class CROWDSIM_API FCrowdZoneGate : public FCrowdQueue {
public:
	// Agent wants to go in at Now: true if it may (let in already, or there's room and nobody queued). False: it's in the
	// queue until it's let in or stops asking, and OutSpot is its place in it. MaxInside 0: no limit
	bool AskToEnter(FMassEntityHandle Agent, int32 MaxInside, double Now, const FCrowdGateAsk& Ask, const FCrowdGateTuning& Tuning,
		FCrowdQueueSpot& OutSpot);

	// The same, giving only how far along the zone its place is (tests)
	bool AskToEnter(FMassEntityHandle Agent, int32 MaxInside, double Now, const FCrowdGateAsk& Ask, const FCrowdGateTuning& Tuning,
		double& OutPlaceAlong);

	// This frame's agents in the zone: those let in that got in and have come out leave, places not taken in time are given
	// back, agents that stopped asking leave the queue, the front of the queue is let in while there's room, and the others'
	// places move up. An agent let in makes room once it's PassDepth (cm) into the zone from the end it went in
	// by (at most half the zone's length; 0: once it's out): the zone's own (FCrowdZoneSettings::PassDepth), e.g. a gantry's
	// paddles
	void Update(TConstArrayView<FCrowdGateOccupant> InsideNow, int32 MaxInside, double PassDepth, double Now, const FCrowdGateTuning& Tuning);

	// The same, the agents' depths in the zone unknown (each takes up room until it's out; tests)
	void Update(TConstArrayView<FMassEntityHandle> InsideNow, int32 MaxInside, double Now, const FCrowdGateTuning& Tuning);

	// Agents taking up room in it or let in (as of the last Update or admission)
	int32 GetLoad() const { return Load; }

	// Whether it has no room for another agent now
	bool IsFull(int32 MaxInside) const { return MaxInside > 0 && Load >= MaxInside; }

	// Whether Agent was let in and hasn't been through yet
	bool IsAdmitted(FMassEntityHandle Agent) const override { return Admitted.Contains(Agent); }

	// How long (s) an agent with Ahead others before it in the queue waits to be let in: the turns before it, each taking
	// the time it measured between letting queued agents in (FCrowdGateTuning::ServiceSmoothing), or Fallback (s; the
	// asker's own walk through the zone) before it has measured any
	double EstimateWait(int32 Ahead, int32 MaxInside, double Fallback) const;

	// Agent no longer goes in (its route changed, or its walk ended): out of the queue, and a place it was given is free
	void Leave(FMassEntityHandle Agent);

	// Forgets everyone (its Max inside was turned off)
	void Reset();

protected:
	bool CanAdmit(const FCrowdQueueAsk& AskedAs, const FCrowdGateTuning& Tuning) const override;
	void Admit(FMassEntityHandle Agent, const FCrowdQueueAsk& AskedAs, double Joined, double Now, const FCrowdGateTuning& Tuning) override;

private:
	struct FAdmission {
		// Not in by then: its place is given back
		double Until{};
		bool bGotIn{ false };
		// When it joined the queue, and the end it goes in by
		double FirstAsked{};
		int32 Direction{ 1 };
	};

	TMap<FMassEntityHandle, FAdmission> Admitted;
	// The agents in it at the last Update
	TSet<FMassEntityHandle> Inside;
	int32 Load{};
	// The zone's Max inside as of the last AskToEnter or Update (what CanAdmit judges by)
	int32 MaxInsideNow{};
	// How deep (cm, from the end each went in by) the agent let in that's least far in is, per way in (WayIndex), as of the
	// last Update; none: no agent let in is in it
	TOptional<double> NearestInside[2];
	static int32 WayIndex(int32 Direction) { return Direction >= 0 ? 0 : 1; }
};
