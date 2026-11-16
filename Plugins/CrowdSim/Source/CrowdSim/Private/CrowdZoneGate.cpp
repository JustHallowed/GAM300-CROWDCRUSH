#include "CrowdZoneGate.h"
#include "CrowdLaneTuning.h"

bool FCrowdZoneGate::AskToEnter(FMassEntityHandle Agent, int32 MaxInside, double Now, const FCrowdGateAsk& Ask, const FCrowdGateTuning& Tuning,
	double& OutPlaceAlong) {
	// In it without being let in (pushed in across the mouth): not "in already", or the crowd would push agent after agent
	// through. It queues like the others
	if (MaxInside <= 0 || Admitted.Contains(Agent)) return true;
	// Room, and nobody waiting: in at once (no frame's wait). Otherwise it queues and Update lets it in in turn
	if (Load < MaxInside && Queue.IsEmpty()) {
		Admit(Agent, Ask, Now, Now, Tuning);
		return true;
	}
	// The first to wait starts the clock a jam is measured by
	if (Queue.IsEmpty()) LastMoved = Now;
	FWaiting* Waiting{ Queue.Find(Agent) };
	if (!Waiting) {
		// At the back of the queue; one let in that didn't get in in time (someone in the way) keeps its turn
		FLapsedTurn Turn{ Now, Now };
		Lapsed.RemoveAndCopyValue(Agent, Turn);
		Queue.Add(Agent, { Turn.FirstAsked, Now, Ask, 0. });
		PlaceQueue(Tuning);
		Waiting = Queue.Find(Agent);
	}
	Waiting->LastAsked = Now;
	Waiting->Ask = Ask;
	OutPlaceAlong = Waiting->PlaceAlong;
	return false;
}

void FCrowdZoneGate::Update(TConstArrayView<FMassEntityHandle> InsideNow, int32 MaxInside, double Now, const FCrowdGateTuning& Tuning) {
	if (MaxInside <= 0) {
		Reset();
		Inside = TSet<FMassEntityHandle>(InsideNow);
		Load = Inside.Num();
		return;
	}
	TSet<FMassEntityHandle> NowInside(InsideNow);
	// Someone came out: the queue moves
	for (const FMassEntityHandle Agent : Inside) {
		if (!NowInside.Contains(Agent)) {
			LastMoved = Now;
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
			Lapsed.Add(It.Key(), { It.Value().FirstAsked, Now });
			It.RemoveCurrent();
		}
	}
	// Turns not taken up again soon (it went elsewhere): gone
	for (auto It{ Lapsed.CreateIterator() }; It; ++It) {
		if (Now - It.Value().Since > Tuning.AskLapseSeconds) It.RemoveCurrent();
	}
	// Stopped asking: gave up, or went another way
	for (auto It{ Queue.CreateIterator() }; It; ++It) {
		if (Now - It.Value().LastAsked > Tuning.AskLapseSeconds) It.RemoveCurrent();
	}
	if (Queue.IsEmpty()) LastAdmittedWithQueue = 0.;
	// Queued agents in it (pushed in) don't count: they walk back out to their place, and counted, one alone at the mouth of
	// an empty gantry would keep itself from being let in
	Load = 0;
	for (const FMassEntityHandle Agent : Inside) {
		if (!Queue.Contains(Agent)) ++Load;
	}
	for (const TPair<FMassEntityHandle, FAdmission>& Admission : Admitted) {
		if (!Inside.Contains(Admission.Key)) ++Load;
	}
	// The front of the queue (the first to join) while there's room
	while (Load < MaxInside && !Queue.IsEmpty()) {
		const FWaiting* Front{};
		FMassEntityHandle First;
		for (const TPair<FMassEntityHandle, FWaiting>& Waiting : Queue) {
			if (!Front || IsAhead(Waiting.Value, *Front)) {
				Front = &Waiting.Value;
				First = Waiting.Key;
			}
		}
		const FCrowdGateAsk Ask{ Front->Ask };
		const double Joined{ Front->FirstAsked };
		Queue.Remove(First);
		Admit(First, Ask, Joined, Now, Tuning);
		// How long a turn takes, measured only between agents let in from a queue that never emptied (not the idle time)
		if (LastAdmittedWithQueue > 0.) {
			const double Turn{ Now - LastAdmittedWithQueue };
			ServiceSeconds = ServiceSeconds > 0. ? FMath::Lerp(ServiceSeconds, Turn, double(Tuning.ServiceSmoothing)) : Turn;
		}
		LastAdmittedWithQueue = Queue.IsEmpty() ? 0. : Now;
	}
	PlaceQueue(Tuning);
}

int32 FCrowdZoneGate::CountAhead(FMassEntityHandle Agent) const {
	const FWaiting* Mine{ Queue.Find(Agent) };
	if (!Mine) return Queue.Num();
	int32 Ahead{};
	for (const TPair<FMassEntityHandle, FWaiting>& Waiting : Queue) {
		if (Waiting.Key != Agent && IsAhead(Waiting.Value, *Mine)) ++Ahead;
	}
	return Ahead;
}

double FCrowdZoneGate::EstimateWait(int32 Ahead, int32 MaxInside, double Fallback) const {
	if (MaxInside <= 0) return 0.;
	// Its turn comes once the agents in it and those ahead have made room for it
	const int32 Turns{ FMath::Max(0, Load + Ahead + 1 - MaxInside) };
	return double(Turns) * (ServiceSeconds > 0. ? ServiceSeconds : Fallback) / double(MaxInside);
}

TOptional<int32> FCrowdZoneGate::GetQueuedDirection(FMassEntityHandle Agent) const {
	const FWaiting* Waiting{ Queue.Find(Agent) };
	return Waiting ? TOptional<int32>(Waiting->Ask.Direction) : TOptional<int32>();
}

void FCrowdZoneGate::Admit(FMassEntityHandle Agent, const FCrowdGateAsk& Ask, double Joined, double Now, const FCrowdGateTuning& Tuning) {
	const double WalkThere{ FMath::Max(0., -Ask.Along) / FMath::Max(double(Ask.Speed), 1.) };
	Admitted.Add(Agent, { Now + WalkThere + Tuning.AdmitSeconds, false, Joined });
	++Load;
	LastMoved = Now;
}

void FCrowdZoneGate::PlaceQueue(const FCrowdGateTuning& Tuning) {
	TArray<FWaiting*, TInlineAllocator<16>> InOrder;
	for (TPair<FMassEntityHandle, FWaiting>& Waiting : Queue) InOrder.Add(&Waiting.Value);
	InOrder.StableSort([](const FWaiting& A, const FWaiting& B) { return IsAhead(A, B); });
	// The front one HoldDistance before the mouth, each other one behind the one ahead by both their personal spaces
	double Place{ -double(Tuning.HoldDistance) };
	const FWaiting* Ahead{};
	for (FWaiting* Waiting : InOrder) {
		if (Ahead) Place -= double(Ahead->Ask.PersonalSpace) + double(Waiting->Ask.PersonalSpace);
		Waiting->PlaceAlong = Place;
		Ahead = Waiting;
	}
	QueueDepth = Ahead ? -Place + double(Ahead->Ask.PersonalSpace) : 0.;
}

void FCrowdZoneGate::Leave(FMassEntityHandle Agent) {
	// The others move up at the next Update
	Queue.Remove(Agent);
	Lapsed.Remove(Agent);
	if (Queue.IsEmpty()) LastAdmittedWithQueue = 0.;
	if (Admitted.Remove(Agent) > 0 && !Inside.Contains(Agent)) Load = FMath::Max(0, Load - 1);
}

bool FCrowdZoneGate::IsAhead(const FWaiting& A, const FWaiting& B) {
	return A.FirstAsked < B.FirstAsked || (A.FirstAsked == B.FirstAsked && A.Ask.Along > B.Ask.Along);
}

void FCrowdZoneGate::Reset() {
	Admitted.Reset();
	Queue.Reset();
	Lapsed.Reset();
	ServiceSeconds = LastAdmittedWithQueue = 0.;
	Inside.Reset();
	Load = 0;
	QueueDepth = 0.;
	LastMoved = 0.;
}
