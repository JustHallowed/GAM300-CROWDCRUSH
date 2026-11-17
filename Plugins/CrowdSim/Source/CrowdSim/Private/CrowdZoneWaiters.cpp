#include "CrowdZoneWaiters.h"

void FCrowdZoneWaiters::Wait(FMassEntityHandle Agent, int32 ZoneId, int32 Direction, double Until) {
	if (!Agent.IsValid() || ZoneId == INDEX_NONE) return;
	Waiters.Add(Agent, { ZoneId, Direction, Until });
}

TArray<TPair<FMassEntityHandle, FCrowdZoneWaiters::FWaiter>> FCrowdZoneWaiters::Current(double Now) {
	TArray<TPair<FMassEntityHandle, FWaiter>> Still;
	for (auto It{ Waiters.CreateIterator() }; It; ++It) {
		if (It.Value().Until <= Now) It.RemoveCurrent();
		else Still.Emplace(It.Key(), It.Value());
	}
	return Still;
}

TArray<FMassEntityHandle> FCrowdZoneWaiters::TakeZone(int32 ZoneId) {
	TArray<FMassEntityHandle> Taken;
	for (auto It{ Waiters.CreateIterator() }; It; ++It) {
		if (It.Value().ZoneId != ZoneId) continue;
		Taken.Add(It.Key());
		It.RemoveCurrent();
	}
	return Taken;
}
