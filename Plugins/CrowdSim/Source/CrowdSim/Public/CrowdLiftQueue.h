#pragma once

#include "CoreMinimal.h"
#include "CrowdQueue.h"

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

	// Agent got aboard, or no longer wants the lift: out of the queue, and a room it was let in for is free
	void Leave(FMassEntityHandle Agent);

	// Whether somebody let in is still coming aboard (the doors stay open for them)
	bool HasBoarding() const { return !Admitted.IsEmpty(); }

	bool IsAdmitted(FMassEntityHandle Agent) const override { return Admitted.Contains(Agent); }

	// How many let in haven't got aboard yet
	int32 NumBoarding() const { return Admitted.Num(); }

	// Forgets everyone (the lift's stops changed)
	void Reset();

protected:
	bool CanAdmit(const FCrowdQueueAsk&, const FCrowdGateTuning&) const override { return Room > 0; }
	void Admit(FMassEntityHandle Agent, const FCrowdQueueAsk& AskedAs, double Joined, double Now, const FCrowdGateTuning& Tuning) override;

private:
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
};
