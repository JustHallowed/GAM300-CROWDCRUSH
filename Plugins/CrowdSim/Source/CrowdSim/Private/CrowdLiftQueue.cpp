#include "CrowdLiftQueue.h"
#include "CrowdLaneTuning.h"
#include "CrowdLift.h"

void FCrowdLiftStopQueue::Update(bool bDoorsOpenHere, int32 FreeRoom, double Now, const FCrowdGateTuning& Tuning) {
	StillLeaving = 0;
	Rules = nullptr;
	UpdateQueue(bDoorsOpenHere, FreeRoom, Now, Tuning);
}

void FCrowdLiftStopQueue::Update(bool bDoorsOpenHere, int32 FreeRoom, int32 InStillLeaving, int32 Capacity, double Now, const FCrowdGateTuning& Tuning,
	const FCrowdLiftTuning& InRules) {
	StillLeaving = InStillLeaving;
	CabinCapacity = Capacity;
	Rules = &InRules;
	UpdateQueue(bDoorsOpenHere, FreeRoom, Now, Tuning);
}

bool FCrowdLiftStopQueue::CanAdmit(const FCrowdQueueAsk& AskedAs, const FCrowdGateTuning&) const {
	if (Room <= 0) return false;
	if (!Rules || StillLeaving <= 0) return true;
	// The agent's own roll for this opening of the doors: the same each time it is asked, so it goes in once the chance has risen past it
	return CrowdLift::MayEnterNow(AskedAs.Patience, StillLeaving, CabinCapacity, CrowdRandom(AskedAs.Seed, uint32(Openings)).FRand(), *Rules);
}

void FCrowdLiftStopQueue::UpdateQueue(bool bDoorsOpenHere, int32 FreeRoom, double Now, const FCrowdGateTuning& Tuning) {
	// Each opening of the doors is a new one for those queued: they roll afresh whether to push in
	if (bDoorsOpenHere && !bWasOpen) ++Openings;
	bWasOpen = bDoorsOpenHere;
	// Let in that didn't get aboard in time: its room is free again, and it keeps its turn a moment, should it ask again
	for (auto It{ Admitted.CreateIterator() }; It; ++It) {
		if (Now > It.Value().Until) {
			LapseTurn(It.Key(), It.Value().FirstAsked, Now);
			It.RemoveCurrent();
		}
	}
	ExpireWaiting(Now, Tuning);
	Room = bDoorsOpenHere ? FMath::Max(0, FreeRoom - Admitted.Num()) : 0;
	AdmitFront(Now, Tuning);
}

void FCrowdLiftStopQueue::Leave(FMassEntityHandle Agent) {
	LeaveQueue(Agent);
	Admitted.Remove(Agent);
}

void FCrowdLiftStopQueue::Admit(FMassEntityHandle Agent, const FCrowdQueueAsk& AskedAs, double Joined, double Now, const FCrowdGateTuning& Tuning) {
	Admitted.Add(Agent, { AdmissionDeadline(AskedAs, Now, Tuning), Joined });
	--Room;
}

void FCrowdLiftStopQueue::Reset() {
	ResetQueue();
	Admitted.Reset();
	Room = 0;
	Openings = 0;
	bWasOpen = false;
}
