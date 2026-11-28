#include "CrowdZoneGate.h"
#include "CrowdLaneTuning.h"

bool FCrowdZoneGate::AskToEnter(FMassEntityHandle Agent, int32 MaxInside, double Now, const FCrowdGateAsk& Ask, const FCrowdGateTuning& Tuning,
	FCrowdQueueSpot& OutSpot) {
	// In it without being let in (pushed in across the mouth): not "in already", or the crowd would push agent after agent
	// through. It queues like the others
	if (MaxInside <= 0 || Admitted.Contains(Agent)) return true;
	MaxInsideNow = MaxInside;
	return FCrowdQueue::Ask(Agent, Now, Ask, Tuning, OutSpot);
}

bool FCrowdZoneGate::AskToEnter(FMassEntityHandle Agent, int32 MaxInside, double Now, const FCrowdGateAsk& Ask, const FCrowdGateTuning& Tuning,
	double& OutPlaceAlong) {
	FCrowdQueueSpot Spot;
	const bool bIn{ AskToEnter(Agent, MaxInside, Now, Ask, Tuning, Spot) };
	OutPlaceAlong = Spot.Along;
	return bIn;
}

void FCrowdZoneGate::Update(TConstArrayView<FMassEntityHandle> InsideNow, int32 MaxInside, double Now, const FCrowdGateTuning& Tuning) {
	TArray<FCrowdGateOccupant, TInlineAllocator<8>> Occupants;
	for (const FMassEntityHandle Agent : InsideNow) Occupants.Add({ Agent, 0., 0. });
	Update(Occupants, MaxInside, 0., Now, Tuning);
}

void FCrowdZoneGate::Update(TConstArrayView<FCrowdGateOccupant> InsideNow, int32 MaxInside, double PassDepth, double Now, const FCrowdGateTuning& Tuning) {
	TSet<FMassEntityHandle> NowInside;
	NowInside.Reserve(InsideNow.Num());
	for (const FCrowdGateOccupant& Occupant : InsideNow) NowInside.Add(Occupant.Agent);
	if (MaxInside <= 0) {
		Reset();
		Inside = MoveTemp(NowInside);
		Load = Inside.Num();
		return;
	}
	// Someone came out: the queue moves
	for (const FMassEntityHandle Agent : Inside) {
		if (!NowInside.Contains(Agent)) {
			NoteMoved(Now);
			break;
		}
	}
	Inside = MoveTemp(NowInside);
	// Let in: got in, then through (gone from it), or never got in in time
	for (auto It{ Admitted.CreateIterator() }; It; ++It) {
		if (Inside.Contains(It.Key())) It.Value().bGotIn = true;
		else if (It.Value().bGotIn) It.RemoveCurrent();
		else if (Now > It.Value().Until) {
			// Its turn is kept for a moment, should it ask again (still at the mouth)
			LapseTurn(It.Key(), It.Value().FirstAsked, Now);
			It.RemoveCurrent();
		}
	}
	ExpireWaiting(Now, Tuning);
	// Who takes up room: those in it, except queued ones (pushed in: they walk back out to their place, and counted, one
	// alone at the mouth of an empty gantry would keep itself from being let in) and those let in that are PassDepth in
	// (the next one follows them); and those let in that haven't got in yet
	Load = 0;
	for (const FCrowdGateOccupant& Occupant : InsideNow) {
		if (IsQueued(Occupant.Agent)) continue;
		const FAdmission* Admission{ Admitted.Find(Occupant.Agent) };
		if (Admission && PassDepth > 0.) {
			const double Depth{ Admission->Direction >= 0 ? Occupant.DepthForward : Occupant.DepthBackward };
			// No deeper than half its length, so a short zone still makes room before its far end
			const double Pass{ FMath::Min(PassDepth, 0.5 * (Occupant.DepthForward + Occupant.DepthBackward)) };
			if (Depth >= Pass) continue;
		}
		++Load;
	}
	for (const TPair<FMassEntityHandle, FAdmission>& Admission : Admitted) {
		if (!Inside.Contains(Admission.Key)) ++Load;
	}
	// The one let in least far in, per way in: the next one keeps its distance behind it
	NearestInside[0].Reset();
	NearestInside[1].Reset();
	for (const FCrowdGateOccupant& Occupant : InsideNow) {
		const FAdmission* Admission{ Admitted.Find(Occupant.Agent) };
		if (!Admission) continue;
		TOptional<double>& Nearest{ NearestInside[WayIndex(Admission->Direction)] };
		const double Depth{ Admission->Direction >= 0 ? Occupant.DepthForward : Occupant.DepthBackward };
		Nearest = Nearest ? FMath::Min(*Nearest, Depth) : Depth;
	}
	MaxInsideNow = MaxInside;
	AdmitFront(Now, Tuning);
}

double FCrowdZoneGate::EstimateWait(int32 Ahead, int32 MaxInside, double Fallback) const {
	if (MaxInside <= 0) return 0.;
	// Its turn comes once the agents in it and those ahead have made room for it
	const int32 Turns{ FMath::Max(0, Load + Ahead + 1 - MaxInside) };
	return double(Turns) * (GetServiceSeconds() > 0. ? GetServiceSeconds() : Fallback) / double(MaxInside);
}

void FCrowdZoneGate::Admit(FMassEntityHandle Agent, const FCrowdQueueAsk& Ask, double Joined, double Now, const FCrowdGateTuning& Tuning) {
	Admitted.Add(Agent, { AdmissionDeadline(Ask, Now, Tuning), false, Joined, Ask.Direction });
	++Load;
}

void FCrowdZoneGate::Leave(FMassEntityHandle Agent) {
	LeaveQueue(Agent);
	if (Admitted.Remove(Agent) > 0 && !Inside.Contains(Agent)) Load = FMath::Max(0, Load - 1);
}

bool FCrowdZoneGate::CanAdmit(const FCrowdQueueAsk& AskedAs, const FCrowdGateTuning& Tuning) const {
	if (Load >= MaxInsideNow) return false;
	// Along is negative before the mouth: the one ahead's depth plus how far before the mouth this one stands
	const TOptional<double>& Ahead{ NearestInside[WayIndex(AskedAs.Direction)] };
	return !Ahead || *Ahead - AskedAs.Along >= double(Tuning.EntrySpacing);
}

void FCrowdZoneGate::Reset() {
	ResetQueue();
	Admitted.Reset();
	Inside.Reset();
	Load = 0;
	NearestInside[0].Reset();
	NearestInside[1].Reset();
}
