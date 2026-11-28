#include "CrowdQueue.h"
#include "CrowdLaneTuning.h"

bool FCrowdQueue::Ask(FMassEntityHandle Agent, double Now, const FCrowdQueueAsk& AskedAs, const FCrowdGateTuning& Tuning, FCrowdQueueSpot& OutSpot) {
	if (IsAdmitted(Agent)) return true;
	// Room, and nobody waiting: in at once (no frame's wait). Otherwise it queues and the next update lets it in in turn
	if (Queue.IsEmpty() && CanAdmit(AskedAs, Tuning)) {
		Admit(Agent, AskedAs, Now, Now, Tuning);
		NoteMoved(Now);
		return true;
	}
	// The first to wait starts the clock a jam is measured by
	if (Queue.IsEmpty()) LastMoved = Now;
	FWaiting* Waiting{ Queue.Find(Agent) };
	if (!Waiting) {
		// In turn; one let in that didn't get in in time (someone in the way) keeps its turn
		FLapsedTurn Turn{ Now, Now };
		const bool bLapsedTurn{ Lapsed.RemoveAndCopyValue(Agent, Turn) };
		Queue.Add(Agent, Join(Turn.FirstAsked, Now, bLapsedTurn, AskedAs, Tuning));
		PlaceQueue(Tuning);
		// Its StateTree takes it to its place (FQueueAtGateTask)
		ToWake.AddUnique(Agent);
		Waiting = Queue.Find(Agent);
	}
	Waiting->LastAsked = Now;
	Waiting->Asked = AskedAs;
	OutSpot.Along = Waiting->PlaceAlong;
	OutSpot.Beside = Waiting->PlaceBeside;
	return false;
}

void FCrowdQueue::ExpireWaiting(double Now, const FCrowdGateTuning& Tuning) {
	// Turns not taken up again soon (it went elsewhere): gone
	for (auto It{ Lapsed.CreateIterator() }; It; ++It) {
		if (Now - It.Value().Since > Tuning.AskLapseSeconds) It.RemoveCurrent();
	}
	// Stopped asking: gave up, or went another way
	if (LapsesWhenQuiet()) {
		for (auto It{ Queue.CreateIterator() }; It; ++It) {
			if (Now - It.Value().LastAsked > Tuning.AskLapseSeconds) It.RemoveCurrent();
		}
	}
	if (Queue.IsEmpty()) LastAdmittedWithQueue = 0.;
}

void FCrowdQueue::AdmitFront(double Now, const FCrowdGateTuning& Tuning) {
	// The front of the queue (its turn first) while the thing has room
	while (!Queue.IsEmpty()) {
		const FWaiting* Front{};
		FMassEntityHandle First;
		for (const TPair<FMassEntityHandle, FWaiting>& Waiting : Queue) {
			if (!Front || IsAhead(Waiting.Value, *Front)) {
				Front = &Waiting.Value;
				First = Waiting.Key;
			}
		}
		const FCrowdQueueAsk Asked{ Front->Asked };
		if (!CanAdmit(Asked, Tuning)) break;
		const double Joined{ Front->FirstAsked };
		Queue.Remove(First);
		Admit(First, Asked, Joined, Now, Tuning);
		NoteMoved(Now);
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

double FCrowdQueue::AdmissionDeadline(const FCrowdQueueAsk& AskedAs, double Now, const FCrowdGateTuning& Tuning) {
	return Now + FMath::Max(0., -AskedAs.Along) / FMath::Max(double(AskedAs.Speed), 1.) + double(Tuning.AdmitSeconds);
}

int32 FCrowdQueue::CountAhead(FMassEntityHandle Agent) const {
	const FWaiting* Mine{ Queue.Find(Agent) };
	if (!Mine) return Queue.Num();
	int32 Ahead{};
	for (const TPair<FMassEntityHandle, FWaiting>& Waiting : Queue) {
		if (Waiting.Key != Agent && IsAhead(Waiting.Value, *Mine)) ++Ahead;
	}
	return Ahead;
}

int32 FCrowdQueue::CountQueuedWithPriority(int32 MinPriority) const {
	int32 Count{};
	for (const TPair<FMassEntityHandle, FWaiting>& Waiting : Queue) Count += Waiting.Value.Asked.Priority >= MinPriority ? 1 : 0;
	return Count;
}

TOptional<int32> FCrowdQueue::GetQueuedDirection(FMassEntityHandle Agent) const {
	const FWaiting* Waiting{ Queue.Find(Agent) };
	return Waiting ? TOptional<int32>(Waiting->Asked.Direction) : TOptional<int32>();
}

bool FCrowdQueue::GetPlace(FMassEntityHandle Agent, FCrowdQueueSpot& OutPlace) const {
	const FWaiting* Waiting{ Queue.Find(Agent) };
	if (!Waiting) return false;
	OutPlace.Along = Waiting->PlaceAlong;
	OutPlace.Beside = Waiting->PlaceBeside;
	return true;
}

void FCrowdQueue::TakeAgentsToWake(TArray<FMassEntityHandle>& Out) {
	Out.Append(ToWake);
	ToWake.Reset();
}

FCrowdQueue::FWaiting FCrowdQueue::Join(double FirstAsked, double Now, bool bLapsedTurn, const FCrowdQueueAsk& AskedAs, const FCrowdGateTuning& Tuning) const {
	FWaiting Waiting;
	Waiting.FirstAsked = Waiting.Turn = FirstAsked;
	Waiting.LastAsked = Now;
	Waiting.Asked = AskedAs;
	Waiting.JoinedAlong = AskedAs.Along;
	// Its own lean and gap for this queue
	FRandomStream Random{ CrowdRandom(AskedAs.Seed, GetTypeHash(FirstAsked)) };
	Waiting.Sway = Random.FRandRange(-1., 1.);
	Waiting.GapShare = Random.FRandRange(1. - Tuning.GapVariation, 1. + Tuning.GapVariation);
	// Cutting in: the impatient and brisk only, and not one taking up a turn it had
	const double Chance{ double(Tuning.CutChance) * (1. - FMath::Clamp(AskedAs.Patience, 0.f, 1.f)) * FMath::Clamp(AskedAs.Pace, 0.f, 1.f) };
	if (bLapsedTurn || Queue.IsEmpty() || Random.FRand() >= Chance) return Waiting;
	// Up to CutSeconds earlier, never before the front one's turn (among those of its own priority: it never goes ahead of a higher one anyway)
	double FrontTurn{ TNumericLimits<double>::Max() };
	for (const TPair<FMassEntityHandle, FWaiting>& Other : Queue) {
		if (Other.Value.Asked.Priority == AskedAs.Priority) FrontTurn = FMath::Min(FrontTurn, Other.Value.Turn);
	}
	if (FrontTurn == TNumericLimits<double>::Max()) return Waiting;
	const double Earlier{ FirstAsked - Random.FRandRange(Tuning.CutShare.Min, Tuning.CutShare.Max) * double(Tuning.CutSeconds) };
	Waiting.Turn = FMath::Min(FirstAsked, FMath::Max(Earlier, FrontTurn + 0.001));
	return Waiting;
}

void FCrowdQueue::PlaceQueue(const FCrowdGateTuning& Tuning) {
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
			const double Gap{ FMath::Max(0., CrowdTuning::ByTrait(Tuning.GapByPatience, Waiting.Asked.Patience) * Waiting.GapShare) };
			Place -= double(Ahead->Asked.PersonalSpace) + double(Waiting.Asked.PersonalSpace) + Gap;
		}
		const double Own{ Waiting.Sway * double(Tuning.QueueSway) * FMath::Min(1., double(i + 1) / 3.) };
		Beside = Ahead ? 0.5 * (Own + Beside) : Own;
		// Moved (the queue moved up, or someone cut in ahead): it decides what to do about it
		if (FMath::Abs(Waiting.PlaceAlong - Place) > 1. || FMath::Abs(Waiting.PlaceBeside - Beside) > 1.) ToWake.AddUnique(InOrder[i].Key);
		Waiting.PlaceAlong = Place;
		Waiting.PlaceBeside = Beside;
		Ahead = &Waiting;
	}
	QueueDepth = Ahead ? -Place + double(Ahead->Asked.PersonalSpace) : 0.;
}

void FCrowdQueue::LeaveQueue(FMassEntityHandle Agent) {
	// The others move up at the next update
	Queue.Remove(Agent);
	Lapsed.Remove(Agent);
	if (Queue.IsEmpty()) LastAdmittedWithQueue = 0.;
}

void FCrowdQueue::ResetQueue() {
	Queue.Reset();
	Lapsed.Reset();
	ServiceSeconds = LastAdmittedWithQueue = 0.;
	ToWake.Reset();
	QueueDepth = 0.;
	LastMoved = 0.;
}

bool FCrowdQueue::IsAhead(const FWaiting& A, const FWaiting& B) {
	if (A.Asked.Priority != B.Asked.Priority) return A.Asked.Priority > B.Asked.Priority;
	return A.Turn < B.Turn || (A.Turn == B.Turn && A.JoinedAlong > B.JoinedAlong);
}
