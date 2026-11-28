// Automation tests for the queue at a lift's stop: the shared queue behaviour (FCrowdQueue) with the lift's rule for who goes in, and the
// subsystem's calling of the cabin, boarding priority and what the queues tell the agents' costs

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdLaneSettings.h"
#include "CrowdLiftQueue.h"
#include "CrowdLiftSubsystem.h"

namespace {
	// Every agent queuing alike: single file, no gaps of their own, nobody cutting in (for exact places)
	FCrowdGateTuning SingleFileGates() {
		FCrowdGateTuning Tuning;
		Tuning.QueueSway = 0.f;
		Tuning.GapByPatience = FFloatInterval(0.f, 0.f);
		Tuning.GapVariation = 0.f;
		Tuning.CutChance = 0.f;
		return Tuning;
	}

	FCrowdQueueAsk QueueAsker(double Along, uint32 Seed, int32 Priority = 0) {
		FCrowdQueueAsk Ask;
		Ask.Along = Along;
		Ask.PersonalSpace = 30.f;
		Ask.Speed = 100.f;
		Ask.Seed = Seed;
		Ask.Priority = Priority;
		return Ask;
	}
}

// The queue: nobody goes in with the doors shut; with them open as many as the cabin has room for, a higher priority first, each in turn
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftQueueRule, "CrowdCrush.Lift.QueueRule", CC_TEST_FLAGS)
bool FCrowdCrushLiftQueueRule::RunTest(const FString& Parameters) {
	const FCrowdGateTuning Tuning{ SingleFileGates() };
	const FMassEntityHandle A(1, 1), B(2, 1), C(3, 1), Disabled(4, 1);
	FCrowdLiftStopQueue Queue;
	FCrowdQueueSpot Spot;

	Queue.Update(false, 8, 0., Tuning);
	TestFalse(TEXT("Doors shut: A queues"), Queue.Ask(A, 0.0, QueueAsker(-300., 1), Tuning, Spot));
	TestFalse(TEXT("... so does B, behind A"), Queue.Ask(B, 0.1, QueueAsker(-300., 2), Tuning, Spot));
	TestFalse(TEXT("The disabled agent arrives last"), Queue.Ask(Disabled, 0.2, QueueAsker(-300., 4, CrowdLift::DisabledPriority), Tuning, Spot));
	TestTrue(TEXT("... and is at the front of the queue"), Queue.CountAhead(Disabled) == 0 && Queue.CountAhead(A) == 1 && Queue.CountAhead(B) == 2);
	TestTrue(TEXT("The queue counts them, one disabled"), Queue.NumQueued() == 3 && Queue.CountQueuedWithPriority(CrowdLift::DisabledPriority) == 1);

	// Doors open with room for two: the disabled agent first, then A
	Queue.Update(true, 2, 0.3, Tuning);
	TestTrue(TEXT("Room for two: the disabled agent is let in"), Queue.IsAdmitted(Disabled));
	TestTrue(TEXT("... then A, who came first"), Queue.IsAdmitted(A));
	TestFalse(TEXT("... B waits: the cabin is full"), Queue.IsAdmitted(B));
	TestTrue(TEXT("B is still queued"), Queue.IsQueued(B) && Queue.NumBoarding() == 2 && Queue.HasBoarding());

	// Those boarding keep their room: another update with the same room lets nobody else in
	Queue.Ask(B, 0.35, QueueAsker(-300., 2), Tuning, Spot);
	Queue.Update(true, 2, 0.4, Tuning);
	TestFalse(TEXT("Nobody more while two are boarding"), Queue.IsAdmitted(B));

	// One boards (leaves the queue): the room is free again only when the cabin says so (it counts its riders)
	Queue.Leave(Disabled);
	Queue.Ask(B, 0.45, QueueAsker(-300., 2), Tuning, Spot);
	Queue.Update(true, 1, 0.5, Tuning);
	TestFalse(TEXT("One aboard, the cabin has one place left but A is on its way: B waits"), Queue.IsAdmitted(B));
	Queue.Leave(A);
	Queue.Ask(B, 0.55, QueueAsker(-300., 2), Tuning, Spot);
	Queue.Update(true, 0, 0.6, Tuning);
	TestFalse(TEXT("The cabin is full: B waits"), Queue.IsAdmitted(B));
	Queue.Ask(B, 0.65, QueueAsker(-300., 2), Tuning, Spot);
	Queue.Update(true, 1, 0.7, Tuning);
	TestTrue(TEXT("A place frees: B is let in"), Queue.IsAdmitted(B));
	Queue.Leave(B);
	TestFalse(TEXT("... aboard: nothing boarding, the doors may close"), Queue.HasBoarding());

	// Let in and not aboard in time: the place is given back, and its turn kept for a moment
	Queue.Reset();
	Queue.Update(false, 8, 1., Tuning);
	Queue.Ask(C, 1., QueueAsker(-200., 3), Tuning, Spot);
	Queue.Update(true, 1, 1.1, Tuning);
	TestTrue(TEXT("C is let in"), Queue.IsAdmitted(C));
	Queue.Update(true, 1, 1.1 + 200. / 100. + Tuning.AdmitSeconds + 1., Tuning);
	TestFalse(TEXT("... never boards: the room is given back"), Queue.IsAdmitted(C));

	// Its turn is kept: asking again, C is ahead of D, who joined after C was let in
	const FMassEntityHandle D(5, 1);
	const double Later{ 1.1 + 200. / 100. + Tuning.AdmitSeconds + 1. };
	Queue.Reset();
	Queue.Update(false, 8, 1., Tuning);
	Queue.Ask(C, 1., QueueAsker(-200., 3), Tuning, Spot);
	Queue.Update(true, 1, 1.1, Tuning);
	Queue.Ask(D, Later - 0.2, QueueAsker(-200., 5), Tuning, Spot);
	Queue.Update(false, 0, Later, Tuning);
	Queue.Ask(D, Later + 0.05, QueueAsker(-200., 5), Tuning, Spot);
	Queue.Ask(C, Later + 0.1, QueueAsker(-200., 3), Tuning, Spot);
	TestTrue(TEXT("A place that lapsed keeps its turn: C asks again and is ahead of D"), Queue.CountAhead(C) == 0 && Queue.CountAhead(D) == 1);
	return true;
}

// Those leaving first: the chance that a queued agent pushes in while some are still leaving is weighted by its patience and by how many are left, and
// each agent has its own roll for an opening of the doors
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftQueueLeavers, "CrowdCrush.Lift.QueueLeavers", CC_TEST_FLAGS)
bool FCrowdCrushLiftQueueLeavers::RunTest(const FString& Parameters) {
	const FCrowdLiftTuning Rules;
	using namespace CrowdLift;
	// The chance
	TestEqual(TEXT("Nobody still leaving: it goes in"), RushChance(0.9f, 0, 8, Rules), 1.f);
	TestTrue(TEXT("One of eight leaving, average patience: (1 - 0.5) of the 7/8 room"), FMath::IsNearlyEqual(RushChance(0.5f, 1, 8, Rules), 0.5f * 0.875f));
	TestTrue(TEXT("The more patient, the less likely (two of eight leaving)"), RushChance(0.9f, 2, 8, Rules) < RushChance(0.5f, 2, 8, Rules) && RushChance(0.5f, 2, 8, Rules) < RushChance(0.1f, 2, 8, Rules));
	TestTrue(TEXT("The fewer left inside, the more likely"), RushChance(0.3f, 6, 8, Rules) < RushChance(0.3f, 3, 8, Rules) && RushChance(0.3f, 3, 8, Rules) < RushChance(0.3f, 1, 8, Rules));
	TestEqual(TEXT("The most patient never pushes in"), RushChance(1.f, 1, 8, Rules), 0.f);
	TestEqual(TEXT("A cabin all still leaving leaves no room to push into"), RushChance(0.f, 8, 8, Rules), 0.f);
	FCrowdLiftTuning Never;
	Never.RushChanceScale = 0.f;
	TestEqual(TEXT("A scale of 0: nobody pushes in"), RushChance(0.f, 1, 8, Never), 0.f);

	// The roll: it goes in if its roll falls under the chance, so over all the rolls the share that do is the chance
	int32 In{ 0 };
	for (int32 i{}; i < 1000; ++i) In += MayEnterNow(0.3f, 2, 8, (float(i) + 0.5f) / 1000.f, Rules) ? 1 : 0;
	TestTrue(*FString::Printf(TEXT("Over every roll, the share that push in is the chance (%.3f of %.3f)"), In / 1000., RushChance(0.3f, 2, 8, Rules)),
		FMath::Abs(In / 1000. - double(RushChance(0.3f, 2, 8, Rules))) < 0.005);
	// One agent as those leaving thin out: waits, then goes in (the same roll)
	TestFalse(TEXT("A middling roll with most of the cabin still leaving: it waits"), MayEnterNow(0.5f, 6, 8, 0.3f, Rules));
	TestTrue(TEXT("... and with few left it goes in"), MayEnterNow(0.5f, 2, 8, 0.3f, Rules));
	TestTrue(TEXT("Nobody left: any roll goes in"), MayEnterNow(1.f, 0, 8, 0.99f, Rules));

	// In a queue at the stop: each agent's roll is its own seed's, the same each time, for the opening of the doors (the first: salt 1)
	const auto RollOf = [](uint32 Seed) { return CrowdRandom(Seed, 1).FRand(); };
	uint32 MidSeed{ 0 }, HighSeed{ 0 };
	for (uint32 Seed{ 1 }; Seed < 2000 && !(MidSeed && HighSeed); ++Seed) {
		const float Roll{ RollOf(Seed) };
		if (!MidSeed && Roll > 0.4f && Roll < 0.6f) MidSeed = Seed;
		if (!HighSeed && Roll > 0.95f) HighSeed = Seed;
	}
	if (!TestTrue(TEXT("Found agents with a middling and a high roll"), MidSeed && HighSeed)) return false;
	const FCrowdGateTuning Tuning{ SingleFileGates() };
	const FMassEntityHandle Patient(1, 1), Pushy(2, 1), Unlucky(3, 1);
	const auto Ask = [&](uint32 Seed, float Patience) {
		FCrowdQueueAsk Result{ QueueAsker(-300., Seed) };
		Result.Patience = Patience;
		return Result;
	};
	FCrowdLiftStopQueue Queue;
	FCrowdQueueSpot Spot;
	Queue.Update(false, 8, 0, 8, 0., Tuning, Rules);
	Queue.Ask(Patient, 0., Ask(MidSeed, 0.9f), Tuning, Spot);
	// Doors open with one of eight still leaving: a patient agent with a middling roll waits
	Queue.Update(true, 8, 1, 8, 0.2, Tuning, Rules);
	TestFalse(TEXT("The doors are open but one is still leaving: the patient agent waits"), Queue.IsAdmitted(Patient));
	Queue.Ask(Patient, 0.3, Ask(MidSeed, 0.9f), Tuning, Spot);
	Queue.Update(true, 8, 0, 8, 0.4, Tuning, Rules);
	TestTrue(TEXT("They are out: it goes in"), Queue.IsAdmitted(Patient));

	// The same roll, an impatient agent: it pushes in with one still leaving
	Queue.Reset();
	Queue.Update(false, 8, 0, 8, 1., Tuning, Rules);
	Queue.Ask(Pushy, 1., Ask(MidSeed, 0.f), Tuning, Spot);
	Queue.Update(true, 8, 1, 8, 1.2, Tuning, Rules);
	TestTrue(TEXT("The impatient agent (the same roll) pushes in with one still leaving"), Queue.IsAdmitted(Pushy));

	// An impatient agent with a high roll is unlucky: it waits, then goes in once nobody is left (a new opening is a new roll)
	Queue.Reset();
	Queue.Update(false, 8, 0, 8, 2., Tuning, Rules);
	Queue.Ask(Unlucky, 2., Ask(HighSeed, 0.f), Tuning, Spot);
	Queue.Update(true, 8, 1, 8, 2.2, Tuning, Rules);
	TestFalse(TEXT("An impatient agent with a high roll waits with one still leaving"), Queue.IsAdmitted(Unlucky));
	Queue.Ask(Unlucky, 2.3, Ask(HighSeed, 0.f), Tuning, Spot);
	Queue.Update(true, 8, 0, 8, 2.4, Tuning, Rules);
	TestTrue(TEXT("Nobody left: it goes in"), Queue.IsAdmitted(Unlucky));
	return true;
}

// The same queue as the gantry's: nothing in the lift's own code decides places or turns
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftQueueShared, "CrowdCrush.Lift.QueueShared", CC_TEST_FLAGS)
bool FCrowdCrushLiftQueueShared::RunTest(const FString& Parameters) {
	const FCrowdGateTuning Tuning{ SingleFileGates() };
	const FMassEntityHandle A(1, 1), B(2, 1), C(3, 1);
	const double R = 30.;
	FCrowdLiftStopQueue Queue;
	FCrowdQueueSpot Spot;
	Queue.Update(false, 8, 0., Tuning);
	Queue.Ask(A, 0., QueueAsker(-300., 1), Tuning, Spot);
	TestTrue(TEXT("The front one stands HoldDistance before the door"), FMath::IsNearlyEqual(Spot.Along, -double(Tuning.HoldDistance)));
	Queue.Ask(B, 0.1, QueueAsker(-300., 2), Tuning, Spot);
	TestTrue(TEXT("The next stands behind it by both personal spaces (and a gap, none with this tuning)"), Spot.Along <= -double(Tuning.HoldDistance) - 2. * R);
	Queue.Ask(C, 0.2, QueueAsker(-300., 3), Tuning, Spot);
	TestTrue(TEXT("The queue reaches back past the three of them"), Queue.GetQueueDepth() >= double(Tuning.HoldDistance) + 4. * R);
	// A lift's queue doesn't drop agents for being quiet (they wait at their places and ask once; their own task cancels them when they give up)
	Queue.Update(false, 8, 0.2 + Tuning.AskLapseSeconds + 1., Tuning);
	TestEqual(TEXT("Nobody asking again: all three still queued"), Queue.NumQueued(), 3);
	// One gives up: the others move up
	Queue.Leave(A);
	Queue.Update(false, 8, 5., Tuning);
	FCrowdQueueSpot Moved;
	TestTrue(TEXT("A left: B is at the front now"), Queue.NumQueued() == 2 && Queue.GetPlace(B, Moved) && FMath::IsNearlyEqual(Moved.Along, -double(Tuning.HoldDistance)));
	return true;
}

// The subsystem: queued agents call the cabin, it opens for them, disabled agents board first, the agents' costs see the queue
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftQueueSubsystem, "CrowdCrush.Lift.QueueSubsystem", CC_TEST_FLAGS)
bool FCrowdCrushLiftQueueSubsystem::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts)) return false;
	FCrowdLiftSetup Setup;
	Setup.StopHeightsCm = { 20.f, 470.f };
	Setup.Lobbies = { FVector(200., 0., 20.), FVector(200., 0., 470.) };
	Setup.Inward = FVector(-1., 0., 0.);
	Setup.Capacity = 1;
	const int32 Id = Lifts->AddLift(Setup);
	const FMassEntityHandle A(1, 1), Disabled(2, 1);
	FCrowdQueueSpot Spot;

	// At the top, doors shut: A queues and the cabin is called
	TestFalse(TEXT("A queues at the top"), Lifts->AskToBoard(Id, 1, A, QueueAsker(-300., 1), Spot));
	FVector FirstPlace, FirstInward;
	TestTrue(TEXT("A's place"), Lifts->GetQueuePlace(Id, 1, A, FirstPlace, FirstInward));
	TestTrue(TEXT("The first in the queue stands outside the doorway (the 2 m cabin's door is within Y = 100), on the left of the way in"), FirstPlace.Y < -100.);
	TestFalse(TEXT("... so does the disabled agent, who came later"), Lifts->AskToBoard(Id, 1, Disabled, QueueAsker(-300., 2, CrowdLift::DisabledPriority), Spot));
	CrowdLift::FView View;
	Lifts->GetView(Id, View);
	TestTrue(TEXT("The view counts the queue, one of them disabled"), View.WaitingAt(1) == 2 && View.DisabledWaitingAt(1) == 1 && View.WaitingAt(0) == 0);
	TestTrue(TEXT("The cabin was called"), Lifts->GetCabin(Id)->HasPending());

	// Where they stand: back from the lobby along the way in, the disabled agent at the front
	FVector Place, Inward;
	TestTrue(TEXT("A's place"), Lifts->GetQueuePlace(Id, 1, A, Place, Inward));
	TestTrue(TEXT("... on the lobby's floor, back from it (away from the door)"), FMath::IsNearlyEqual(Place.Z, 470.) && Place.X >= 199. && Inward.Equals(FVector(-1., 0., 0.)));
	FVector FrontPlace;
	TestTrue(TEXT("The disabled agent's place"), Lifts->GetQueuePlace(Id, 1, Disabled, FrontPlace, Inward));
	TestTrue(TEXT("... first in the queue (left), A second beside it on the other side, level with it"), FrontPlace.Y < 0. && Place.Y > 0. && FMath::IsNearlyEqual(FrontPlace.X, Place.X, 25.));

	TArray<FMassEntityHandle> Joined;
	Lifts->TakeAgentsToWake(Joined);
	TestTrue(TEXT("Joining woke both for their places"), Joined.Contains(A) && Joined.Contains(Disabled));

	// The cabin comes and opens: the disabled agent boards first (room for one)
	bool bOpened{ false };
	for (int32 i{}; i < 600 && !bOpened; ++i) {
		Lifts->Tick(0.1f);
		bOpened = Lifts->GetCabin(Id)->AreDoorsOpen() && Lifts->GetCabin(Id)->Stop == 1;
	}
	TestTrue(TEXT("The cabin arrives with its doors open"), bOpened);
	Lifts->Tick(0.1f);
	TestTrue(TEXT("The disabled agent is let in first"), Lifts->IsAdmitted(Id, 1, Disabled));
	TestFalse(TEXT("A waits: one place"), Lifts->IsAdmitted(Id, 1, A));
	TestTrue(TEXT("Asking again, the disabled agent may go in"), Lifts->AskToBoard(Id, 1, Disabled, QueueAsker(-100., 2, CrowdLift::DisabledPriority), Spot));

	// Those who woke: the queue told them
	TArray<FMassEntityHandle> Wake;
	Lifts->TakeAgentsToWake(Wake);
	TestTrue(TEXT("The agent let in was woken to walk aboard"), Wake.Contains(Disabled));

	// Aboard: it leaves the queue
	Lifts->LeaveQueue(Id, 1, Disabled);
	TestFalse(TEXT("Aboard: no longer let in"), Lifts->IsAdmitted(Id, 1, Disabled));
	Lifts->GetView(Id, View);
	TestEqual(TEXT("Only A is still queued"), View.WaitingAt(1), 1);
	return true;
}

// Where those waiting stand: in two columns outside the doorway, alternately, the front pair nearest the door and each pair behind the one before; the
// lane between the door and the lobby stays clear for those getting out
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftQueueSides, "CrowdCrush.Lift.QueueSides", CC_TEST_FLAGS)
bool FCrowdCrushLiftQueueSides::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts)) return false;
	FCrowdLiftSetup Setup;
	Setup.StopHeightsCm = { 20.f, 470.f };
	Setup.Lobbies = { FVector(200., 0., 20.), FVector(200., 0., 470.) };
	Setup.CabinCentre = FVector(0., 0., 20.);
	Setup.CabinSizeCm = FVector2D(200., 200.);
	Setup.Inward = FVector(-1., 0., 0.);
	const int32 Id = Lifts->AddLift(Setup);
	const FMassEntityHandle Agents[4] = { FMassEntityHandle(1, 1), FMassEntityHandle(2, 1), FMassEntityHandle(3, 1), FMassEntityHandle(4, 1) };
	FCrowdQueueSpot Spot;
	// The cabin is away and the doors shut: all four queue, in the order they asked (the nearer the door when they came, the earlier)
	for (int32 i{}; i < 4; ++i) Lifts->AskToBoard(Id, 1, Agents[i], QueueAsker(-100. - 200. * i, uint32(i + 1)), Spot);
	FVector Place[4], Inward;
	for (int32 i{}; i < 4; ++i) {
		if (!TestTrue(*FString::Printf(TEXT("Agent %d is queued"), i), Lifts->GetQueuePlace(Id, 1, Agents[i], Place[i], Inward))) return false;
	}
	const double Edge{ Setup.CabinSizeCm.Y * 0.5 };
	bool bClear{ true };
	for (const FVector& P : Place) bClear &= FMath::Abs(P.Y) > Edge;
	TestTrue(TEXT("Nobody stands in the doorway's width: the lane out is clear"), bClear);
	TestTrue(TEXT("The first two are on opposite sides"), Place[0].Y * Place[1].Y < 0.);
	TestTrue(TEXT("The third is on the first's side, the fourth on the second's"), Place[2].Y * Place[0].Y > 0. && Place[3].Y * Place[1].Y > 0.);
	TestTrue(TEXT("The first pair are nearest the door and level, the next pair behind them"), FMath::IsNearlyEqual(Place[0].X, Place[1].X, 25.) && Place[2].X > Place[0].X + 20. && Place[3].X > Place[1].X + 20.);
	return true;
}

#endif
