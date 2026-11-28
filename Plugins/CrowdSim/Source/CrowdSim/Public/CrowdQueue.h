#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "Math/RandomStream.h"

struct FCrowdGateTuning;

// An agent's own random numbers (Seed: its entity's hash), one stream per Salt (what they're for, e.g. a queue it joined, its
// n-th step up): the same agent draws the same numbers for the same thing each time
inline FRandomStream CrowdRandom(uint32 Seed, uint32 Salt) {
	return FRandomStream(int32(HashCombine(Seed, Salt)));
}

// An agent asking to be let in by something that has a queue (a gantry, a lift): where it is and who it is
struct FCrowdQueueAsk {
	// How far in from the mouth it goes in by (cm, negative before it): the mouth is where the thing lets agents in (a gantry's end, a
	// lift's door)
	double Along{};
	// The end it goes in by: +1 along the zone's line, -1 against (a gantry's; 1 for anything with one way in)
	int32 Direction{ 1 };
	// Its personal space (body radius kept clear, cm) and walking speed (cm/s), from its personality
	float PersonalSpace{};
	float Speed{};
	// Its personality's Patience and Pace (0..1): its gap in the queue, and whether it cuts in
	float Patience{ 0.5f };
	float Pace{ 0.5f };
	// Its own random numbers (the same agent queues the same way each time it asks): its entity's hash
	uint32 Seed{};
	// Who is let in first: a higher priority goes ahead of every lower one however late it came (a disabled agent at a lift). Within one
	// priority, in turn
	int32 Priority{ 0 };
};

// The gantry's queue's name for it (a gantry's ask is the same as any other's)
using FCrowdGateAsk = FCrowdQueueAsk;

// A queued agent's place (FCrowdQueue::Ask, GetPlace): cm along from the mouth it goes in by (negative: before it) and to the left of
// its way in
struct FCrowdQueueSpot {
	double Along{};
	double Beside{};
};

/**
 * The queue in front of anything that lets agents in one at a time or a few at a time: a gantry, a lift, and whatever comes next. One queueing
 * behaviour for all of them; what differs is who may go in now, which a subclass says (CanAdmit, Admit), and the geometry its owner gives the
 * places (a place is cm along from the mouth, negative before it, and cm beside the line).
 *
 * The discipline, as people queue: the front one waits FCrowdGateTuning::HoldDistance before the mouth, each other one behind the one ahead by
 * their two personal spaces and a gap of its own (impatient agents tailgate), and to one side of the line by a sway of its own, more the further
 * back it stands (a queue isn't a straight line). Its turn is when it joined; an impatient, brisk agent may cut in ahead of some who joined
 * shortly before it (never ahead of the front one), and one with a higher priority goes ahead of every lower one. One let in that didn't take the
 * place in time, asking again, keeps its turn; one that stops asking leaves after AskLapseSeconds. How each agent queues (walking to its place,
 * when and how it steps up as its place moves on) is its own behaviour, in its StateTree (FQueueAtGateTask); agents whose place moved, that
 * joined or were let in are woken for it (TakeAgentsToWake). A queue that hasn't moved since agents started waiting is jammed for an agent after
 * its own patience (IsJammed).
 *
 * Needs no world: the time is passed in. Not thread-safe: its owner calls it under its own lock (the gantries' under the zone subsystem's FlowLock;
 * the lifts' are used from the game thread only). The tuning is FCrowdGateTuning (Crowd Lanes -> Gates), shared by every queue.
 *
 * A subclass's per-frame update does, in this order: retire or lapse what it let in (LapseTurn), ExpireWaiting, work out what it has room for,
 * AdmitFront.
 */
class CROWDSIM_API FCrowdQueue {
public:
	virtual ~FCrowdQueue() = default;

	// Whether Agent is waiting to be let in
	bool IsQueued(FMassEntityHandle Agent) const { return Queue.Contains(Agent); }

	// The way a queued agent goes in (as it last asked); unset if it isn't queued
	TOptional<int32> GetQueuedDirection(FMassEntityHandle Agent) const;

	// A queued agent's place; false if it isn't queued
	bool GetPlace(FMassEntityHandle Agent, FCrowdQueueSpot& OutPlace) const;

	// The agents to wake (their StateTrees) since the last call, added to Out: joined, place moved, let in
	void TakeAgentsToWake(TArray<FMassEntityHandle>& Out);

	// How far before the mouth the back of the queue reaches (cm; 0 with nobody queued)
	double GetQueueDepth() const { return QueueDepth; }

	// Whether Agent was let in and has not been through yet
	virtual bool IsAdmitted(FMassEntityHandle Agent) const = 0;

	// How many are queued, and how many of them have at least this priority
	int32 NumQueued() const { return Queue.Num(); }
	int32 CountQueuedWithPriority(int32 MinPriority) const;

	// How many queued agents are ahead of Agent (all of them if it isn't queued)
	int32 CountAhead(FMassEntityHandle Agent) const;

	// How long (s) a turn takes: the time measured between letting queued agents in (FCrowdGateTuning::ServiceSmoothing), 0 before it has measured any
	double GetServiceSeconds() const { return ServiceSeconds; }

	// Whether its queue hasn't moved for GiveUpSeconds (an agent's patience, FCrowdGateTuning::GiveUpAfter)
	bool IsJammed(double Now, double GiveUpSeconds) const { return Now - LastMoved > GiveUpSeconds; }

protected:
	// Agent wants in at Now: true if it may go in (let in already, or the thing has room and nobody is queued). False: it is in the queue until it is
	// let in or stops asking, and OutSpot is its place in it. Protected: each kind of queue has its own entry point, which sets up what its rule needs
	bool Ask(FMassEntityHandle Agent, double Now, const FCrowdQueueAsk& AskedAs, const FCrowdGateTuning& Tuning, FCrowdQueueSpot& OutSpot);

	// What the thing in front of the queue says. Whether the front agent, asking as AskedAs, may be let in now (room, and whatever spacing it keeps)
	virtual bool CanAdmit(const FCrowdQueueAsk& AskedAs, const FCrowdGateTuning& Tuning) const = 0;
	// Agent (in the queue since Joined) is let in at Now: the thing takes note (room used up, a deadline to take its place: AdmissionDeadline). The
	// queue notes that it moved
	virtual void Admit(FMassEntityHandle Agent, const FCrowdQueueAsk& AskedAs, double Joined, double Now, const FCrowdGateTuning& Tuning) = 0;

	// Whether an agent that stops asking leaves the queue after AskLapseSeconds. A gantry's agents ask all the time while they walk up to it, so a quiet
	// one went another way; an agent that queues somewhere else (a lift's: it waits at its place, asks once) is taken out by its owner when it gives up
	virtual bool LapsesWhenQuiet() const { return true; }

	// When an agent let in at Now, asking as AskedAs, must have taken its place by: the time to walk to the mouth at its speed plus AdmitSeconds
	static double AdmissionDeadline(const FCrowdQueueAsk& AskedAs, double Now, const FCrowdGateTuning& Tuning);

	// An agent let in that didn't take its place in time (FirstAsked: when it joined): it keeps its turn for a moment, should it ask again
	void LapseTurn(FMassEntityHandle Agent, double FirstAsked, double Now) { Lapsed.Add(Agent, { FirstAsked, Now }); }

	// Steps of a frame's update, for the subclass to call in its own order around its own bookkeeping: turns not taken up again soon and agents that
	// stopped asking are dropped; then the front of the queue is let in while CanAdmit says yes and the others' places move up
	void ExpireWaiting(double Now, const FCrowdGateTuning& Tuning);
	void AdmitFront(double Now, const FCrowdGateTuning& Tuning);

	// Someone came out of the thing: the queue has moved (jams are measured from the last move)
	void NoteMoved(double Now) { LastMoved = Now; }

	// Agent no longer goes in: out of the queue (the others move up at the next update)
	void LeaveQueue(FMassEntityHandle Agent);
	// Forgets everyone queued
	void ResetQueue();

private:
	struct FLapsedTurn {
		// When it joined the queue, and when its place lapsed
		double FirstAsked{};
		double Since{};
	};
	TMap<FMassEntityHandle, FLapsedTurn> Lapsed;
	// When the queue last moved: someone let in or come out, or the first agent started waiting
	double LastMoved{};

	struct FWaiting {
		double FirstAsked{};
		double LastAsked{};
		// Its turn: when it joined, earlier if it cut in; joined together (a spawner's batch), the one nearer the mouth then
		// first (its Along when it joined: a live one would swap them as they jostle)
		double Turn{};
		double JoinedAlong{};
		// As it last asked
		FCrowdQueueAsk Asked;
		// Its place in the queue (cm along from the mouth, and to the left of the way in; PlaceQueue)
		double PlaceAlong{};
		double PlaceBeside{};
		// Its own sideways lean (-1..1), and its gap's own share of the gap its personality keeps (FCrowdGateTuning::GapByPatience)
		double Sway{};
		double GapShare{ 1. };
	};

	TMap<FMassEntityHandle, FWaiting> Queue;
	double QueueDepth{};
	// The time between letting queued agents in, smoothed (0: not measured yet)
	double ServiceSeconds{};
	// When a queued agent was last let in with others still waiting: the start of the next turn measured. 0 whenever the queue empties (let in,
	// left, gave up), so idle time is never measured as a turn
	double LastAdmittedWithQueue{};
	// Agents to wake since TakeAgentsToWake (joined, place moved, let in)
	TArray<FMassEntityHandle> ToWake;

	// A new agent in the queue at Now (joined at FirstAsked: earlier if it had a turn that lapsed): its turn (cutting in,
	// FCrowdGateTuning::CutChance, unless it's taking up a lapsed turn), its sway and gap
	FWaiting Join(double FirstAsked, double Now, bool bLapsedTurn, const FCrowdQueueAsk& AskedAs, const FCrowdGateTuning& Tuning) const;

	// Whether A is ahead of B in the queue: a higher priority, else its turn is earlier; the same (a spawner's batch), nearer the mouth when they joined
	static bool IsAhead(const FWaiting& A, const FWaiting& B);

	// Gives every queued agent its place, in turn: along (each behind the one ahead by both their personal spaces and its gap) and to the side (its
	// sway, leaning towards the one ahead's, more the further back). Agents whose place moved are woken
	void PlaceQueue(const FCrowdGateTuning& Tuning);
};
