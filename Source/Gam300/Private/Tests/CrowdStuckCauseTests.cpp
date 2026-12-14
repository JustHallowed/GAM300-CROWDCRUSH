// Automation tests for what a stuck agent is stuck on (CrowdStuckCause: the maths; Walk To Destination's gathering of the neighbours from the Mass
// obstacle grid is not covered here)

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdAgentDiagnostics.h"
#include "CrowdCrushTestHelpers.h"
#include "CrowdLaneTuning.h"
#include "CrowdStuckCause.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushStuckBlocker, "CrowdCrush.Stuck.Blocker", CC_TEST_FLAGS)
bool FCrowdCrushStuckBlocker::RunTest(const FString& Parameters) {
	const FCrowdPassingTuning Tuning;
	constexpr float Reach{ 150.f }, HalfWidth{ 120.f }, Speed{ 140.f };
	const FVector East(1., 0., 0.);
	const auto One = [&](const FVector& Offset, const FVector& Velocity) {
		const FCrowdStuckNeighbour Neighbour{ Offset, Velocity };
		return CrowdStuckCause::ClassifyBlocker(East, MakeArrayView(&Neighbour, 1), Reach, HalfWidth, Tuning);
	};
	const FVector Ahead(80., 0., 0.);
	TestEqual(TEXT("Coming at it"), One(Ahead, FVector(-Speed, 0., 0.)), ECrowdStuckBlocker::Oncoming);
	TestEqual(TEXT("Going its way"), One(Ahead, FVector(Speed, 0., 0.)), ECrowdStuckBlocker::SameWay);
	TestEqual(TEXT("Across"), One(Ahead, FVector(0., Speed, 0.)), ECrowdStuckBlocker::Crossing);
	TestEqual(TEXT("Standing"), One(Ahead, FVector::ZeroVector), ECrowdStuckBlocker::Standing);
	TestEqual(TEXT("Barely meaning to move: standing"), One(Ahead, FVector(-Tuning.MinSpeedCmPerSecond * 0.5f, 0., 0.)), ECrowdStuckBlocker::Standing);
	// Not in the way: behind, beyond reach, wide of its line; none at all; no heading
	TestEqual(TEXT("Behind"), One(FVector(-80., 0., 0.), FVector(Speed, 0., 0.)), ECrowdStuckBlocker::Nothing);
	TestEqual(TEXT("Beyond reach"), One(FVector(Reach + 10., 0., 0.), FVector(-Speed, 0., 0.)), ECrowdStuckBlocker::Nothing);
	TestEqual(TEXT("Wide of its line"), One(FVector(80., HalfWidth + 10., 0.), FVector(-Speed, 0., 0.)), ECrowdStuckBlocker::Nothing);
	TestEqual(TEXT("No one"), CrowdStuckCause::ClassifyBlocker(East, {}, Reach, HalfWidth, Tuning), ECrowdStuckBlocker::Nothing);
	const FCrowdStuckNeighbour Neighbour{ Ahead, FVector(-Speed, 0., 0.) };
	TestEqual(TEXT("No heading"), CrowdStuckCause::ClassifyBlocker(FVector::ZeroVector, MakeArrayView(&Neighbour, 1), Reach, HalfWidth, Tuning),
		ECrowdStuckBlocker::Nothing);

	// The one most in the way decides: nearer and in line over further and to the side
	const FCrowdStuckNeighbour Two[]{ { FVector(130., 90., 0.), FVector(Speed, 0., 0.) }, { FVector(60., 0., 0.), FVector(-Speed, 0., 0.) } };
	TestEqual(TEXT("The nearer, in line one"), CrowdStuckCause::ClassifyBlocker(East, Two, Reach, HalfWidth, Tuning), ECrowdStuckBlocker::Oncoming);

	// Someone walking alongside, just ahead but clear of its body, isn't what blocks it: the one right ahead is (with the bodies' width;
	// passing's wider one ranked the one alongside first)
	constexpr float Radius{ 40.f };
	const float BodyHalfWidth{ CrowdStuckCause::BodyHalfWidth(Radius) };
	const FCrowdStuckNeighbour AlongsideAndAhead[]{ { FVector(10., BodyHalfWidth + 39., 0.), FVector(Speed, 0., 0.) }, { FVector(100., 0., 0.), FVector(-Speed, 0., 0.) } };
	TestEqual(TEXT("Alongside doesn't outrank right ahead"), CrowdStuckCause::ClassifyBlocker(East, AlongsideAndAhead, Reach, BodyHalfWidth, Tuning),
		ECrowdStuckBlocker::Oncoming);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushStuckPlace, "CrowdCrush.Stuck.Place", CC_TEST_FLAGS)
bool FCrowdCrushStuckPlace::RunTest(const FString& Parameters) {
	constexpr float Near{ 450.f };
	TestEqual(TEXT("Inside"), CrowdStuckCause::ClassifyPlace(-10.f, Near), ECrowdStuckPlace::InKeepClear);
	TestEqual(TEXT("On its edge"), CrowdStuckCause::ClassifyPlace(0.f, Near), ECrowdStuckPlace::NearKeepClear);
	TestEqual(TEXT("At the near limit"), CrowdStuckCause::ClassifyPlace(Near, Near), ECrowdStuckPlace::NearKeepClear);
	TestEqual(TEXT("Beyond"), CrowdStuckCause::ClassifyPlace(Near + 1.f, Near), ECrowdStuckPlace::OpenFloor);

	FCrowdStuckTally Tally;
	TestEqual(TEXT("Empty tally"), Tally.Total(), 0);
	Tally.Add(ECrowdStuckPlace::OpenFloor, ECrowdStuckBlocker::Oncoming);
	Tally.Add(ECrowdStuckPlace::NearKeepClear, ECrowdStuckBlocker::Standing);
	TestEqual(TEXT("Tally total"), Tally.Total(), 2);
	TestEqual(TEXT("Tally cell"), Tally.Get(ECrowdStuckPlace::OpenFloor, ECrowdStuckBlocker::Oncoming), 1);
	return true;
}

#endif
