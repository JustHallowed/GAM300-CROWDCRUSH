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

	FCrowdQueueAsk Asker(double Along, uint32 Seed, int32 Priority = 0) {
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
	TestFalse(TEXT("Doors shut: A queues"), Queue.Ask(A, 0.0, Asker(-300., 1), Tuning, Spot));
	TestFalse(TEXT("... so does B, behind A"), Queue.Ask(B, 0.1, Asker(-300., 2), Tuning, Spot));
	TestFalse(TEXT("The disabled agent arrives last"), Queue.Ask(Disabled, 0.2, Asker(-300., 4, CrowdLift::DisabledPriority), Tuning, Spot));
	TestTrue(TEXT("... and is at the front of the queue"), Queue.CountAhead(Disabled) == 0 && Queue.CountAhead(A) == 1 && Queue.CountAhead(B) == 2);
	TestTrue(TEXT("The queue counts them, one disabled"), Queue.NumQueued() == 3 && Queue.CountQueuedWithPriority(CrowdLift::DisabledPriority) == 1);

	// Doors open with room for two: the disabled agent first, then A
	Queue.Update(true, 2, 0.3, Tuning);
	TestTrue(TEXT("Room for two: the disabled agent is let in"), Queue.IsAdmitted(Disabled));
	TestTrue(TEXT("... then A, who came first"), Queue.IsAdmitted(A));
	TestFalse(TEXT("... B waits: the cabin is full"), Queue.IsAdmitted(B));
	TestTrue(TEXT("B is still queued"), Queue.IsQueued(B) && Queue.NumBoarding() == 2 && Queue.HasBoarding());

	// Those boarding keep their room: another update with the same room lets nobody else in
	Queue.Ask(B, 0.35, Asker(-300., 2), Tuning, Spot);
	Queue.Update(true, 2, 0.4, Tuning);
	TestFalse(TEXT("Nobody more while two are boarding"), Queue.IsAdmitted(B));

	// One boards (leaves the queue): the room is free again only when the cabin says so (it counts its riders)
	Queue.Leave(Disabled);
	Queue.Ask(B, 0.45, Asker(-300., 2), Tuning, Spot);
	Queue.Update(true, 1, 0.5, Tuning);
	TestFalse(TEXT("One aboard, the cabin has one place left but A is on its way: B waits"), Queue.IsAdmitted(B));
	Queue.Leave(A);
	Queue.Ask(B, 0.55, Asker(-300., 2), Tuning, Spot);
	Queue.Update(true, 0, 0.6, Tuning);
	TestFalse(TEXT("The cabin is full: B waits"), Queue.IsAdmitted(B));
	Queue.Ask(B, 0.65, Asker(-300., 2), Tuning, Spot);
	Queue.Update(true, 1, 0.7, Tuning);
	TestTrue(TEXT("A place frees: B is let in"), Queue.IsAdmitted(B));
	Queue.Leave(B);
	TestFalse(TEXT("... aboard: nothing boarding, the doors may close"), Queue.HasBoarding());

	// Let in and not aboard in time: the place is given back, and its turn kept for a moment
	Queue.Reset();
	Queue.Update(false, 8, 1., Tuning);
	Queue.Ask(C, 1., Asker(-200., 3), Tuning, Spot);
	Queue.Update(true, 1, 1.1, Tuning);
	TestTrue(TEXT("C is let in"), Queue.IsAdmitted(C));
	Queue.Update(true, 1, 1.1 + 200. / 100. + Tuning.AdmitSeconds + 1., Tuning);
	TestFalse(TEXT("... never boards: the room is given back"), Queue.IsAdmitted(C));

	// Its turn is kept: asking again, C is ahead of D, who joined after C was let in
	const FMassEntityHandle D(5, 1);
	const double Later{ 1.1 + 200. / 100. + Tuning.AdmitSeconds + 1. };
	Queue.Reset();
	Queue.Update(false, 8, 1., Tuning);
	Queue.Ask(C, 1., Asker(-200., 3), Tuning, Spot);
	Queue.Update(true, 1, 1.1, Tuning);
	Queue.Ask(D, Later - 0.2, Asker(-200., 5), Tuning, Spot);
	Queue.Update(false, 0, Later, Tuning);
	Queue.Ask(D, Later + 0.05, Asker(-200., 5), Tuning, Spot);
	Queue.Ask(C, Later + 0.1, Asker(-200., 3), Tuning, Spot);
	TestTrue(TEXT("A place that lapsed keeps its turn: C asks again and is ahead of D"), Queue.CountAhead(C) == 0 && Queue.CountAhead(D) == 1);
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
	Queue.Ask(A, 0., Asker(-300., 1), Tuning, Spot);
	TestTrue(TEXT("The front one stands HoldDistance before the door"), FMath::IsNearlyEqual(Spot.Along, -double(Tuning.HoldDistance)));
	Queue.Ask(B, 0.1, Asker(-300., 2), Tuning, Spot);
	TestTrue(TEXT("The next stands behind it by both personal spaces (and a gap, none with this tuning)"), Spot.Along <= -double(Tuning.HoldDistance) - 2. * R);
	Queue.Ask(C, 0.2, Asker(-300., 3), Tuning, Spot);
	TestTrue(TEXT("The queue reaches back past the three of them"), Queue.GetQueueDepth() >= double(Tuning.HoldDistance) + 4. * R);
	// One gives up asking: the others move up
	Queue.Update(false, 8, 0.2 + Tuning.AskLapseSeconds + 1., Tuning);
	TestEqual(TEXT("Nobody asking: nobody queued"), Queue.NumQueued(), 0);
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
	TestFalse(TEXT("A queues at the top"), Lifts->AskToBoard(Id, 1, A, Asker(-300., 1), Spot));
	FVector FirstPlace, FirstInward;
	TestTrue(TEXT("A's place"), Lifts->GetQueuePlace(Id, 1, A, FirstPlace, FirstInward));
	TestTrue(TEXT("Beside is to the left of the way in, as the gantries' (way in -X: left is +Y)"), FMath::IsNearlyEqual(FirstPlace.Y, Spot.Beside, 0.01));
	TestFalse(TEXT("... so does the disabled agent, who came later"), Lifts->AskToBoard(Id, 1, Disabled, Asker(-300., 2, CrowdLift::DisabledPriority), Spot));
	CrowdLift::FView View;
	Lifts->GetView(Id, View);
	TestTrue(TEXT("The view counts the queue, one of them disabled"), View.WaitingAt(1) == 2 && View.DisabledWaitingAt(1) == 1 && View.WaitingAt(0) == 0);
	TestTrue(TEXT("The cabin was called"), Lifts->GetCabin(Id)->HasPending());

	// Where they stand: back from the lobby along the way in, the disabled agent at the front
	FVector Place, Inward;
	TestTrue(TEXT("A's place"), Lifts->GetQueuePlace(Id, 1, A, Place, Inward));
	TestTrue(TEXT("... on the lobby's floor, back from it (away from the door)"), FMath::IsNearlyEqual(Place.Z, 470.) && Place.X > 200. && Inward.Equals(FVector(-1., 0., 0.)));
	FVector FrontPlace;
	TestTrue(TEXT("The disabled agent's place"), Lifts->GetQueuePlace(Id, 1, Disabled, FrontPlace, Inward));
	TestTrue(TEXT("... is nearer the door than A's"), FrontPlace.X < Place.X);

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
	TestTrue(TEXT("Asking again, the disabled agent may go in"), Lifts->AskToBoard(Id, 1, Disabled, Asker(-100., 2, CrowdLift::DisabledPriority), Spot));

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

#endif
