#pragma once

#include "CoreMinimal.h"
#include "CrowdQueue.h"

struct FCrowdLiftTuning;

/**
 * The queue at one stop of a lift: FCrowdQueue (the one queueing behaviour the gantries use) with this thing's rule for who may go in. The
 * lift lets agents in while its doors are open at this stop and the cabin has room left (what UCrowdLiftSubsystem tells it each frame, Update);
 * each one let in has AdmitSeconds, plus the time to walk to the door, to get aboard, and the doors are held open while any is still coming
 * (HasBoarding). A higher FCrowdQueueAsk::Priority (a disabled agent) is let in before any lower one.
 *
 * Nothing else about queueing is here: places, turns, cutting in, giving a place back, jams, are FCrowdQueue's, so a fix there reaches the
 * gantry and the lift alike. The mouth is the lobby point in front of the door: a place is cm along from it (negative: back from it) and cm beside
 * its line.
 *
 * Needs no world: the time is passed in. Not thread-safe: UCrowdLiftSubsystem calls it.
 */
class CROWDSIM_API FCrowdLiftStopQueue : public FCrowdQueue {
public:
	// Agent wants to board at Now: true if it may (let in already, or the doors are open with room and nobody is queued); false: it queues, and
	// OutSpot is its place (FCrowdQueue::Ask)
	using FCrowdQueue::Ask;

	/**
	 * This frame: whether the doors are open at this stop and how many more the cabin takes (counting nobody let in already: they are on their way
	 * in). Agents let in that didn't get aboard in time give their room back; the front of the queue is let in while there is room
	 */
	void Update(bool bDoorsOpenHere, int32 FreeRoom, double Now, const FCrowdGateTuning& Tuning);

	/**
	 * The same, with StillLeaving of those riding to this stop not yet out of the cabin (the cabin holds Capacity): an agent goes in only when
	 * CrowdLift::MayEnterNow says so (its patience and how many are left, against its own roll for this opening of the doors), so the patient mostly
	 * wait for everyone to get out and the others push in the likelier the fewer are left. Rules: the lift tuning
	 */
	void Update(bool bDoorsOpenHere, int32 FreeRoom, int32 StillLeaving, int32 Capacity, double Now, const FCrowdGateTuning& Tuning, const FCrowdLiftTuning& Rules);

	// Agent got aboard, or no longer wants the lift: out of the queue, and a room it was let in for is free
	void Leave(FMassEntityHandle Agent);

	// Whether somebody let in is still coming aboard (the doors stay open for them)
	bool HasBoarding() const { return !Admitted.IsEmpty(); }

	bool IsAdmitted(FMassEntityHandle Agent) const override { return Admitted.Contains(Agent); }

	// How many let in haven't got aboard yet
	int32 NumBoarding() const { return Admitted.Num(); }

	// The cabin is busy (travelling, its doors moving or open): a queue waiting for it is not stuck however long that takes
	void NoteCabinBusy(double Now) { NoteMoved(Now); }

	// Forgets everyone (the lift's stops changed)
	void Reset();

protected:
	// An agent queued for a lift waits at its place and asked once: it leaves when it gives up (its own task cancels its ride), not for being quiet
	bool LapsesWhenQuiet() const override { return false; }
	bool CanAdmit(const FCrowdQueueAsk& AskedAs, const FCrowdGateTuning&) const override;
	void Admit(FMassEntityHandle Agent, const FCrowdQueueAsk& AskedAs, double Joined, double Now, const FCrowdGateTuning& Tuning) override;

private:
	void UpdateQueue(bool bDoorsOpenHere, int32 FreeRoom, double Now, const FCrowdGateTuning& Tuning);

	// Let in and not aboard yet
	struct FAdmission {
		// Not aboard by then: its place is given back
		double Until{};
		// When it joined the queue: the turn it keeps if its place lapses
		double FirstAsked{};
	};
	TMap<FMassEntityHandle, FAdmission> Admitted;
	// How many more may be let in now: the open doors' room less those on their way
	int32 Room{};
	// Those riding to this stop that are not out yet, the cabin's capacity and the rules for going in among them (set by Update; none: nobody is leaving)
	int32 StillLeaving{};
	// How many times the doors have opened here, and whether they were open at the last update: each opening is a new roll for those who wait
	int32 Openings{};
	bool bWasOpen{ false };
	int32 CabinCapacity{ 1 };
	const FCrowdLiftTuning* Rules{ nullptr };
};
