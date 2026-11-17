#include "CrowdZoneGate.h"
#include "CrowdLaneTuning.h"

bool FCrowdZoneGate::AskToEnter(FMassEntityHandle Agent, int32 MaxInside, double Now, const FCrowdGateAsk& Ask, const FCrowdGateTuning& Tuning,
	FCrowdQueueSpot& OutSpot) {
	// In it without being let in (pushed in across the mouth): not "in already", or the crowd would push agent after agent
	// through. It queues like the others
	if (MaxInside <= 0 || Admitted.Contains(Agent)) return true;
	// Room, and nobody waiting: in at once (no frame's wait). Otherwise it queues and Update lets it in in turn
	if (Load < MaxInside && Queue.IsEmpty() && HasSpacing(Ask, Tuning)) {
		Admit(Agent, Ask, Now, Now, Tuning);
		return true;
	}
	// The first to wait starts the clock a jam is measured by
	if (Queue.IsEmpty()) LastMoved = Now;
	FWaiting* Waiting{ Queue.Find(Agent) };
	if (!Waiting) {
		// In turn; one let in that didn't get in in time (someone in the way) keeps its turn
		FLapsedTurn Turn{ Now, Now };
		const bool bLapsedTurn{ Lapsed.RemoveAndCopyValue(Agent, Turn) };
		Queue.Add(Agent, Join(Turn.FirstAsked, Now, bLapsedTurn, Ask, Tuning));
		PlaceQueue(Tuning);
		// Its StateTree takes it to its place (FQueueAtGateTask)
		ToWake.AddUnique(Agent);
		Waiting = Queue.Find(Agent);
	}
	Waiting->LastAsked = Now;
	Waiting->Ask = Ask;
	OutSpot.Along = Waiting->PlaceAlong;
	OutSpot.Beside = Waiting->PlaceBeside;
	return false;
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
	// Who takes up room: those in it, except queued ones (pushed in: they walk back out to their place, and counted, one
	// alone at the mouth of an empty gantry would keep itself from being let in) and those let in that are PassDepth in
	// (the next one follows them); and those let in that haven't got in yet
	Load = 0;
	for (const FCrowdGateOccupant& Occupant : InsideNow) {
		if (Queue.Contains(Occupant.Agent)) continue;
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
	// The front of the queue (its turn first) while there's room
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
		if (!HasSpacing(Ask, Tuning)) break;
		const double Joined{ Front->FirstAsked };
		Queue.Remove(First);
		Admit(First, Ask, Joined, Now, Tuning);
		// Its StateTree walks it in
		ToWake.AddUnique(First);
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

bool FCrowdZoneGate::GetPlace(FMassEntityHandle Agent, FCrowdQueueSpot& OutPlace) const {
	const FWaiting* Waiting{ Queue.Find(Agent) };
	if (!Waiting) return false;
	OutPlace.Along = Waiting->PlaceAlong;
	OutPlace.Beside = Waiting->PlaceBeside;
	return true;
}

void FCrowdZoneGate::TakeAgentsToWake(TArray<FMassEntityHandle>& Out) {
	Out.Append(ToWake);
	ToWake.Reset();
}

void FCrowdZoneGate::Admit(FMassEntityHandle Agent, const FCrowdGateAsk& Ask, double Joined, double Now, const FCrowdGateTuning& Tuning) {
	const double WalkThere{ FMath::Max(0., -Ask.Along) / FMath::Max(double(Ask.Speed), 1.) };
	Admitted.Add(Agent, { Now + WalkThere + Tuning.AdmitSeconds, false, Joined, Ask.Direction });
	++Load;
	LastMoved = Now;
}

FCrowdZoneGate::FWaiting FCrowdZoneGate::Join(double FirstAsked, double Now, bool bLapsedTurn, const FCrowdGateAsk& Ask,
	const FCrowdGateTuning& Tuning) const {
	FWaiting Waiting;
	Waiting.FirstAsked = Waiting.Turn = FirstAsked;
	Waiting.LastAsked = Now;
	Waiting.Ask = Ask;
	Waiting.JoinedAlong = Ask.Along;
	// Its own lean and gap for this queue
	FRandomStream Random{ CrowdRandom(Ask.Seed, GetTypeHash(FirstAsked)) };
	Waiting.Sway = Random.FRandRange(-1., 1.);
	Waiting.GapShare = Random.FRandRange(1. - Tuning.GapVariation, 1. + Tuning.GapVariation);
	// Cutting in: the impatient and brisk only, and not one taking up a turn it had
	const double Chance{ double(Tuning.CutChance) * (1. - FMath::Clamp(Ask.Patience, 0.f, 1.f)) * FMath::Clamp(Ask.Pace, 0.f, 1.f) };
	if (bLapsedTurn || Queue.IsEmpty() || Random.FRand() >= Chance) return Waiting;
	// Up to CutSeconds earlier, never before the front one's turn
	double FrontTurn{ TNumericLimits<double>::Max() };
	for (const TPair<FMassEntityHandle, FWaiting>& Other : Queue) FrontTurn = FMath::Min(FrontTurn, Other.Value.Turn);
	const double Earlier{ FirstAsked - Random.FRandRange(Tuning.CutShare.Min, Tuning.CutShare.Max) * double(Tuning.CutSeconds) };
	Waiting.Turn = FMath::Min(FirstAsked, FMath::Max(Earlier, FrontTurn + 0.001));
	return Waiting;
}

void FCrowdZoneGate::PlaceQueue(const FCrowdGateTuning& Tuning) {
	TArray<TPair<FMassEntityHandle, FWaiting*>, TInlineAllocator<16>> InOrder;
	for (TPair<FMassEntityHandle, FWaiting>& Waiting : Queue) InOrder.Emplace(Waiting.Key, &Waiting.Value);
	InOrder.StableSort([](const TPair<FMassEntityHandle, FWaiting*>& A, const TPair<FMassEntityHandle, FWaiting*>& B) {
		return IsAhead(*A.Value, *B.Value);
	});
	// The front one HoldDistance before the mouth, each other one behind the one ahead by both their personal spaces and
	// its own gap; each to the side by its own lean, half towards the one ahead's, more the further back (a third at the
	// front, all of it from the third back)
	double Place{ -double(Tuning.HoldDistance) };
	double Beside{};
	const FWaiting* Ahead{};
	for (int32 i{}; i < InOrder.Num(); ++i) {
		FWaiting& Waiting{ *InOrder[i].Value };
		if (Ahead) {
			const double Gap{ FMath::Max(0., CrowdTuning::ByTrait(Tuning.GapByPatience, Waiting.Ask.Patience) * Waiting.GapShare) };
			Place -= double(Ahead->Ask.PersonalSpace) + double(Waiting.Ask.PersonalSpace) + Gap;
		}
		const double Own{ Waiting.Sway * double(Tuning.QueueSway) * FMath::Min(1., double(i + 1) / 3.) };
		Beside = Ahead ? 0.5 * (Own + Beside) : Own;
		// Moved (the queue moved up, or someone cut in ahead): it decides what to do about it
		if (FMath::Abs(Waiting.PlaceAlong - Place) > 1. || FMath::Abs(Waiting.PlaceBeside - Beside) > 1.) ToWake.AddUnique(InOrder[i].Key);
		Waiting.PlaceAlong = Place;
		Waiting.PlaceBeside = Beside;
		Ahead = &Waiting;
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

bool FCrowdZoneGate::HasSpacing(const FCrowdGateAsk& Ask, const FCrowdGateTuning& Tuning) const {
	// Along is negative before the mouth: the one ahead's depth plus how far before the mouth this one stands
	const TOptional<double>& Ahead{ NearestInside[WayIndex(Ask.Direction)] };
	return !Ahead || *Ahead - Ask.Along >= double(Tuning.EntrySpacing);
}

bool FCrowdZoneGate::IsAhead(const FWaiting& A, const FWaiting& B) {
	return A.Turn < B.Turn || (A.Turn == B.Turn && A.JoinedAlong > B.JoinedAlong);
}

void FCrowdZoneGate::Reset() {
	Admitted.Reset();
	Queue.Reset();
	Lapsed.Reset();
	ServiceSeconds = LastAdmittedWithQueue = 0.;
	Inside.Reset();
	ToWake.Reset();
	Load = 0;
	QueueDepth = 0.;
	LastMoved = 0.;
	NearestInside[0].Reset();
	NearestInside[1].Reset();
}
