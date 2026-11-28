// Automation tests for a lift's cabin (CrowdLift::FCabin): the doors, the dwell, the trip and where it goes next

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdLiftCabin.h"

#define CC_CABIN_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

namespace {
	using CrowdLift::EPhase;
	using CrowdLift::FCabin;

	constexpr float CabinStep{ 0.05f };

	// Three floors 4.5 m apart, at 1 m/s
	FCabin MakeCabin() {
		FCabin Cabin;
		Cabin.Setup({ 0.f, 450.f, 900.f }, 100.f);
		return Cabin;
	}

	// Ticks until Predicate is true or Limit seconds pass; returns the seconds it took (Limit if it never held)
	template<typename PredicateType>
	float RunUntil(FCabin& Cabin, const FCrowdLiftTuning& Tuning, float Limit, PredicateType Predicate, bool bHold = false) {
		float Time{};
		while (Time < Limit && !Predicate()) {
			Cabin.Tick(CabinStep, Tuning, bHold);
			Time += CabinStep;
		}
		return Time;
	}

	// The stops its doors open at, in order, while it is run for Seconds (calls and requests already made)
	TArray<int32> OpenedAt(FCabin& Cabin, const FCrowdLiftTuning& Tuning, float Seconds) {
		TArray<int32> Stops;
		for (float Time{}; Time < Seconds; Time += CabinStep) {
			if (Cabin.Tick(CabinStep, Tuning)) Stops.Add(Cabin.Stop);
		}
		return Stops;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCabinDoors, "CrowdCrush.Lift.Cabin.Doors", CC_CABIN_TEST_FLAGS)
bool FCrowdCrushCabinDoors::RunTest(const FString& Parameters) {
	const FCrowdLiftTuning Tuning;
	FCabin Cabin = MakeCabin();
	TestEqual(TEXT("It starts at the first stop, resting"), Cabin.Phase, EPhase::Idle);
	TestFalse(TEXT("Nothing is pending"), Cabin.HasPending());
	for (int32 i{}; i < 100; ++i) Cabin.Tick(CabinStep, Tuning);
	TestTrue(TEXT("Resting it stays: still idle at the first stop, not moved"), Cabin.Phase == EPhase::Idle && Cabin.Stop == 0 && Cabin.HeightCm == 0.f);

	TestFalse(TEXT("A call at a stop it doesn't serve is refused"), Cabin.Call(7));
	TestFalse(TEXT("... and a request"), Cabin.Request(-1));

	// A call at the stop it stands at: the doors open, stay for the dwell, shut, and it rests
	TestTrue(TEXT("A call at its own stop"), Cabin.Call(0));
	Cabin.Tick(CabinStep, Tuning);
	TestEqual(TEXT("The doors start to open"), Cabin.Phase, EPhase::DoorsOpening);
	bool bOpened{};
	float Time{};
	while (Cabin.Phase != EPhase::DoorsOpen && Time < 10.f) {
		bOpened |= Cabin.Tick(CabinStep, Tuning);
		Time += CabinStep;
	}
	TestTrue(TEXT("Tick said the doors just opened"), bOpened || Cabin.Phase == EPhase::DoorsOpen);
	TestTrue(*FString::Printf(TEXT("Open after the doors' time (%.2f s)"), Time), FMath::IsNearlyEqual(Time, Tuning.DoorOpenSeconds, 2 * CabinStep));
	TestTrue(TEXT("The call was answered"), !Cabin.HasPending());
	const float Dwell{ RunUntil(Cabin, Tuning, 30.f, [&] { return Cabin.Phase != EPhase::DoorsOpen; }) };
	TestTrue(*FString::Printf(TEXT("Open for the minimum dwell (%.2f s)"), Dwell), FMath::IsNearlyEqual(Dwell, Tuning.MinDwellSeconds, 2 * CabinStep));
	TestEqual(TEXT("Then the doors shut"), Cabin.Phase, EPhase::DoorsClosing);
	const float Shut{ RunUntil(Cabin, Tuning, 30.f, [&] { return Cabin.Phase == EPhase::Idle; }) };
	TestTrue(*FString::Printf(TEXT("... in the doors' time (%.2f s)"), Shut), FMath::IsNearlyEqual(Shut, Tuning.DoorCloseSeconds, 2 * CabinStep));

	// Held open (someone is still boarding): to the longest, then shut; released early, it shuts at once the dwell is over
	Cabin.Call(0);
	RunUntil(Cabin, Tuning, 30.f, [&] { return Cabin.Phase == EPhase::DoorsOpen; });
	const float Held{ RunUntil(Cabin, Tuning, 60.f, [&] { return Cabin.Phase != EPhase::DoorsOpen; }, /*bHold*/ true) };
	TestTrue(*FString::Printf(TEXT("Held, the doors stay to MaxDwellSeconds (%.2f s)"), Held), FMath::IsNearlyEqual(Held, Tuning.MaxDwellSeconds, 2 * CabinStep));
	RunUntil(Cabin, Tuning, 30.f, [&] { return Cabin.Phase == EPhase::Idle; });
	Cabin.Call(0);
	RunUntil(Cabin, Tuning, 30.f, [&] { return Cabin.Phase == EPhase::DoorsOpen; });
	RunUntil(Cabin, Tuning, 8.f, [] { return false; }, /*bHold*/ true);
	TestTrue(TEXT("Held 8 s then let go: shut at the next tick (the minimum dwell is over)"), Cabin.Phase == EPhase::DoorsOpen);
	Cabin.Tick(CabinStep, Tuning, false);
	TestEqual(TEXT("... closing"), Cabin.Phase, EPhase::DoorsClosing);

	// Out of service: it stays as it is, whatever is asked
	FCabin Off = MakeCabin();
	Off.bInService = false;
	Off.Call(1);
	for (int32 i{}; i < 400; ++i) Off.Tick(CabinStep, Tuning);
	TestTrue(TEXT("Out of service it never moves"), Off.Stop == 0 && Off.Phase == EPhase::Idle && Off.HeightCm == 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCabinTrip, "CrowdCrush.Lift.Cabin.Trip", CC_CABIN_TEST_FLAGS)
bool FCrowdCrushCabinTrip::RunTest(const FString& Parameters) {
	const FCrowdLiftTuning Tuning;
	FCabin Cabin = MakeCabin();
	Cabin.Call(1);
	Cabin.Tick(CabinStep, Tuning);
	TestEqual(TEXT("A call from another stop: it sets off"), Cabin.Phase, EPhase::Travelling);
	TestEqual(TEXT("... for that stop"), Cabin.TargetStop, 1);

	const double TripSeconds{ CrowdLift::TravelSeconds(0.f, 450.f, 100.f, Tuning) };
	// Half way through the trip it is half way up (the easing is symmetric)
	RunUntil(Cabin, Tuning, 30.f, [&] { return Cabin.PhaseSeconds >= TripSeconds * 0.5; });
	TestTrue(*FString::Printf(TEXT("Half way through the trip: half way up (%.1f cm)"), Cabin.HeightCm), FMath::IsNearlyEqual(Cabin.HeightCm, 225.f, 8.f));
	float Last{ Cabin.HeightCm };
	bool bMonotonic{ true };
	while (Cabin.Phase == EPhase::Travelling) {
		Cabin.Tick(CabinStep, Tuning);
		bMonotonic &= Cabin.HeightCm >= Last - 0.001f;
		Last = Cabin.HeightCm;
	}
	TestTrue(TEXT("It only goes up on the way up"), bMonotonic);
	TestEqual(TEXT("It arrives at the stop's height"), Cabin.HeightCm, 450.f);
	TestEqual(TEXT("... opening its doors there"), Cabin.Phase, EPhase::DoorsOpening);
	TestEqual(TEXT("The call is answered"), Cabin.HasPending(), false);

	// What the estimates say about its arrival is what it does: from rest, the time until its doors are open at the stop called from
	FCabin Fresh = MakeCabin();
	CrowdLift::FView View;
	Fresh.FillView(View, Tuning);
	const double Estimated{ CrowdLift::SecondsUntilOpenAt(View, 1, Tuning) };
	Fresh.Call(1);
	const float Took{ RunUntil(Fresh, Tuning, 60.f, [&] { return Fresh.Phase == EPhase::DoorsOpen; }) };
	TestTrue(*FString::Printf(TEXT("The cost model's wait (%.2f s) is the time it takes (%.2f s)"), Estimated, Took), FMath::IsNearlyEqual(Took, Estimated, 0.2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCabinDispatch, "CrowdCrush.Lift.Cabin.Dispatch", CC_CABIN_TEST_FLAGS)
bool FCrowdCrushCabinDispatch::RunTest(const FString& Parameters) {
	const FCrowdLiftTuning Tuning;
	// Going up with the stops called out of order: the nearest ahead first, not the order called
	{
		FCabin Cabin = MakeCabin();
		Cabin.Call(2);
		Cabin.Call(1);
		const TArray<int32> Order{ OpenedAt(Cabin, Tuning, 80.f) };
		TestTrue(*FString::Printf(TEXT("Called 2 then 1: it opens at 1 then 2 (%d stops)"), Order.Num()), Order == TArray<int32>{ 1, 2 });
		TestTrue(TEXT("... and rests"), Cabin.Phase == EPhase::Idle && !Cabin.HasPending());
	}
	// It keeps its way while a stop is ahead, and turns when none is
	{
		FCabin Cabin = MakeCabin();
		Cabin.Call(2);
		OpenedAt(Cabin, Tuning, 60.f);
		TestEqual(TEXT("At the top"), Cabin.Stop, 2);
		Cabin.Request(0);
		Cabin.Request(1);
		const TArray<int32> Down{ OpenedAt(Cabin, Tuning, 90.f) };
		TestTrue(*FString::Printf(TEXT("Going down it opens at 1 then 0 (%d stops)"), Down.Num()), Down == TArray<int32>{ 1, 0 });
	}
	// Going up with stops pending behind it too: ahead first, then it comes back
	{
		FCabin Cabin = MakeCabin();
		Cabin.Call(1);
		OpenedAt(Cabin, Tuning, 40.f);
		TestEqual(TEXT("At the middle, last going up"), Cabin.Stop, 1);
		Cabin.Request(0);
		Cabin.Request(2);
		const TArray<int32> Order{ OpenedAt(Cabin, Tuning, 120.f) };
		TestTrue(*FString::Printf(TEXT("Stops at 0 and 2 pending, it was going up: 2 first, then 0 (%d stops)"), Order.Num()), Order == TArray<int32>{ 2, 0 });
	}
	// A call at the stop it stands at while its doors are open is answered at once, and doesn't send it away
	{
		FCabin Cabin = MakeCabin();
		Cabin.Call(0);
		RunUntil(Cabin, Tuning, 10.f, [&] { return Cabin.Phase == EPhase::DoorsOpen; });
		Cabin.Call(0);
		Cabin.Tick(CabinStep, Tuning);
		TestFalse(TEXT("A call from the stop its doors are open at is answered"), Cabin.HasPending());
	}
	return true;
}

// What an agent sees of it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCabinView, "CrowdCrush.Lift.Cabin.View", CC_CABIN_TEST_FLAGS)
bool FCrowdCrushCabinView::RunTest(const FString& Parameters) {
	const FCrowdLiftTuning Tuning;
	FCabin Cabin = MakeCabin();
	CrowdLift::FView View;
	Cabin.FillView(View, Tuning);
	TestTrue(TEXT("At rest: idle at the first stop, in service, three floors"), View.Phase == EPhase::Idle && View.CabinStop == 0 && View.bInService && View.NumStops() == 3);

	Cabin.Call(0);
	RunUntil(Cabin, Tuning, 10.f, [&] { return Cabin.Phase == EPhase::DoorsOpen; });
	RunUntil(Cabin, Tuning, 2.f, [] { return false; });
	Cabin.FillView(View, Tuning);
	TestTrue(*FString::Printf(TEXT("Doors open, two seconds in: the dwell has %.1f s left (%.2f)"), Tuning.MinDwellSeconds - 2.f, View.PhaseSecondsLeft), View.Phase == EPhase::DoorsOpen && FMath::IsNearlyEqual(View.PhaseSecondsLeft, Tuning.MinDwellSeconds - 2.f, 0.15f));

	Cabin.Request(2);
	RunUntil(Cabin, Tuning, 30.f, [&] { return Cabin.Phase == EPhase::Travelling; });
	RunUntil(Cabin, Tuning, 4.f, [] { return false; });
	Cabin.FillView(View, Tuning);
	const double Trip{ CrowdLift::TravelSeconds(0.f, 900.f, 100.f, Tuning) };
	TestTrue(*FString::Printf(TEXT("Travelling to the top: the stop it is heading for, and the trip left (%.2f of %.2f s)"), View.PhaseSecondsLeft, Trip),
		View.Phase == EPhase::Travelling && View.CabinStop == 2 && FMath::IsNearlyEqual(double(View.PhaseSecondsLeft), Trip - 4., 0.2));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
