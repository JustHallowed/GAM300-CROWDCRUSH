#include "CrowdLaneClaims.h"
#include "Algo/Count.h"
#include "Misc/ScopeRWLock.h"

void FCrowdLaneClaims::RemoveAgent(TArray<FHolder>& Holders, FMassEntityHandle Agent) {
	Holders.RemoveAllSwap([Agent](const FHolder& Holder) { return Holder.Agent == Agent; });
}

void FCrowdLaneClaims::Claim(FMassEntityHandle Agent, TConstArrayView<FCrowdLaneClaim> Claims, double Now) {
	FRWScopeLock Write(Lock, SLT_Write);
	// Its earlier claims go (as Release, under the same lock)
	TArray<FCrowdLaneKey> Earlier;
	if (Agent.IsValid() && ByAgent.RemoveAndCopyValue(Agent, Earlier)) {
		for (const FCrowdLaneKey& Lane : Earlier) {
			if (TArray<FHolder>* Holders{ ByLane.Find(Lane) }) RemoveAgent(*Holders, Agent);
		}
	}
	for (const FCrowdLaneClaim& Claim : Claims) {
		TArray<FHolder>& Holders{ ByLane.FindOrAdd(Claim.Lane) };
		// Ended ones go whenever a lane is claimed, so its list stays as long as its traffic
		Holders.RemoveAllSwap([Now](const FHolder& Holder) { return Holder.Ends <= Now; });
		Holders.Add({ Agent, Claim.Ends });
		if (Agent.IsValid()) ByAgent.FindOrAdd(Agent).AddUnique(Claim.Lane);
	}
}

void FCrowdLaneClaims::Release(FMassEntityHandle Agent) {
	if (!Agent.IsValid()) return;
	FRWScopeLock Write(Lock, SLT_Write);
	TArray<FCrowdLaneKey> Lanes;
	if (!ByAgent.RemoveAndCopyValue(Agent, Lanes)) return;
	for (const FCrowdLaneKey& Lane : Lanes) {
		if (TArray<FHolder>* Holders{ ByLane.Find(Lane) }) RemoveAgent(*Holders, Agent);
	}
}

int32 FCrowdLaneClaims::Load(const FCrowdLaneKey& Lane, double Now, FMassEntityHandle Except) const {
	FRWScopeLock Read(Lock, SLT_ReadOnly);
	const TArray<FHolder>* Holders{ ByLane.Find(Lane) };
	if (!Holders) return 0;
	return Algo::CountIf(*Holders, [Now, Except](const FHolder& Holder) { return Holder.Ends > Now && !(Except.IsValid() && Holder.Agent == Except); });
}

int32 FCrowdLaneClaims::ZoneLoad(int32 ZoneId, double Now, FMassEntityHandle Except) const {
	FRWScopeLock Read(Lock, SLT_ReadOnly);
	int32 Load{};
	for (const TPair<FCrowdLaneKey, TArray<FHolder>>& Lane : ByLane) {
		if (Lane.Key.ZoneId != ZoneId) continue;
		Load += Algo::CountIf(Lane.Value, [Now, Except](const FHolder& Holder) { return Holder.Ends > Now && !(Except.IsValid() && Holder.Agent == Except); });
	}
	return Load;
}

bool FCrowdLaneClaims::IsInZone(FMassEntityHandle Agent, int32 ZoneId, double Now) const {
	if (!Agent.IsValid()) return false;
	FRWScopeLock Read(Lock, SLT_ReadOnly);
	const TArray<FCrowdLaneKey>* Lanes{ ByAgent.Find(Agent) };
	if (!Lanes) return false;
	for (const FCrowdLaneKey& Lane : *Lanes) {
		if (Lane.ZoneId != ZoneId) continue;
		const TArray<FHolder>* Holders{ ByLane.Find(Lane) };
		if (Holders && Holders->ContainsByPredicate([Agent, Now](const FHolder& Holder) { return Holder.Agent == Agent && Holder.Ends > Now; })) return true;
	}
	return false;
}

void FCrowdLaneClaims::ReleaseZone(FMassEntityHandle Agent, int32 ZoneId) {
	if (!Agent.IsValid()) return;
	FRWScopeLock Write(Lock, SLT_Write);
	TArray<FCrowdLaneKey>* Lanes{ ByAgent.Find(Agent) };
	if (!Lanes) return;
	for (const FCrowdLaneKey& Lane : *Lanes) {
		if (Lane.ZoneId != ZoneId) continue;
		if (TArray<FHolder>* Holders{ ByLane.Find(Lane) }) RemoveAgent(*Holders, Agent);
	}
	Lanes->RemoveAllSwap([ZoneId](const FCrowdLaneKey& Lane) { return Lane.ZoneId == ZoneId; });
	if (Lanes->IsEmpty()) ByAgent.Remove(Agent);
}

TArray<FCrowdLaneKey> FCrowdLaneClaims::LanesOf(FMassEntityHandle Agent) const {
	FRWScopeLock Read(Lock, SLT_ReadOnly);
	const TArray<FCrowdLaneKey>* Lanes{ ByAgent.Find(Agent) };
	return Lanes ? *Lanes : TArray<FCrowdLaneKey>();
}

bool FCrowdLaneClaims::HasClaims(FMassEntityHandle Agent) const {
	FRWScopeLock Read(Lock, SLT_ReadOnly);
	const TArray<FCrowdLaneKey>* Lanes{ ByAgent.Find(Agent) };
	return Lanes && !Lanes->IsEmpty();
}

TArray<FMassEntityHandle> FCrowdLaneClaims::AgentsRoutedThrough(int32 ZoneId) const {
	FRWScopeLock Read(Lock, SLT_ReadOnly);
	TArray<FMassEntityHandle> Agents;
	for (const TPair<FMassEntityHandle, TArray<FCrowdLaneKey>>& Agent : ByAgent) {
		if (Agent.Value.ContainsByPredicate([ZoneId](const FCrowdLaneKey& Lane) { return Lane.ZoneId == ZoneId; })) Agents.Add(Agent.Key);
	}
	return Agents;
}

void FCrowdLaneClaims::DropZone(int32 ZoneId) {
	FRWScopeLock Write(Lock, SLT_Write);
	for (auto It{ ByLane.CreateIterator() }; It; ++It) {
		if (It.Key().ZoneId == ZoneId) It.RemoveCurrent();
	}
	for (auto It{ ByAgent.CreateIterator() }; It; ++It) {
		It.Value().RemoveAllSwap([ZoneId](const FCrowdLaneKey& Lane) { return Lane.ZoneId == ZoneId; });
		if (It.Value().IsEmpty()) It.RemoveCurrent();
	}
}

void FCrowdLaneClaims::Reset() {
	FRWScopeLock Write(Lock, SLT_Write);
	ByLane.Reset();
	ByAgent.Reset();
}
