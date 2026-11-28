// Automation tests for riding a lift: where each rider stands, the stages of a ride, the subsystem that keeps the riders, and the Mass processor
// that moves the agents on real entities

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdAgentFragment.h"
#include "CrowdGroundFragment.h"
#include "CrowdLaneSettings.h"
#include "CrowdLiftRiderProcessor.h"
#include "CrowdLiftRiderTag.h"
#include "CrowdLiftRiding.h"
#include "CrowdLiftSubsystem.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"

namespace {
	constexpr float CabinMargin{ 30.f };

	FCrowdQueueAsk RidingAsker(double Along, uint32 Seed, int32 Priority = 0) {
		FCrowdQueueAsk Ask;
		Ask.Along = Along;
		Ask.PersonalSpace = 30.f;
		Ask.Speed = 100.f;
		Ask.Seed = Seed;
		Ask.Priority = Priority;
		return Ask;
	}

	// A two-stop lift at x = 0 (the cabin there, 200 cm square, the door towards +X), lobbies 200 cm in front of it
	FCrowdLiftSetup RidingTwoStopLift(int32 Capacity) {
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

	// How many entities carry the rider tag
	int32 CountTagged(FMassEntityManager& Entities) {
		FMassEntityQuery Query;
		Query.Initialize(Entities.AsShared());
		Query.AddTagRequirement<FCrowdLiftRiderTag>(EMassFragmentPresence::All);
		int32 Count{ 0 };
		FMassExecutionContext Context = Entities.CreateExecutionContext(0.f);
		Query.ForEachEntityChunk(Context, [&Count](FMassExecutionContext& Chunk) { Count += Chunk.GetNumEntities(); });
		return Count;
	}
}

// Where riders stand: distinct places inside the cabin, the back first
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRidingSlots, "CrowdCrush.Lift.RidingSlots", CC_TEST_FLAGS)
bool FCrowdCrushLiftRidingSlots::RunTest(const FString& Parameters) {
	const FVector2D Size(240., 180.);
	for (const int32 Capacity : { 1, 2, 5, 8, 14 }) {
		TArray<FVector2D> Places;
		bool bInside{ true };
		for (int32 Slot{}; Slot < Capacity; ++Slot) {
			const FVector2D Place{ CrowdLift::SlotOffset(Slot, Capacity, Size, CabinMargin) };
			Places.Add(Place);
			bInside &= FMath::Abs(Place.X) <= Size.X * 0.5 - CabinMargin + 0.01 && FMath::Abs(Place.Y) <= Size.Y * 0.5 - CabinMargin + 0.01;
		}
		bool bDistinct{ true };
		for (int32 A{}; A < Capacity; ++A) {
			for (int32 B{ A + 1 }; B < Capacity; ++B) bDistinct &= !Places[A].Equals(Places[B], 1.);
		}
		TestTrue(*FString::Printf(TEXT("%d places: inside the cabin"), Capacity), bInside);
		TestTrue(*FString::Printf(TEXT("%d places: no two the same"), Capacity), bDistinct);
		if (Capacity > 2) TestTrue(*FString::Printf(TEXT("%d places: the first is at the back, the last nearer the door"), Capacity), Places[0].X < Places.Last().X);
	}
	const FVector2D First{ CrowdLift::SlotOffset(0, 4, Size, CabinMargin) };
	TestTrue(TEXT("A place past the capacity wraps round"), CrowdLift::SlotOffset(4, 4, Size, CabinMargin).Equals(First, 0.01));
	return true;
}

// The cabin fills from the end far from the door a rider comes in by, whichever door that is
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftChooseSlot, "CrowdCrush.Lift.ChooseSlot", CC_TEST_FLAGS)
bool FCrowdCrushLiftChooseSlot::RunTest(const FString& Parameters) {
	const FVector2D Size(240., 180.);
	const int32 Capacity{ 8 };
	for (const bool bRear : { false, true }) {
		TSet<int32> Taken;
		double Previous{ -DBL_MAX };
		bool bFarFirst{ true };
		for (int32 Count{}; Count < Capacity; ++Count) {
			const int32 Slot{ CrowdLift::ChooseSlot(Taken, Capacity, Size, CabinMargin, bRear) };
			TestTrue(TEXT("A free place is found"), Slot != INDEX_NONE && !Taken.Contains(Slot));
			if (Slot == INDEX_NONE) return false;
			const double X{ CrowdLift::SlotOffset(Slot, Capacity, Size, CabinMargin).X };
			// Each one takes a place no nearer the door than the one before
			const double Depth{ bRear ? X : -X };
			bFarFirst &= Count == 0 || Depth <= Previous + 1.;
			Previous = Depth;
			Taken.Add(Slot);
		}
		TestTrue(bRear ? TEXT("From the back door: fills from the front") : TEXT("From the front door: fills from the back"), bFarFirst);
		TestEqual(TEXT("A full cabin has no place left"), CrowdLift::ChooseSlot(Taken, Capacity, Size, CabinMargin, bRear), int32(INDEX_NONE));
	}
	return true;
}

// A rider let in from a spot beside the door goes in by the lobby, not diagonally across the cabin's side
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRidingByTheDoor, "CrowdCrush.Lift.RidingByTheDoor", CC_TEST_FLAGS)
bool FCrowdCrushLiftRidingByTheDoor::RunTest(const FString& Parameters) {
	CrowdLift::FRider Rider;
	Rider.Speed = 100.f;
	CrowdLift::FRiderContext Context;
	// The cabin's front door at x = 100, its place just inside against the side wall, the lobby 100 cm in front of the door, the rider 300 cm to the side of it
	Context.Slot = FVector(0., 80., 20.);
	Context.Entry = FVector(200., 0., 20.);
	Context.CabinHeightCm = 20.f;
	Context.bDoorsOpenAtFrom = true;
	FVector Location{ 200., 300., 20. };
	bool bCrossedSide{ false };
	bool bReachedDoorLineFirst{ true }, bAtLobby{ false };
	for (int32 i{}; i < 300 && Rider.Phase == CrowdLift::ERiderPhase::Boarding; ++i) {
		const CrowdLift::FRiderStep Step{ CrowdLift::StepRider(Rider, Location, Context, 0.05f, 5.f) };
		Location = Step.Location;
		// Inside the cabin's footprint (x < 100) beside the doorway: through the side
		bCrossedSide |= Location.X < 100. && FMath::Abs(Location.Y) > 100.;
		// It only passes the door line (x = 100) after it has been at the lobby
		bAtLobby |= FVector::Dist2D(Location, Context.Entry) <= 12.;
		bReachedDoorLineFirst &= Location.X >= 100. || bAtLobby;
	}
	TestTrue(TEXT("It goes in by the lobby: it was there before it passed the door line"), bReachedDoorLineFirst);
	TestTrue(TEXT("It arrives in its place"), Rider.Phase == CrowdLift::ERiderPhase::Riding);
	TestFalse(TEXT("It never cuts through the cabin's side"), bCrossedSide);
	return true;
}

// The rules of leaving and of letting in, with explicit numbers
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftLeaveRules, "CrowdCrush.Lift.LeaveRules", CC_TEST_FLAGS)
bool FCrowdCrushLiftLeaveRules::RunTest(const FString& Parameters) {
	// One at a time: nobody ahead, and a gap after the last one started
	TestTrue(TEXT("The first, doors just open, goes at once"), CrowdLift::CanLeaveNow(0, 0.f, CrowdLift::NeverDeparted, 1.f));
	TestFalse(TEXT("One ahead still aboard waits"), CrowdLift::CanLeaveNow(1, 5.f, CrowdLift::NeverDeparted, 1.f));
	TestFalse(TEXT("Nobody ahead but the last started less than a gap ago: waits"), CrowdLift::CanLeaveNow(0, 3.5f, 3.f, 1.f));
	TestTrue(TEXT("A gap after the last, nobody ahead: goes"), CrowdLift::CanLeaveNow(0, 4.f, 3.f, 1.f));
	// A big cabin shortens the gap so all are out inside the doors' budget
	TestEqual(TEXT("A small cabin keeps the gap"), CrowdLift::LeaveGapSeconds(1.f, 8, 20.f), 1.f);
	TestTrue(TEXT("A cabin of 40 gets a gap that fits 40 leavers in the budget"), CrowdLift::LeaveGapSeconds(1.f, 40, 20.f) * 40.f <= 20.01f);
	// The window for letting in: from the last rider out, and not past the hard stop
	TestTrue(TEXT("Nobody left yet, early in the opening: admitting"), CrowdLift::IsAdmitting(1.f, 0.f, 6.f, 18.f));
	TestFalse(TEXT("Nobody left, window over: not"), CrowdLift::IsAdmitting(6.5f, 0.f, 6.f, 18.f));
	TestTrue(TEXT("The last rider left at 8 s: the window runs on from there"), CrowdLift::IsAdmitting(10.f, 8.f, 6.f, 18.f));
	TestFalse(TEXT("But not past the hard stop"), CrowdLift::IsAdmitting(18.5f, 17.f, 6.f, 18.f));
	// Riders waiting their turn, walking out, or walking in hold the doors; one riding on to another stop doesn't
	CrowdLift::FRider Rider;
	Rider.FromStop = 0;
	Rider.ToStop = 1;
	Rider.Phase = CrowdLift::ERiderPhase::Riding;
	TestTrue(TEXT("Riding, the cabin at its stop: holds the doors"), CrowdLift::HoldsDoors(Rider, 1));
	TestFalse(TEXT("Riding, the cabin at another stop: doesn't"), CrowdLift::HoldsDoors(Rider, 0));
	Rider.Phase = CrowdLift::ERiderPhase::Boarding;
	TestTrue(TEXT("Boarding at its first stop: holds them"), CrowdLift::HoldsDoors(Rider, 0));
	TestFalse(TEXT("Boarding, the cabin elsewhere: doesn't"), CrowdLift::HoldsDoors(Rider, 1));
	return true;
}

// The three stages of a ride, with explicit positions
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRidingSteps, "CrowdCrush.Lift.RidingSteps", CC_TEST_FLAGS)
bool FCrowdCrushLiftRidingSteps::RunTest(const FString& Parameters) {
	CrowdLift::FRider Rider;
	Rider.Speed = 100.f;
	CrowdLift::FRiderContext Context;
	Context.Slot = FVector(-50., 20., 20.);
	Context.Exit = FVector(200., 0., 470.);
	Context.Entry = FVector(200., 0., 20.);
	Context.CabinHeightCm = 20.f;
	Context.bDoorsOpenAtFrom = true;
	const float Reach{ 5.f };

	// Boarding: walks to its place at its speed, then rides
	FVector Location{ 200., 0., 20. };
	CrowdLift::FRiderStep Step{ CrowdLift::StepRider(Rider, Location, Context, 1.f, Reach) };
	TestTrue(TEXT("A second at 100 cm/s: 100 cm nearer its place, not there"), FMath::IsNearlyEqual(Step.Location.X, 100., 0.5) && Rider.Phase == CrowdLift::ERiderPhase::Boarding && !Step.bRelease);
	for (int32 i{}; i < 10 && Rider.Phase == CrowdLift::ERiderPhase::Boarding; ++i) {
		Location = Step.Location;
		Step = CrowdLift::StepRider(Rider, Location, Context, 1.f, Reach);
	}
	TestTrue(TEXT("It arrives and rides, exactly in its place"), Rider.Phase == CrowdLift::ERiderPhase::Riding && Step.Location.Equals(Context.Slot, 0.01));

	// Riding: moves with the cabin, whatever it does
	Context.bDoorsOpenAtFrom = false;
	Context.Slot = FVector(-50., 20., 240.);
	Step = CrowdLift::StepRider(Rider, Step.Location, Context, 0.1f, Reach);
	TestTrue(TEXT("The cabin rose: so does the rider, still riding"), Step.Location.Equals(Context.Slot, 0.01) && Rider.Phase == CrowdLift::ERiderPhase::Riding && !Step.bRelease);

	// The doors open at its stop: it walks out and is let go at the lobby
	Context.bDoorsOpenAtTo = true;
	Context.Slot = FVector(-50., 20., 470.);
	Step = CrowdLift::StepRider(Rider, Step.Location, Context, 0.1f, Reach);
	TestTrue(TEXT("The doors open at its stop: it alights"), Rider.Phase == CrowdLift::ERiderPhase::Alighting && !Step.bRelease);
	for (int32 i{}; i < 10 && !Step.bRelease; ++i) Step = CrowdLift::StepRider(Rider, Step.Location, Context, 1.f, Reach);
	TestTrue(TEXT("... and is let go at the lobby, on its floor"), Step.bRelease && Step.Location.Equals(Context.Exit, 0.01));

	// Boarding when the cabin has left: back at its lobby, let go
	CrowdLift::FRider Late;
	Late.Speed = 100.f;
	CrowdLift::FRiderContext Gone;
	Gone.Entry = FVector(200., 0., 20.);
	Gone.Slot = FVector(-50., 0., 470.);
	Gone.bDoorsOpenAtFrom = false;
	const CrowdLift::FRiderStep Back{ CrowdLift::StepRider(Late, FVector(150., 0., 20.), Gone, 0.1f, Reach) };
	TestTrue(TEXT("The cabin left without it: back at its lobby and let go"), Back.bRelease && Back.Location.Equals(Gone.Entry, 0.01));
	return true;
}

// In through the doorway, and out one at a time
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRidingDoorway, "CrowdCrush.Lift.RidingDoorway", CC_TEST_FLAGS)
bool FCrowdCrushLiftRidingDoorway::RunTest(const FString& Parameters) {
	CrowdLift::FRiderContext Context;
	Context.Slot = FVector(-50., 0., 20.);
	Context.Entry = FVector(200., 0., 20.);
	Context.Exit = FVector(200., 0., 470.);
	Context.CabinHeightCm = 20.f;
	Context.bDoorsOpenAtFrom = true;
	// Let in from beside the doorway, off to the side and a few metres out: it goes to the lobby first, not straight across the cabin's side wall
	CrowdLift::FRider Rider;
	Rider.Speed = 100.f;
	FVector Location(400., 300., 20.);
	for (int32 i{}; i < 4; ++i) {
		const CrowdLift::FRiderStep Step{ CrowdLift::StepRider(Rider, Location, Context, 0.5f, 5.f) };
		Location = Step.Location;
		TestTrue(*FString::Printf(TEXT("Step %d: still outside the cabin, heading for the lobby (x %.0f)"), i, Location.X), Location.X > 150. && Rider.Phase == CrowdLift::ERiderPhase::Boarding);
	}
	for (int32 i{}; i < 40 && Rider.Phase == CrowdLift::ERiderPhase::Boarding; ++i) Location = CrowdLift::StepRider(Rider, Location, Context, 0.5f, 5.f).Location;
	TestTrue(TEXT("It came in through the door to its place"), Rider.Phase == CrowdLift::ERiderPhase::Riding && Location.Equals(Context.Slot, 0.01));

	// Out one at a time: with the doors open and its turn not come, it stays; its turn come, it walks out
	Context.bDoorsOpenAtTo = true;
	Context.bMayLeave = false;
	Context.Slot = FVector(-50., 0., 470.);
	Location = Context.Slot;
	CrowdLift::StepRider(Rider, Location, Context, 0.1f, 5.f);
	TestTrue(TEXT("Doors open but not its turn: it stays in its place"), Rider.Phase == CrowdLift::ERiderPhase::Riding);
	Context.bMayLeave = true;
	CrowdLift::StepRider(Rider, Location, Context, 0.1f, 5.f);
	TestTrue(TEXT("Its turn: it starts out"), Rider.Phase == CrowdLift::ERiderPhase::Alighting);
	return true;
}

// The leavers' order in the lift: the one nearest the door goes first, the others a stagger apart
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRidingOneAtATime, "CrowdCrush.Lift.RidingOneAtATime", CC_TEST_FLAGS)
bool FCrowdCrushLiftRidingOneAtATime::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	UMassEntitySubsystem* Mass = TestWorld.World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts) || !TestNotNull(TEXT("Mass"), Mass)) return false;
	FMassEntityManager& Entities = Mass->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{ FTransformFragment::StaticStruct() });
	const FCrowdLiftTuning& Tuning = UCrowdLaneSettings::Get().Lift;
	const int32 Id = Lifts->AddLift(RidingTwoStopLift(8));
	// Four ride up; they stand in the cabin's places in the order they boarded (the first at the back), the fourth nearest the door
	TArray<FMassEntityHandle> Riders;
	FCrowdQueueSpot Spot;
	for (int32 i{}; i < 4; ++i) {
		Riders.Add(Entities.CreateEntity(Archetype));
		Lifts->AskToBoard(Id, 0, Riders[i], RidingAsker(-100. - 200. * i, uint32(i + 1)), Spot);
	}
	for (int32 i{}; i < 100 && !Lifts->IsAdmitted(Id, 0, Riders[3]); ++i) Lifts->Tick(0.1f);
	for (const FMassEntityHandle Rider : Riders) {
		if (!TestTrue(TEXT("Boards"), Lifts->Board(Rider, Id, 0, 1, 400.f))) return false;
	}
	TArray<FVector> At;
	for (int32 i{}; i < 4; ++i) At.Add(FVector(200., 0., 20.));
	// Until the cabin is up there with its doors open, then a little: the nearest the door (the last to board) is the first away
	int32 FirstOut{ INDEX_NONE };
	double OutAt[4] = { -1., -1., -1., -1. };
	double Opened{ -1. };
	double Clock{ 0. };
	for (int32 Step{}; Step < 2400 && (FirstOut == INDEX_NONE || OutAt[0] < 0. || OutAt[1] < 0. || OutAt[2] < 0. || OutAt[3] < 0.); ++Step) {
		Lifts->Tick(0.05f);
		Clock += 0.05;
		const CrowdLift::FCabin* Cabin = Lifts->GetCabin(Id);
		if (Opened < 0. && Cabin->AreDoorsOpen() && Cabin->Stop == 1) Opened = Clock;
		for (int32 i{}; i < 4; ++i) {
			if (!Lifts->IsRider(Riders[i])) continue;
			FVector Next;
			bool bRelease{ false };
			Lifts->StepRider(Riders[i], 0.05f, At[i], Next, bRelease);
			// It has set off once it has moved from where it stood in the cabin
			if (Opened >= 0. && OutAt[i] < 0. && FVector::Dist2D(Next, At[i]) > 1. && Lifts->GetCabin(Id)->Stop == 1 && Clock >= Opened) OutAt[i] = Clock - Opened;
			At[i] = Next;
		}
	}
	if (!TestTrue(TEXT("The cabin got there and all four set off"), Opened >= 0. && OutAt[0] >= 0. && OutAt[1] >= 0. && OutAt[2] >= 0. && OutAt[3] >= 0.)) return false;
	TestTrue(*FString::Printf(TEXT("The one nearest the door is out first (%.2f s after the doors were open)"), OutAt[3]), OutAt[3] <= OutAt[0] && OutAt[3] <= OutAt[1] && OutAt[3] <= OutAt[2]);
	TestTrue(*FString::Printf(TEXT("The one at the back is last, a stagger or more after the first (%.2f against %.2f)"), OutAt[0], OutAt[3]), OutAt[0] >= OutAt[3] + double(Tuning.LeaveStaggerSeconds) * 0.9);
	return true;
}

// The subsystem: only one let in boards, the cabin takes as many as it holds, the doors wait for those walking in, it carries them up and they walk out
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRidingSubsystem, "CrowdCrush.Lift.RidingSubsystem", CC_TEST_FLAGS)
bool FCrowdCrushLiftRidingSubsystem::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	UMassEntitySubsystem* Mass = TestWorld.World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts) || !TestNotNull(TEXT("Mass"), Mass)) return false;
	FMassEntityManager& Entities = Mass->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{ FTransformFragment::StaticStruct() });
	const FMassEntityHandle A = Entities.CreateEntity(Archetype), B = Entities.CreateEntity(Archetype);
	const int32 Id = Lifts->AddLift(RidingTwoStopLift(1));
	FCrowdQueueSpot Spot;

	// Not let in: it can't board
	TestFalse(TEXT("A isn't let in yet: it can't board"), Lifts->Board(A, Id, 0, 1, 100.f));
	Lifts->AskToBoard(Id, 0, A, RidingAsker(-100., 1), Spot);
	Lifts->AskToBoard(Id, 0, B, RidingAsker(-300., 2), Spot);
	for (int32 i{}; i < 100 && !Lifts->GetCabin(Id)->AreDoorsOpen(); ++i) Lifts->Tick(0.1f);
	Lifts->Tick(0.1f);
	TestTrue(TEXT("The doors are open and A (in turn) is let in, B waits (one place)"), Lifts->IsAdmitted(Id, 0, A) && !Lifts->IsAdmitted(Id, 0, B));
	TestFalse(TEXT("B can't board: it wasn't let in"), Lifts->Board(B, Id, 0, 1, 100.f));
	TestFalse(TEXT("Not to the stop it is at"), Lifts->Board(A, Id, 0, 0, 100.f));
	TestTrue(TEXT("A boards"), Lifts->Board(A, Id, 0, 1, 100.f));
	TestTrue(TEXT("... aboard, and counted"), Lifts->IsRider(A) && Lifts->GetNumAboard(Id) == 1 && !Lifts->IsAdmitted(Id, 0, A));
	CrowdLift::FView View;
	Lifts->GetView(Id, View);
	TestEqual(TEXT("The cost model's view counts it as a rider"), View.Riders, 1);
	TArray<FMassEntityHandle> Tagged;
	Lifts->TakePendingRiders(Tagged);
	TestTrue(TEXT("It is to be tagged as a rider"), Tagged.Num() == 1 && Tagged[0] == A);

	// B, still queued, is not let in while the cabin is full, however long the doors are open
	for (int32 i{}; i < 20; ++i) {
		Lifts->AskToBoard(Id, 0, B, RidingAsker(-300., 2), Spot);
		Lifts->Tick(0.1f);
	}
	TestFalse(TEXT("The cabin is full: B is not let in"), Lifts->IsAdmitted(Id, 0, B));

	// The ride: A walks in (the doors wait for it), the cabin takes it up, it walks out at the lobby
	FVector Location(200., 0., 20.);
	bool bRelease{ false };
	bool bWasRiding{ false }, bRodeUp{ false };
	for (int32 i{}; i < 800 && !bRelease; ++i) {
		Lifts->AskToBoard(Id, 0, B, RidingAsker(-300., 2), Spot);
		Lifts->Tick(0.1f);
		FVector Next;
		if (!Lifts->StepRider(A, 0.1f, Location, Next, bRelease)) break;
		Location = Next;
		const CrowdLift::FCabin* Cabin = Lifts->GetCabin(Id);
		if (Lifts->IsRider(A) && Cabin->Phase == CrowdLift::EPhase::Travelling && FVector::Dist2D(Location, FVector(0., 0., 0.)) < 100.) {
			bWasRiding = true;
			bRodeUp |= FMath::IsNearlyEqual(Location.Z, Cabin->HeightCm, 0.5) && Location.Z > 100.;
		}
	}
	TestTrue(TEXT("A was carried inside the cabin as it travelled, at its height"), bWasRiding && bRodeUp);
	TestTrue(TEXT("A is let go at the upper lobby, on its floor"), bRelease && Location.Equals(FVector(200., 0., 470.), 1.));
	TestFalse(TEXT("... no longer a rider"), Lifts->IsRider(A));
	TestEqual(TEXT("... and the cabin is empty again"), Lifts->GetNumAboard(Id), 0);

	return true;
}

// Edges: two riders stand apart, the cabin leaves without a boarder, a lift removed or edited with riders aboard lets them go, a rider whose agent is
// gone gives its place back
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRidingEdges, "CrowdCrush.Lift.RidingEdges", CC_TEST_FLAGS)
bool FCrowdCrushLiftRidingEdges::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	UMassEntitySubsystem* Mass = TestWorld.World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts) || !TestNotNull(TEXT("Mass"), Mass)) return false;
	FMassEntityManager& Entities = Mass->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{ FTransformFragment::StaticStruct() });
	const FCrowdLiftSetup Setup = RidingTwoStopLift(2);
	FCrowdQueueSpot Spot;

	// A lift with the doors open at the bottom and the given agents let in (the first asking is nearest the door)
	const auto Ready = [&](const TArray<FMassEntityHandle>& Agents) {
		const int32 Id = Lifts->AddLift(Setup);
		for (int32 i{}; i < Agents.Num(); ++i) Lifts->AskToBoard(Id, 0, Agents[i], RidingAsker(-100. - 200. * i, uint32(i + 1)), Spot);
		for (int32 i{}; i < 100 && !Lifts->GetCabin(Id)->AreDoorsOpen(); ++i) Lifts->Tick(0.1f);
		Lifts->Tick(0.1f);
		return Id;
	};

	// Two riders: both let in, both aboard, standing apart once in their places
	{
		const FMassEntityHandle A = Entities.CreateEntity(Archetype), B = Entities.CreateEntity(Archetype);
		const int32 Id = Ready({ A, B });
		TestTrue(TEXT("Both boarded"), Lifts->Board(A, Id, 0, 1, 200.f) && Lifts->Board(B, Id, 0, 1, 200.f) && Lifts->GetNumAboard(Id) == 2);
		FVector At(200., 0., 20.), Bt(200., 0., 20.), Next;
		bool bRelease{ false };
		for (int32 i{}; i < 40; ++i) {
			Lifts->Tick(0.1f);
			Lifts->StepRider(A, 0.1f, At, Next, bRelease);
			At = Next;
			Lifts->StepRider(B, 0.1f, Bt, Next, bRelease);
			Bt = Next;
			if (Lifts->GetCabin(Id)->Phase == CrowdLift::EPhase::Travelling) break;
		}
		TestTrue(TEXT("Two riders in the cabin stand in different places"), FVector::Dist2D(At, Bt) > 20.);
		// Let go where they stand when the lift is edited (other floors: the cabin starts again)
		FCrowdLiftSetup Other = Setup;
		Other.StopHeightsCm = { 20.f, 470.f, 920.f };
		Other.Lobbies.Add(FVector(200., 0., 920.));
		Lifts->UpdateLift(Id, Other);
		TestTrue(TEXT("The lift's stops were edited: its riders are let go"), !Lifts->IsRider(A) && !Lifts->IsRider(B) && Lifts->GetNumAboard(Id) == 0);
		TArray<FMassEntityHandle> Released;
		Lifts->TakePendingReleases(Released);
		TestTrue(TEXT("... and listed to be untagged"), Released.Contains(A) && Released.Contains(B));
		Lifts->RemoveLift(Id);
	}

	// The cabin leaves without a boarder (nobody walks it in): put back at its lobby and let go
	{
		const FMassEntityHandle A = Entities.CreateEntity(Archetype);
		const int32 Id = Ready({ A });
		TestTrue(TEXT("A boards"), Lifts->Board(A, Id, 0, 1, 100.f));
		for (int32 i{}; i < 1000 && Lifts->GetCabin(Id)->AreDoorsOpen(); ++i) Lifts->Tick(0.1f);
		TestFalse(TEXT("The doors closed on a boarder that never walked in (they are held only so long)"), Lifts->GetCabin(Id)->AreDoorsOpen());
		FVector Out;
		bool bRelease{ false };
		TestTrue(TEXT("It is still a rider to step"), Lifts->StepRider(A, 0.1f, FVector(150., 0., 20.), Out, bRelease));
		TestTrue(TEXT("... put back at its lobby and let go"), bRelease && Out.Equals(Setup.Lobbies[0], 0.01) && !Lifts->IsRider(A));
		Lifts->RemoveLift(Id);
	}

	// Removed with a rider aboard: let go
	{
		const FMassEntityHandle A = Entities.CreateEntity(Archetype);
		const int32 Id = Ready({ A });
		Lifts->Board(A, Id, 0, 1, 100.f);
		TArray<FMassEntityHandle> Tagged;
		Lifts->TakePendingRiders(Tagged);
		Lifts->RemoveLift(Id);
		TArray<FMassEntityHandle> Released;
		Lifts->TakePendingReleases(Released);
		TestTrue(TEXT("A lift removed with a rider aboard lets it go"), !Lifts->IsRider(A) && Released.Contains(A));
	}

	// An agent gone (despawned aboard) gives its place back
	{
		const FMassEntityHandle A = Entities.CreateEntity(Archetype);
		const int32 Id = Ready({ A });
		Lifts->Board(A, Id, 0, 1, 100.f);
		Entities.DestroyEntity(A);
		Lifts->Tick(0.1f);
		TestTrue(TEXT("Its agent is gone: the place is free"), !Lifts->IsRider(A) && Lifts->GetNumAboard(Id) == 0);
	}
	return true;
}

// The real processor on real Mass entities: boarding tags the agent, it is carried up with the cabin, and let go (untagged, its ground forgotten)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRidingProcessor, "CrowdCrush.Lift.RidingProcessor", CC_TEST_FLAGS)
bool FCrowdCrushLiftRidingProcessor::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UCrowdLiftSubsystem* Lifts = World->GetSubsystem<UCrowdLiftSubsystem>();
	UMassEntitySubsystem* Mass = World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts) || !TestNotNull(TEXT("Mass"), Mass)) return false;
	FMassEntityManager& Entities = Mass->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{
		FTransformFragment::StaticStruct(), FCrowdGroundFragment::StaticStruct() });
	const FMassEntityHandle Agent = Entities.CreateEntity(Archetype);
	Entities.GetFragmentDataChecked<FTransformFragment>(Agent).GetMutableTransform().SetLocation(FVector(200., 0., 20.));
	Entities.GetFragmentDataChecked<FCrowdGroundFragment>(Agent).bHasGround = true;

	UCrowdLiftRiderProcessor* Processor = NewObject<UCrowdLiftRiderProcessor>(World);
	Processor->CallInitialize(World, Entities.AsShared());
	TArray<UMassProcessor*> Processors;
	Processors.Add(Processor);
	const auto Frame = [&]() {
		Lifts->Tick(0.1f);
		UE::Mass::FProcessingContext Context(Entities, 0.1f);
		UE::Mass::Executor::RunProcessorsView(Processors, Context);
	};

	const int32 Id = Lifts->AddLift(RidingTwoStopLift(4));
	FCrowdQueueSpot Spot;
	Lifts->AskToBoard(Id, 0, Agent, RidingAsker(-100., 1), Spot);
	for (int32 i{}; i < 100 && !Lifts->IsAdmitted(Id, 0, Agent); ++i) {
		Lifts->AskToBoard(Id, 0, Agent, RidingAsker(-100., 1), Spot);
		Frame();
	}
	if (!TestTrue(TEXT("The agent is let in"), Lifts->IsAdmitted(Id, 0, Agent))) return false;
	TestEqual(TEXT("Nobody is tagged before boarding"), CountTagged(Entities), 0);
	if (!TestTrue(TEXT("It boards"), Lifts->Board(Agent, Id, 0, 1, 100.f))) return false;

	Frame();
	TestEqual(TEXT("The processor tagged it as a rider"), CountTagged(Entities), 1);

	bool bCarried{ false };
	for (int32 i{}; i < 800 && Lifts->IsRider(Agent); ++i) {
		Frame();
		const FVector Where{ Entities.GetFragmentDataChecked<FTransformFragment>(Agent).GetTransform().GetLocation() };
		const CrowdLift::FCabin* Cabin = Lifts->GetCabin(Id);
		if (Cabin->Phase == CrowdLift::EPhase::Travelling && FVector::Dist2D(Where, FVector::ZeroVector) < 100.) {
			bCarried |= FMath::IsNearlyEqual(Where.Z, Cabin->HeightCm, 0.5) && Where.Z > 100.;
		}
	}
	TestTrue(TEXT("It was carried inside the cabin as it rose"), bCarried);
	Frame();
	TestFalse(TEXT("Let go at the top"), Lifts->IsRider(Agent));
	TestEqual(TEXT("... and no longer tagged"), CountTagged(Entities), 0);
	const FVector End{ Entities.GetFragmentDataChecked<FTransformFragment>(Agent).GetTransform().GetLocation() };
	// Out to the lobby, spread across the doorway by the place it stood in
	TestTrue(TEXT("It stands at the upper lobby, on its floor"), FMath::IsNearlyEqual(End.X, 200., 1.) && FMath::IsNearlyEqual(End.Z, 470., 1.) && FMath::Abs(End.Y) < 100.);
	TestFalse(TEXT("Its ground is forgotten, found afresh on the floor it came out on"), Entities.GetFragmentDataChecked<FCrowdGroundFragment>(Agent).bHasGround);
	return true;
}

#endif
