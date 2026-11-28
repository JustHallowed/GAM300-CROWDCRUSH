// Automation tests for an agent following a route's lift leg: what it does next (the pure decision), and the ride the lift subsystem keeps for it by
// agent alone, which is what lets the walk task and the Queue state share it

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdCollisionProcessor.h"
#include "CrowdGroundProcessor.h"
#include "CrowdLaneSettings.h"
#include "CrowdLiftQueue.h"
#include "CrowdLiftRiderTag.h"
#include "CrowdPassingProcessor.h"
#include "CrowdZoneAgentProcessor.h"
#include "MassProcessorDependencySolver.h"
#include "ReplayAgentTrack.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "CrowdLiftRiding.h"
#include "CrowdLiftSubsystem.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"

namespace {
	FCrowdQueueAsk Asker(double Along, uint32 Seed, int32 Priority = 0) {
		FCrowdQueueAsk Ask;
		Ask.Along = Along;
		Ask.PersonalSpace = 30.f;
		Ask.Speed = 100.f;
		Ask.Seed = Seed;
		Ask.Priority = Priority;
		return Ask;
	}

	FCrowdLiftSetup TwoStopLift(int32 Capacity) {
		FCrowdLiftSetup Setup;
		Setup.StopHeightsCm = { 20.f, 470.f };
		Setup.Lobbies = { FVector(200., 0., 20.), FVector(200., 0., 470.) };
		Setup.CabinCentre = FVector(0., 0., 20.);
		Setup.CabinSizeCm = FVector2D(200., 200.);
		Setup.Inward = FVector(-1., 0., 0.);
		Setup.SpeedCmPerSecond = 200.f;
		Setup.Capacity = Capacity;
		return Setup;
	}

	CrowdLift::FLeg LegUp(int32 LiftId) {
		CrowdLift::FLeg Leg;
		Leg.LiftId = LiftId;
		Leg.FromStop = 0;
		Leg.ToStop = 1;
		Leg.Lobby = FVector(200., 0., 20.);
		Leg.Exit = FVector(200., 0., 470.);
		return Leg;
	}
}

// What the walk task does next on a lift leg
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftLegDecision, "CrowdCrush.Lift.LegDecision", CC_TEST_FLAGS)
bool FCrowdCrushLiftLegDecision::RunTest(const FString& Parameters) {
	using namespace CrowdLift;
	FLegFacts Facts;
	TestTrue(TEXT("No ride: it walks its route"), DecideLegStep(Facts) == ELegStep::NotOnALift);
	Facts.bHasRide = true;
	TestTrue(TEXT("A ride, in no queue and not let in: it asks"), DecideLegStep(Facts) == ELegStep::Ask);
	Facts.bQueued = true;
	TestTrue(TEXT("Queued: the Queue state has it"), DecideLegStep(Facts) == ELegStep::Queued);
	Facts.bAdmitted = true;
	TestTrue(TEXT("Let in: it boards, whatever else"), DecideLegStep(Facts) == ELegStep::Board);
	Facts.bIsRider = true;
	TestTrue(TEXT("Aboard: nothing to do but wait"), DecideLegStep(Facts) == ELegStep::Riding);
	FLegFacts Aboard;
	Aboard.bIsRider = true;
	TestTrue(TEXT("Aboard with the ride already forgotten (boarding clears it): still riding"), DecideLegStep(Aboard) == ELegStep::Riding);
	return true;
}

// The ride by agent: asked, queued, let in, boarded; given up; dropped with its lift or its agent
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftLegRides, "CrowdCrush.Lift.LegRides", CC_TEST_FLAGS)
bool FCrowdCrushLiftLegRides::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	UMassEntitySubsystem* Mass = TestWorld.World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts) || !TestNotNull(TEXT("Mass"), Mass)) return false;
	FMassEntityManager& Entities = Mass->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{ FTransformFragment::StaticStruct() });
	const FMassEntityHandle A = Entities.CreateEntity(Archetype), B = Entities.CreateEntity(Archetype), C = Entities.CreateEntity(Archetype);
	const int32 Id = Lifts->AddLift(TwoStopLift(1));
	FCrowdQueueSpot Spot;
	FCrowdPlannedRide Ride;

	TestTrue(TEXT("No ride yet"), Lifts->GetLegStep(A) == CrowdLift::ELegStep::NotOnALift && !Lifts->GetRide(A, Ride));

	// The doors are shut: A queues, and its ride is its own by agent
	TestFalse(TEXT("A queues"), Lifts->AskToBoard(A, LegUp(Id), Asker(-100., 1), Spot));
	TestTrue(TEXT("... with its ride remembered"), Lifts->GetRide(A, Ride) && Ride.LiftId == Id && Ride.FromStop == 0 && Ride.ToStop == 1);
	TestTrue(TEXT("... queued for the lift, the Queue state's"), Lifts->GetLegStep(A) == CrowdLift::ELegStep::Queued && Lifts->IsQueuedForLift(A));
	FVector Place, Inward;
	TestTrue(TEXT("Its place in the queue by agent, back from the lobby (away from the cabin)"), Lifts->GetRideQueuePlace(A, Place, Inward) && Place.X >= 199. && FMath::IsNearlyEqual(Place.Z, 20.));
	TestTrue(TEXT("A queue that hasn't been stuck long is worth waiting in"), Lifts->IsRideQueueWorthWaiting(A, 0.5f));
	TestFalse(TEXT("An agent with no ride has no queue to wait in"), Lifts->IsRideQueueWorthWaiting(B, 0.5f));
	TestFalse(TEXT("... and no place"), Lifts->GetRideQueuePlace(B, Place, Inward));

	// The cabin opens: A is let in and boards (by agent alone)
	for (int32 i{}; i < 100 && !Lifts->GetCabin(Id)->AreDoorsOpen(); ++i) Lifts->Tick(0.1f);
	Lifts->Tick(0.1f);
	TestTrue(TEXT("Let in: it boards next"), Lifts->GetLegStep(A) == CrowdLift::ELegStep::Board && !Lifts->IsQueuedForLift(A));
	TestTrue(TEXT("It boards"), Lifts->BoardPlanned(A, 100.f));
	TestTrue(TEXT("Aboard: riding, and the ride is the rider's now"), Lifts->GetLegStep(A) == CrowdLift::ELegStep::Riding && !Lifts->GetRide(A, Ride));
	TestFalse(TEXT("It can't board twice"), Lifts->BoardPlanned(A, 100.f));

	// B asks while the cabin is full (one place): queued; gives up: out of the queue, no ride
	TestFalse(TEXT("B queues behind a full cabin"), Lifts->AskToBoard(B, LegUp(Id), Asker(-300., 2), Spot));
	TestTrue(TEXT("B is queued"), Lifts->IsQueuedForLift(B));
	Lifts->CancelRide(B);
	TestTrue(TEXT("B gave up: no ride, not queued"), !Lifts->GetRide(B, Ride) && !Lifts->IsQueuedForLift(B) && Lifts->GetLegStep(B) == CrowdLift::ELegStep::NotOnALift);
	Lifts->CancelRide(A);
	TestTrue(TEXT("Cancelling a ride never takes a rider off the lift"), Lifts->IsRider(A));

	// A ride to a stop the lift doesn't have, or from one that isn't there, is refused
	CrowdLift::FLeg Bad = LegUp(Id);
	Bad.FromStop = 5;
	TestFalse(TEXT("No such stop: not queued"), Lifts->AskToBoard(C, Bad, Asker(-100., 3), Spot));
	TestFalse(TEXT("... and no ride remembered"), Lifts->GetRide(C, Ride));

	// A lift removed with a ride asked for: the ride goes with it
	Lifts->AskToBoard(C, LegUp(Id), Asker(-100., 3), Spot);
	TestTrue(TEXT("C asks: a ride"), Lifts->GetRide(C, Ride));
	Lifts->RemoveLift(Id);
	TestTrue(TEXT("The lift is gone: C's ride is too"), !Lifts->GetRide(C, Ride) && Lifts->GetLegStep(C) == CrowdLift::ELegStep::NotOnALift);
	return true;
}

// A boarder put back because the cabin left drops the request for a stop nobody wants, and a stop another rider asked for stays
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftLegEject, "CrowdCrush.Lift.LegEject", CC_TEST_FLAGS)
bool FCrowdCrushLiftLegEject::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	UMassEntitySubsystem* Mass = TestWorld.World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts) || !TestNotNull(TEXT("Mass"), Mass)) return false;
	FMassEntityManager& Entities = Mass->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{ FTransformFragment::StaticStruct() });
	const FMassEntityHandle A = Entities.CreateEntity(Archetype);
	const int32 Id = Lifts->AddLift(TwoStopLift(2));
	FCrowdQueueSpot Spot;
	Lifts->AskToBoard(A, LegUp(Id), Asker(-100., 1), Spot);
	for (int32 i{}; i < 100 && !Lifts->GetCabin(Id)->AreDoorsOpen(); ++i) Lifts->Tick(0.1f);
	Lifts->Tick(0.1f);
	TestTrue(TEXT("A boards"), Lifts->BoardPlanned(A, 100.f));
	TestTrue(TEXT("The cabin was asked for the upper stop"), Lifts->GetCabin(Id)->Requests[1]);
	// Nobody walks it in: the doors close on it and it is put back
	for (int32 i{}; i < 1000 && Lifts->GetCabin(Id)->AreDoorsOpen(); ++i) Lifts->Tick(0.1f);
	FVector Out;
	bool bRelease{ false };
	Lifts->StepRider(A, 0.1f, FVector(150., 0., 20.), Out, bRelease);
	TestTrue(TEXT("Put back and let go"), bRelease && !Lifts->IsRider(A));
	FCrowdPlannedRide Ride;
	TestTrue(TEXT("... with its ride still: standing at its lobby it asks again (a route planned from the lobby would be the lobby to itself)"),
		Lifts->GetRide(A, Ride) && Ride.ToStop == 1 && Lifts->GetLegStep(A) == CrowdLift::ELegStep::Ask);
	TestFalse(TEXT("The upper stop is nobody's now: the cabin no longer has to go there"), Lifts->GetCabin(Id)->Requests[1]);
	return true;
}

// The processors that keep agents on the navmesh, push them apart and move them along belts leave a rider alone (it is none of their business: the
// cabin is not on the navmesh and the lift decides where it stands). Read from each processor's own requirements
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRidersExcluded, "CrowdCrush.Lift.RidersExcluded", CC_TEST_FLAGS)
bool FCrowdCrushLiftRidersExcluded::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UMassEntitySubsystem* Mass = TestWorld.World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Mass"), Mass)) return false;
	FMassEntityManager& Entities = Mass->GetMutableEntityManager();
	const auto Excludes = [&](UMassProcessor* Processor) {
		Processor->CallInitialize(TestWorld.World, Entities.AsShared());
		FMassExecutionRequirements Requirements;
		Processor->ExportRequirements(Requirements);
		return Requirements.RequiredNoneTags.Contains<FCrowdLiftRiderTag>();
	};
	TestTrue(TEXT("The ground processor skips riders"), Excludes(NewObject<UCrowdGroundProcessor>(TestWorld.World)));
	TestTrue(TEXT("The collision processor skips riders"), Excludes(NewObject<UCrowdCollisionProcessor>(TestWorld.World)));
	TestTrue(TEXT("The passing processor skips riders"), Excludes(NewObject<UCrowdPassingProcessor>(TestWorld.World)));
	TestTrue(TEXT("The belt and lane processor skips riders"), Excludes(NewObject<UCrowdZoneAgentProcessor>(TestWorld.World)));
	return true;
}

// A lift's queue: an agent that asked once and waits at its place is not dropped for being quiet, and a queue waiting for a busy cabin isn't stuck
// (the clock is passed in, so this does what the static test world can't)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftLegQueueClock, "CrowdCrush.Lift.LegQueueClock", CC_TEST_FLAGS)
bool FCrowdCrushLiftLegQueueClock::RunTest(const FString& Parameters) {
	FCrowdGateTuning Tuning;
	Tuning.QueueSway = 0.f;
	Tuning.CutChance = 0.f;
	const FMassEntityHandle A(1, 1);
	FCrowdLiftStopQueue Queue;
	FCrowdQueueSpot Spot;
	Queue.Update(false, 8, 0., Tuning);
	TestFalse(TEXT("A queues behind shut doors"), Queue.Ask(A, 0., Asker(-100., 1), Tuning, Spot));
	// Far past the lapse a gantry's agent would have gone: it is still queued (it waits at its place; its own task cancels it when it gives up)
	Queue.Update(false, 8, 30., Tuning);
	TestTrue(TEXT("Thirty seconds later, never asking again, it is still queued"), Queue.IsQueued(A) && Tuning.AskLapseSeconds < 30.f);
	// The queue is stuck for its patience, unless the cabin is busy
	const double Patience{ 10. };
	TestTrue(TEXT("Nothing moved for longer than the patience: stuck"), Queue.IsJammed(30., Patience));
	Queue.NoteCabinBusy(29.);
	TestFalse(TEXT("The cabin was busy a second ago: not stuck"), Queue.IsJammed(30., Patience));
	TestTrue(TEXT("A cabin busy long ago is no excuse (it never comes: out of service)"), Queue.IsJammed(45., Patience));
	// When the doors open it is let in all the same
	Queue.Update(true, 8, 46., Tuning);
	TestTrue(TEXT("The doors open: it is let in"), Queue.IsAdmitted(A));
	return true;
}

// Two ways at once: riders go up and an agent already queued at the top wants down. The cabin, arrived at the top, lets the riders out and takes the
// waiting agent on before it goes back for those below (it is the same trip down)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftLegTwoWay, "CrowdCrush.Lift.LegTwoWay", CC_TEST_FLAGS)
bool FCrowdCrushLiftLegTwoWay::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	UMassEntitySubsystem* Mass = TestWorld.World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts) || !TestNotNull(TEXT("Mass"), Mass)) return false;
	FMassEntityManager& Entities = Mass->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{ FTransformFragment::StaticStruct() });
	const FMassEntityHandle Up = Entities.CreateEntity(Archetype), Down = Entities.CreateEntity(Archetype), Below = Entities.CreateEntity(Archetype);
	const int32 Id = Lifts->AddLift(TwoStopLift(8));
	FCrowdQueueSpot Spot;
	FCrowdQueueAsk Patient{ Asker(-100., 1) };
	Patient.Patience = 0.9f;

	// Up boards at the bottom and rides; Down waits at the top (patient: it lets those leaving out first); Below waits at the bottom for the cabin to come back
	Lifts->AskToBoard(Up, LegUp(Id), Patient, Spot);
	CrowdLift::FLeg LegDown{ LegUp(Id) };
	LegDown.FromStop = 1;
	LegDown.ToStop = 0;
	LegDown.Lobby = FVector(200., 0., 470.);
	LegDown.Exit = FVector(200., 0., 20.);
	for (int32 i{}; i < 100 && !Lifts->IsAdmitted(Id, 0, Up); ++i) Lifts->Tick(0.1f);
	if (!TestTrue(TEXT("Up is let in"), Lifts->BoardPlanned(Up, 200.f))) return false;
	TestFalse(TEXT("Down queues at the top"), Lifts->AskToBoard(Down, LegDown, Patient, Spot));

	FVector UpAt(200., 0., 20.), DownAt(200., 0., 470.), Next;
	bool bRelease{ false }, bDownBoarded{ false }, bUpOut{ false }, bLeftWithout{ false }, bDownDelivered{ false };
	for (int32 i{}; i < 1200 && !bDownDelivered; ++i) {
		Lifts->Tick(0.05f);
		const CrowdLift::FCabin* Cabin = Lifts->GetCabin(Id);
		if (Lifts->IsRider(Up) && Lifts->StepRider(Up, 0.05f, UpAt, Next, bRelease)) {
			UpAt = Next;
			bUpOut |= bRelease;
		}
		// What the walk task does for Down: board once let in, then it is carried
		if (!bDownBoarded && Lifts->GetLegStep(Down) == CrowdLift::ELegStep::Board) bDownBoarded = Lifts->BoardPlanned(Down, 200.f);
		if (Lifts->IsRider(Down) && Lifts->StepRider(Down, 0.05f, DownAt, Next, bRelease)) {
			DownAt = Next;
			bDownDelivered |= bRelease;
		}
		// The cabin shut its doors at the top and set off without Down while it was still waiting there
		if (bUpOut && !bDownBoarded && Cabin->Phase == CrowdLift::EPhase::Travelling) bLeftWithout = true;
	}
	TestTrue(TEXT("Up got out at the top"), bUpOut);
	TestFalse(TEXT("The cabin did not leave the top without the agent waiting there"), bLeftWithout);
	TestTrue(TEXT("Down boarded at the top and was carried down"), bDownBoarded && bDownDelivered);
	return true;
}

// The doors wait for an agent that called the cabin and is on its way: held past the dwell while it comes, and shut again once it has boarded
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftLegApproach, "CrowdCrush.Lift.LegApproach", CC_TEST_FLAGS)
bool FCrowdCrushLiftLegApproach::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	UMassEntitySubsystem* Mass = TestWorld.World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts) || !TestNotNull(TEXT("Mass"), Mass)) return false;
	FMassEntityManager& Entities = Mass->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{ FTransformFragment::StaticStruct() });
	const FMassEntityHandle Coming = Entities.CreateEntity(Archetype);
	const int32 Id = Lifts->AddLift(TwoStopLift(4));
	const FCrowdLiftTuning& Tuning = UCrowdLaneSettings::Get().Lift;

	// Called from the top by an agent still on its way: the cabin comes up, opens and waits past its dwell
	TestTrue(TEXT("It calls the cabin from the top"), Lifts->PreCall(Coming, Id, 1, true));
	for (int32 i{}; i < 400 && !(Lifts->GetCabin(Id)->AreDoorsOpen() && Lifts->GetCabin(Id)->Stop == 1); ++i) Lifts->Tick(0.05f);
	TestTrue(TEXT("The cabin is at the top with its doors open"), Lifts->GetCabin(Id)->AreDoorsOpen() && Lifts->GetCabin(Id)->Stop == 1);
	const float Wait{ Tuning.MinDwellSeconds + 1.5f };
	for (float Seconds{}; Seconds < Wait; Seconds += 0.05f) Lifts->Tick(0.05f);
	TestTrue(TEXT("Past the dwell the doors are still open: it waits for the agent on its way"), Lifts->GetCabin(Id)->AreDoorsOpen());

	// It arrives and asks: let in at once, boards, and the doors shut and the cabin goes
	FCrowdQueueSpot Spot;
	CrowdLift::FLeg Leg{ LegUp(Id) };
	Leg.FromStop = 1;
	Leg.ToStop = 0;
	Leg.Lobby = FVector(200., 0., 470.);
	Leg.Exit = FVector(200., 0., 20.);
	Lifts->AskToBoard(Coming, Leg, Asker(-100., 1), Spot);
	Lifts->Tick(0.05f);
	TestTrue(TEXT("It is let in"), Lifts->BoardPlanned(Coming, 200.f) || Lifts->IsRider(Coming));
	FVector At(200., 0., 470.), Next;
	bool bRelease{ false }, bLeft{ false };
	for (int32 i{}; i < 600 && !bLeft; ++i) {
		Lifts->Tick(0.05f);
		if (Lifts->IsRider(Coming)) { Lifts->StepRider(Coming, 0.05f, At, Next, bRelease); At = Next; }
		bLeft = Lifts->GetCabin(Id)->Phase == CrowdLift::EPhase::Travelling;
	}
	TestTrue(TEXT("Once aboard, the doors shut and the cabin sets off with it"), bLeft && Lifts->IsRider(Coming));

	// An agent that called and was never seen again is forgotten when it is gone: the doors don't wait for ever
	const FMassEntityHandle Gone = Entities.CreateEntity(Archetype);
	const int32 Other = Lifts->AddLift(TwoStopLift(4));
	Lifts->PreCall(Gone, Other, 1, true);
	Entities.DestroyEntity(Gone);
	for (int32 i{}; i < 400 && !(Lifts->GetCabin(Other)->AreDoorsOpen() && Lifts->GetCabin(Other)->Stop == 1); ++i) Lifts->Tick(0.05f);
	for (float Seconds{}; Seconds < Tuning.MinDwellSeconds + 4.f; Seconds += 0.05f) Lifts->Tick(0.05f);
	TestFalse(TEXT("The agent is gone: the doors shut after the dwell"), Lifts->GetCabin(Other)->AreDoorsOpen() && Lifts->GetCabin(Other)->Stop == 1);
	return true;
}

// Where those waiting for the lift stand: the floor round the door, nearest first, outside the lane those getting out use
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftWaitingSpots, "CrowdCrush.Lift.WaitingSpots", CC_TEST_FLAGS)
bool FCrowdCrushLiftWaitingSpots::RunTest(const FString& Parameters) {
	// A lobby at x = 200 with the way into the cabin towards -X: out from it is +X (U), to its left +Y (V). A 2 m doorway
	const FVector Lobby(200., 0., 20.), Inward(-1., 0., 0.);
	const double Half{ 100. }, LaneLength{ 300. }, Margin{ 30. }, Step{ 70. }, Reach{ 900. };
	const auto U = [&](const FVector& P) { return P.X - Lobby.X; };
	const auto V = [&](const FVector& P) { return P.Y - Lobby.Y; };
	const auto InLane = [&](const FVector& P) { return U(P) < LaneLength && FMath::Abs(V(P)) < Half + Margin; };
	TArray<FVector> Spots;

	// Open floor: the nearest two stand side by side at the lobby's row, none in the lane, nearest first
	CrowdLift::MakeWaitingSpots(Lobby, Inward, Half, LaneLength, Margin, Step, Reach, 40, [](const FVector&) { return true; }, Spots);
	TestEqual(TEXT("As many as asked for"), Spots.Num(), 40);
	if (Spots.Num() >= 4) {
		TestTrue(TEXT("The first two stand side by side, level with the lobby, outside the doorway"), FMath::IsNearlyEqual(U(Spots[0]), 0.) && FMath::IsNearlyEqual(U(Spots[1]), 0.)
			&& V(Spots[0]) * V(Spots[1]) < 0. && FMath::Abs(V(Spots[0])) > Half);
		bool bClear{ true }, bNearestFirst{ true };
		for (int32 i{}; i < Spots.Num(); ++i) {
			bClear &= !InLane(Spots[i]);
			if (i > 0) bNearestFirst &= FVector::Dist2D(Spots[i], Lobby) >= FVector::Dist2D(Spots[i - 1], Lobby) - 1.;
		}
		TestTrue(TEXT("None stands in the lane out of the door"), bClear);
		TestTrue(TEXT("Nearest the lobby first"), bNearestFirst);
	}

	// Floor on one side only (a wall on the other): they all stand on that side
	CrowdLift::MakeWaitingSpots(Lobby, Inward, Half, LaneLength, Margin, Step, Reach, 20, [&](const FVector& P) { return V(P) > 0.; }, Spots);
	bool bOneSide{ !Spots.IsEmpty() };
	for (const FVector& P : Spots) bOneSide &= V(P) > 0. && !InLane(P);
	TestTrue(TEXT("Floor on one side only: all stand there"), bOneSide);

	// A strip of floor along the lobby (the platform above is solid beneath: floor 30 to 150 cm out from the lobby only): the strip beside the doorway is used
	CrowdLift::MakeWaitingSpots(Lobby, Inward, Half, LaneLength, Margin, Step, Reach, 20, [&](const FVector& P) { return U(P) >= 0. && U(P) <= 150.; }, Spots);
	bool bStrip{ !Spots.IsEmpty() };
	for (const FVector& P : Spots) bStrip &= U(P) >= 0. && U(P) <= 150. && !InLane(P);
	TestTrue(TEXT("A strip of floor: the spots are in the strip, outside the lane"), bStrip);

	// No floor at all: none
	CrowdLift::MakeWaitingSpots(Lobby, Inward, Half, LaneLength, Margin, Step, Reach, 20, [](const FVector&) { return false; }, Spots);
	TestEqual(TEXT("No floor: no spots"), Spots.Num(), 0);
	return true;
}

// The replay: an agent in a cabin is recorded as getting out where it was going, saved in a version 6 file, and older files load without it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftReplayState, "CrowdCrush.Lift.ReplayState", CC_TEST_FLAGS)
bool FCrowdCrushLiftReplayState::RunTest(const FString& Parameters) {
	FReplayAgentState Aboard;
	Aboard.Time = 3.0;
	Aboard.StepIndex = 2;
	Aboard.bAboardLift = true;
	Aboard.LiftExit = FVector3f(200.f, 10.f, 470.f);
	FReplayAgentState Walking = Aboard;
	Walking.bAboardLift = false;
	TestFalse(TEXT("Aboard is a different state from walking (it is recorded when it changes)"), Aboard.IsSameAs(Walking));
	FReplayAgentState Moved = Aboard;
	Moved.LiftExit = FVector3f(900.f, 10.f, 470.f);
	TestFalse(TEXT("Aboard for another stop is a different state"), Aboard.IsSameAs(Moved));
	TestTrue(TEXT("The same ride is the same state"), Aboard.IsSameAs(FReplayAgentState(Aboard)));

	// Saved and loaded at the current version
	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes);
		FReplayAgentState::Serialize(Writer, Aboard, FReplayAgentTrack::Version);
		FReplayAgentState::Serialize(Writer, Walking, FReplayAgentTrack::Version);
	}
	FMemoryReader Reader(Bytes);
	FReplayAgentState LoadedAboard, LoadedWalking;
	FReplayAgentState::Serialize(Reader, LoadedAboard, FReplayAgentTrack::Version);
	FReplayAgentState::Serialize(Reader, LoadedWalking, FReplayAgentTrack::Version);
	TestTrue(TEXT("An agent aboard loads aboard, with where it gets out"), LoadedAboard.bAboardLift && LoadedAboard.LiftExit.Equals(Aboard.LiftExit, 0.01f) && LoadedAboard.StepIndex == 2);
	TestTrue(TEXT("An agent walking loads walking"), !LoadedWalking.bAboardLift);
	TestTrue(TEXT("The whole stream was read"), Reader.AtEnd());

	// A file from before lifts (version 5) has no such flag, and none is read
	TArray<uint8> OldBytes;
	{
		FMemoryWriter Writer(OldBytes);
		FReplayAgentState Old = Walking;
		FReplayAgentState::Serialize(Writer, Old, 5);
	}
	FMemoryReader OldReader(OldBytes);
	FReplayAgentState LoadedOld;
	FReplayAgentState::Serialize(OldReader, LoadedOld, 5);
	TestTrue(TEXT("A version 5 file loads, nobody aboard"), !LoadedOld.bAboardLift && OldReader.AtEnd());
	return true;
}

#endif
