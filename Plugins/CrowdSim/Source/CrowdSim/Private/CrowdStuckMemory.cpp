#include "CrowdStuckMemory.h"

void FCrowdStuckMemory::Remember(FMassEntityHandle Agent, TArray<int32> Zones, TArray<FCrowdLaneKey> Lanes, double Now, double Until) {
	if (!Agent.IsValid() || Zones.IsEmpty()) return;
	// Those that have ended go whenever one is added (agents get stuck now and then: the map stays small)
	for (auto It{ Entries.CreateIterator() }; It; ++It) {
		if (It.Value().Until <= Now) It.RemoveCurrent();
	}
	Entries.Add(Agent, { MoveTemp(Zones), MoveTemp(Lanes), Until });
}

void FCrowdStuckMemory::Avoid(FMassEntityHandle Agent, TConstArrayView<int32> Zones, double Now, double Until) {
	if (!Agent.IsValid() || Zones.IsEmpty()) return;
	FEntry* Entry{ Entries.Find(Agent) };
	if (!Entry || Entry->Until <= Now) {
		Remember(Agent, TArray<int32>(Zones), {}, Now, Until);
		return;
	}
	for (const int32 Zone : Zones) Entry->Zones.AddUnique(Zone);
	Entry->Until = FMath::Max(Entry->Until, Until);
}

const FCrowdStuckMemory::FEntry* FCrowdStuckMemory::Find(FMassEntityHandle Agent, double Now) const {
	const FEntry* Entry{ Agent.IsValid() ? Entries.Find(Agent) : nullptr };
	return Entry && Entry->Until > Now ? Entry : nullptr;
}

void FCrowdStuckMemory::DropZone(int32 ZoneId, bool bRemoved) {
	for (auto It{ Entries.CreateIterator() }; It; ++It) {
		It.Value().Lanes.RemoveAllSwap([ZoneId](const FCrowdLaneKey& Lane) { return Lane.ZoneId == ZoneId; });
		if (bRemoved) It.Value().Zones.Remove(ZoneId);
		if (It.Value().Zones.IsEmpty()) It.RemoveCurrent();
	}
}
