// Automation tests for what a lift costs an agent deciding whether to take it (CrowdLift): the wait for the cabin, the ride, how many
// people use it, and what weighs on a disabled agent and on the rest

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdLift.h"
#include "CrowdRoutePreference.h"

#define CC_LIFT_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

namespace {
	// Three floors 4.5 m apart, an 8-person cabin at 1 m/s, resting at the lowest with its doors open and nobody about
	CrowdLift::FView MakeView() {
		CrowdLift::FView View;
		View.StopHeightsCm = { 0.f, 450.f, 900.f };
		View.CabinStop = 0;
		View.Phase = CrowdLift::EPhase::DoorsOpen;
		View.PhaseSecondsLeft = 3.f;
		View.Capacity = 8;
		View.SpeedCmPerSecond = 100.f;
		return View;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftTravel, "CrowdCrush.Lift.Travel", CC_LIFT_TEST_FLAGS)
bool FCrowdCrushLiftTravel::RunTest(const FString& Parameters) {
	const FCrowdLiftTuning Tuning;
	TestEqual(TEXT("No distance: no time"), CrowdLift::TravelSeconds(100.f, 100.f, 100.f, Tuning), 0.);
	TestEqual(TEXT("4.5 m at 1 m/s and the acceleration"), CrowdLift::TravelSeconds(0.f, 450.f, 100.f, Tuning), 4.5 + double(Tuning.AccelerationSeconds));
	TestEqual(TEXT("The same going down"), CrowdLift::TravelSeconds(450.f, 0.f, 100.f, Tuning), CrowdLift::TravelSeconds(0.f, 450.f, 100.f, Tuning));
	TestTrue(TEXT("A faster lift is quicker"), CrowdLift::TravelSeconds(0.f, 450.f, 200.f, Tuning) < CrowdLift::TravelSeconds(0.f, 450.f, 100.f, Tuning));
	TestTrue(TEXT("A speed of nothing doesn't divide by zero"), FMath::IsFinite(CrowdLift::TravelSeconds(0.f, 450.f, 0.f, Tuning)));
	return true;
}

// How long until the doors are open at a stop, from what the cabin is doing
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftArrival, "CrowdCrush.Lift.Arrival", CC_LIFT_TEST_FLAGS)
bool FCrowdCrushLiftArrival::RunTest(const FString& Parameters) {
	const FCrowdLiftTuning Tuning;
	CrowdLift::FView View = MakeView();
	TestEqual(TEXT("Open at your stop now: no wait"), CrowdLift::SecondsUntilOpenAt(View, 0, Tuning), 0.);

	// Open at the lowest, 3 s of dwell left, you at the middle: it shuts, goes up 4.5 m, opens
	const double Expected{ 3. + Tuning.DoorCloseSeconds + CrowdLift::TravelSeconds(0.f, 450.f, 100.f, Tuning) + Tuning.DoorOpenSeconds };
	TestEqual(TEXT("From another stop: the dwell, the doors shutting, the trip, the doors opening"), CrowdLift::SecondsUntilOpenAt(View, 1, Tuning), Expected);

	// Heading for your stop: when it gets there it opens
	View.Phase = CrowdLift::EPhase::Travelling;
	View.CabinStop = 1;
	View.PhaseSecondsLeft = 4.f;
	TestEqual(TEXT("On its way to you: the trip left and the doors opening"), CrowdLift::SecondsUntilOpenAt(View, 1, Tuning), 4. + Tuning.DoorOpenSeconds);

	// Heading for another stop: it opens there first, then comes for you
	const double ElsewhereFirst{ CrowdLift::SecondsUntilOpenAt(View, 0, Tuning) };
	TestTrue(TEXT("Heading elsewhere first: longer than if it were coming for you"), ElsewhereFirst > 4. + Tuning.DoorOpenSeconds);

	// Shutting at your stop: it opens again for you after
	View.Phase = CrowdLift::EPhase::DoorsClosing;
	View.PhaseSecondsLeft = 1.f;
	TestEqual(TEXT("Doors shutting at your stop: it opens again after"), CrowdLift::SecondsUntilOpenAt(View, 1, Tuning), 1. + Tuning.DoorOpenSeconds);

	// Somebody waiting at the stop between makes the cabin stop for them
	View = MakeView();
	const double Straight{ CrowdLift::SecondsUntilOpenAt(View, 2, Tuning) };
	View.Waiting = { 0, 2, 0 };
	TestEqual(TEXT("A stop on the way for somebody else"), CrowdLift::SecondsUntilOpenAt(View, 2, Tuning), Straight + Tuning.IntermediateStopSeconds);
	return true;
}

// The trip an agent has: wait, ride, how full the cabin is, how many cabinfuls are ahead
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftTrip, "CrowdCrush.Lift.Trip", CC_LIFT_TEST_FLAGS)
bool FCrowdCrushLiftTrip::RunTest(const FString& Parameters) {
	const FCrowdLiftTuning Tuning;
	CrowdLift::FView View = MakeView();

	TestFalse(TEXT("The same stop twice: no trip"), CrowdLift::EstimateTrip(View, 1, 1, 0, 0, false, Tuning).bAvailable);
	TestFalse(TEXT("A stop it doesn't have: no trip"), CrowdLift::EstimateTrip(View, 0, 7, 0, 0, false, Tuning).bAvailable);
	View.bInService = false;
	TestFalse(TEXT("Out of service: no trip"), CrowdLift::EstimateTrip(View, 0, 1, 0, 0, false, Tuning).bAvailable);
	View.bInService = true;

	// At its stop, empty, nobody ahead: no wait; the ride is the doors, the trip and the doors
	const CrowdLift::FTrip Easy{ CrowdLift::EstimateTrip(View, 0, 1, 0, 0, false, Tuning) };
	TestTrue(TEXT("A trip"), Easy.bAvailable);
	TestEqual(TEXT("No wait"), Easy.WaitSeconds, 0.);
	TestEqual(TEXT("Ride: doors shut, 4.5 m, doors open"), Easy.RideSeconds, Tuning.DoorCloseSeconds + CrowdLift::TravelSeconds(0.f, 450.f, 100.f, Tuning) + Tuning.DoorOpenSeconds);
	TestEqual(TEXT("Itself the only one in an 8 cabin"), Easy.FullShare, 1. / 8.);
	TestEqual(TEXT("No cabinful ahead"), Easy.CabinsAhead, 0);

	// Further is longer
	TestTrue(TEXT("Two floors take longer than one"), CrowdLift::EstimateTrip(View, 0, 2, 0, 0, false, Tuning).RideSeconds > Easy.RideSeconds);

	// People ahead board first, one by one
	const CrowdLift::FTrip Three{ CrowdLift::EstimateTrip(View, 0, 1, 3, 0, false, Tuning) };
	TestEqual(TEXT("Three ahead: three boardings of wait"), Three.WaitSeconds, 3. * Tuning.BoardSecondsPerPerson);
	TestEqual(TEXT("... and the cabin is fuller (4 of 8)"), Three.FullShare, 4. / 8.);

	// More ahead than the cabin holds: a whole trip each cabinful
	const CrowdLift::FTrip Ten{ CrowdLift::EstimateTrip(View, 0, 1, 10, 0, false, Tuning) };
	TestEqual(TEXT("Ten ahead of an 8 cabin: one cabinful gone first"), Ten.CabinsAhead, 1);
	TestTrue(TEXT("... which costs a whole round trip (over 20 s)"), Ten.WaitSeconds > 20.);
	TestTrue(TEXT("... more than any queue that fits"), Ten.WaitSeconds > CrowdLift::EstimateTrip(View, 0, 1, 7, 0, false, Tuning).WaitSeconds);
	TestEqual(TEXT("... and its own cabin starts empty: the two boarding first and itself"), Ten.FullShare, 3. / 8.);

	// The riders who stay in the cabin take room: 8 on board, half get out, 4 places
	View.Riders = 8;
	TestEqual(TEXT("4 places for the queue: 4 ahead is one cabinful"), CrowdLift::EstimateTrip(View, 0, 1, 4, 0, false, Tuning).CabinsAhead, 1);
	TestEqual(TEXT("... 3 ahead still fit"), CrowdLift::EstimateTrip(View, 0, 1, 3, 0, false, Tuning).CabinsAhead, 0);
	TestEqual(TEXT("A full cabin that stays full: itself and the 4 who stay and the 3 ahead make 8 of 8"), CrowdLift::EstimateTrip(View, 0, 1, 3, 0, false, Tuning).FullShare, 1.);

	// A cabin far off is a longer wait
	View = MakeView();
	View.CabinStop = 2;
	TestTrue(TEXT("The cabin at the top floor, you at the bottom: it has to come down"), CrowdLift::EstimateTrip(View, 0, 1, 0, 0, false, Tuning).WaitSeconds > 10.);
	return true;
}

// A disabled agent boards first
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftPriority, "CrowdCrush.Lift.Priority", CC_LIFT_TEST_FLAGS)
bool FCrowdCrushLiftPriority::RunTest(const FString& Parameters) {
	FCrowdLiftTuning Tuning;
	const CrowdLift::FView View = MakeView();
	const CrowdLift::FTrip Other{ CrowdLift::EstimateTrip(View, 0, 1, 10, 1, false, Tuning) };
	const CrowdLift::FTrip Disabled{ CrowdLift::EstimateTrip(View, 0, 1, 10, 1, true, Tuning) };
	TestTrue(TEXT("Ten queuing, one of them disabled: the disabled agent waits less than the others"), Disabled.WaitSeconds < Other.WaitSeconds);
	TestEqual(TEXT("... only the one disabled agent ahead counts for it"), Disabled.WaitSeconds, 1. * Tuning.BoardSecondsPerPerson);
	Tuning.bDisabledBoardFirst = false;
	TestEqual(TEXT("Without priority they wait alike"), CrowdLift::EstimateTrip(View, 0, 1, 10, 1, true, Tuning).WaitSeconds, Other.WaitSeconds);
	return true;
}

// What a trip costs the agent: its weights, the discomfort, and the reluctance of those who needn't use it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftCost, "CrowdCrush.Lift.Cost", CC_LIFT_TEST_FLAGS)
bool FCrowdCrushLiftCost::RunTest(const FString& Parameters) {
	const FCrowdLiftTuning Tuning;
	TestEqual(TEXT("A cabin under CrowdedShare full: no discomfort"), CrowdLift::DiscomfortSeconds(0.5, Tuning), 0.);
	TestEqual(TEXT("Full: FullCabinDiscomfortSeconds"), CrowdLift::DiscomfortSeconds(1., Tuning), double(Tuning.FullCabinDiscomfortSeconds));
	TestEqual(TEXT("Halfway between crowded and full: half of it"), CrowdLift::DiscomfortSeconds(0.8, Tuning), 0.5 * double(Tuning.FullCabinDiscomfortSeconds));

	CrowdLift::FTrip Trip;
	Trip.bAvailable = true;
	Trip.WaitSeconds = 10.;
	Trip.RideSeconds = 12.;
	Trip.FullShare = 1.;
	FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
	const double Disabled{ CrowdLift::TripCostSeconds(Trip, true, Preference, Tuning) };
	TestEqual(TEXT("Every weight 1, disabled: wait, ride and a full cabin's discomfort"), Disabled, 10. + 12. + double(Tuning.FullCabinDiscomfortSeconds));
	TestEqual(TEXT("Anyone else adds the reluctance"), CrowdLift::TripCostSeconds(Trip, false, Preference, Tuning), Disabled + double(Tuning.OthersReluctanceSeconds));

	// Its own weights: one who minds waiting is hit harder by a wait, the nervous by a full cabin
	FCrowdRoutePreference Hurried = Preference;
	Hurried.WaitWeight = 3.f;
	TestEqual(TEXT("Waiting costs the hurried 3 times"), CrowdLift::TripCostSeconds(Trip, true, Hurried, Tuning) - Disabled, 20.);
	FCrowdRoutePreference Nervous = Preference;
	Nervous.CrowdWeight = 2.f;
	TestEqual(TEXT("A full cabin costs the nervous twice"), CrowdLift::TripCostSeconds(Trip, true, Nervous, Tuning) - Disabled, double(Tuning.FullCabinDiscomfortSeconds));
	FCrowdRoutePreference Calm = Preference;
	Calm.CrowdWeight = 0.f;
	TestEqual(TEXT("... and doesn't bother one who doesn't mind crowds"), CrowdLift::TripCostSeconds(Trip, true, Calm, Tuning), 22.);

	// And a longer wait costs more
	CrowdLift::FTrip Longer = Trip;
	Longer.WaitSeconds = 60.;
	TestTrue(TEXT("A longer wait costs more"), CrowdLift::TripCostSeconds(Longer, true, Preference, Tuning) > Disabled);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
