#include "CrowdLiftQueue.h"
#include "CrowdLaneTuning.h"

void FCrowdLiftStopQueue::Update(bool bDoorsOpenHere, int32 FreeRoom, double Now, const FCrowdGateTuning& Tuning) {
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
}
