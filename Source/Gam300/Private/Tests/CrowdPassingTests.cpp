// Automation tests for how agents walking towards each other pass (CrowdPassing: the maths of UCrowdPassingProcessor; the processor
// itself, which gathers the neighbours from the Mass obstacle grid, is not covered here)

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdCrushTestHelpers.h"
#include "CrowdLaneTuning.h"
#include "CrowdPassing.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPassingAsk, "CrowdCrush.Passing.Ask", CC_TEST_FLAGS)
bool FCrowdCrushPassingAsk::RunTest(const FString& Parameters) {
	constexpr float Reach{ 400.f }, HalfWidth{ 120.f };
	// Behind it, beyond reach, or at the edge of its width or past: not in the way. Exactly on the limits too
	TestEqual(TEXT("Behind"), CrowdPassing::Ask(-50.f, 0.f, Reach, HalfWidth), 0.f);
	TestEqual(TEXT("Beside (Ahead 0)"), CrowdPassing::Ask(0.f, 0.f, Reach, HalfWidth), 0.f);
	TestEqual(TEXT("At reach"), CrowdPassing::Ask(Reach, 0.f, Reach, HalfWidth), 0.f);
	TestEqual(TEXT("Beyond reach"), CrowdPassing::Ask(Reach + 50.f, 0.f, Reach, HalfWidth), 0.f);
	TestEqual(TEXT("At the edge of the width"), CrowdPassing::Ask(200.f, HalfWidth, Reach, HalfWidth), 0.f);
	TestEqual(TEXT("Past the width (already passing)"), CrowdPassing::Ask(200.f, HalfWidth + 10.f, Reach, HalfWidth), 0.f);
	// Either side alike, and positive
	const float Left{ CrowdPassing::Ask(200.f, 60.f, Reach, HalfWidth) };
	TestTrue(TEXT("Asks something"), Left > 0.f);
	TestEqual(TEXT("Either side alike"), Left, CrowdPassing::Ask(200.f, -60.f, Reach, HalfWidth));
	// Closer asks more; right in line asks more than off to the side (by EdgeAsk at the edge)
	TestTrue(TEXT("Nearer asks more"), CrowdPassing::Ask(100.f, 0.f, Reach, HalfWidth) > CrowdPassing::Ask(300.f, 0.f, Reach, HalfWidth));
	TestTrue(TEXT("In line asks more than off to the side"), CrowdPassing::Ask(200.f, 0.f, Reach, HalfWidth) > CrowdPassing::Ask(200.f, 100.f, Reach, HalfWidth));
	TestEqual(TEXT("Just in at the edge: EdgeAsk of the in-line ask"), CrowdPassing::Ask(200.f, HalfWidth - 0.001f, Reach, HalfWidth),
		CrowdPassing::Ask(200.f, 0.f, Reach, HalfWidth) * (1.f - CrowdPassing::EdgeAsk), 0.001f);
	TestTrue(TEXT("At most 1"), CrowdPassing::Ask(0.1f, 0.f, Reach, HalfWidth) <= 1.f);
	// Nothing to ask with no reach or no width
	TestEqual(TEXT("No reach"), CrowdPassing::Ask(10.f, 0.f, 0.f, HalfWidth), 0.f);
	TestEqual(TEXT("No width"), CrowdPassing::Ask(10.f, 0.f, Reach, 0.f), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPassingOncoming, "CrowdCrush.Passing.Oncoming", CC_TEST_FLAGS)
bool FCrowdCrushPassingOncoming::RunTest(const FString& Parameters) {
	const FVector East(1., 0., 0.), West(-1., 0., 0.), North(0., 1., 0.);
	const FVector Towards = FVector(-1., 0.7, 0.).GetSafeNormal();
	TestTrue(TEXT("Head on"), CrowdPassing::IsOncoming(East, West, 0.5f));
	TestTrue(TEXT("Mostly head on"), CrowdPassing::IsOncoming(East, Towards, 0.5f));
	TestFalse(TEXT("Crossing"), CrowdPassing::IsOncoming(East, North, 0.5f));
	TestFalse(TEXT("Same way"), CrowdPassing::IsOncoming(East, East, 0.5f));
	// The limits: exactly at the opposition counts; 0 takes any heading that isn't going the same way, 1 only exactly opposite ones
	TestTrue(TEXT("Exactly at the opposition"), CrowdPassing::IsOncoming(East, FVector(-0.5, FMath::Sqrt(0.75), 0.), 0.5f));
	TestTrue(TEXT("Opposition 0: crossing counts"), CrowdPassing::IsOncoming(East, North, 0.f));
	TestFalse(TEXT("Opposition 1: mostly head on does not"), CrowdPassing::IsOncoming(East, Towards, 1.f));
	TestTrue(TEXT("Opposition 1: exactly opposite does"), CrowdPassing::IsOncoming(East, West, 1.f));
	return true;
}

// How far an agent looks: its avoidance's horizon at its speed (a share of it), between a floor and the avoidance's detection distance
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPassingReach, "CrowdCrush.Passing.Reach", CC_TEST_FLAGS)
bool FCrowdCrushPassingReach::RunTest(const FString& Parameters) {
	FCrowdPassingTuning Tuning;
	Tuning.HorizonShare = 0.5f;
	Tuning.MinReachCm = 150.f;
	constexpr float Seconds{ 4.f }, Detection{ 600.f };
	TestEqual(TEXT("Speed x time x share"), CrowdPassing::ReachFor(140.f, Seconds, Detection, Tuning), 280.f);
	TestTrue(TEXT("Faster looks further"), CrowdPassing::ReachFor(200.f, Seconds, Detection, Tuning) > CrowdPassing::ReachFor(100.f, Seconds, Detection, Tuning));
	TestEqual(TEXT("A slow agent looks the floor"), CrowdPassing::ReachFor(20.f, Seconds, Detection, Tuning), 150.f);
	TestEqual(TEXT("Never past the avoidance's detection"), CrowdPassing::ReachFor(1000.f, Seconds, Detection, Tuning), Detection);
	TestEqual(TEXT("A detection under the floor wins"), CrowdPassing::ReachFor(20.f, Seconds, 100.f, Tuning), 100.f);
	TestEqual(TEXT("A longer avoidance horizon looks further"), CrowdPassing::ReachFor(100.f, 6.f, Detection, Tuning), 300.f);
	return true;
}

// The side an agent gives way to: its own left, so that two agents head on go to opposite sides (and agree with the lanes' keep-left)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPassingLeft, "CrowdCrush.Passing.Left", CC_TEST_FLAGS)
bool FCrowdCrushPassingLeft::RunTest(const FString& Parameters) {
	// Unreal: X forward, Y right, Z up. Facing +X the left is -Y; Mass's own left is Cross(Forward, Up)
	const FVector East(1., 0., 0.), West(-1., 0., 0.), North(0., 1., 0.);
	TestEqual(TEXT("Facing +X: left is -Y"), CrowdPassing::LeftOf(East), FVector(0., -1., 0.));
	TestEqual(TEXT("Facing -X: left is +Y"), CrowdPassing::LeftOf(West), FVector(0., 1., 0.));
	TestEqual(TEXT("Facing +Y: left is +X"), CrowdPassing::LeftOf(North), FVector(1., 0., 0.));
	for (const FVector& Heading : { East, West, North, FVector(1., 1., 0.).GetSafeNormal() }) {
		TestTrue(TEXT("As Cross(Forward, Up)"), CrowdPassing::LeftOf(Heading).Equals(FVector::CrossProduct(Heading, FVector::UpVector), 0.0001));
	}
	// Two agents head on: opposite world sides
	TestTrue(TEXT("Head on: opposite sides"), CrowdPassing::LeftOf(East).Equals(-CrowdPassing::LeftOf(West)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPassingForce, "CrowdCrush.Passing.Force", CC_TEST_FLAGS)
bool FCrowdCrushPassingForce::RunTest(const FString& Parameters) {
	FCrowdPassingTuning Tuning;
	constexpr float Reach{ 400.f };
	Tuning.MinSpeedCmPerSecond = 30.f;
	Tuning.MinOpposition = 0.5f;
	Tuning.MaxSideAccelerationCmPerSecond2 = 200.f;
	Tuning.MaxAsk = 1.5f;
	Tuning.DefianceDamping = 0.5f;
	Tuning.FrameStride = 1;
	const FVector East(1., 0., 0.);
	constexpr float HalfWidth{ 120.f };

	// What a neighbour asks: one coming towards it, ahead and in line; not one standing, going the same way, behind, or to the side
	const FVector Coming(-100., 0., 0.);
	TestTrue(TEXT("Oncoming and close: asks"), CrowdPassing::AskOfNeighbour(East, FVector(100., 0., 0.), Coming, HalfWidth, Reach, Tuning) > 0.f);
	TestEqual(TEXT("Standing"), CrowdPassing::AskOfNeighbour(East, FVector(100., 0., 0.), FVector::ZeroVector, HalfWidth, Reach, Tuning), 0.f);
	TestEqual(TEXT("Too slow"), CrowdPassing::AskOfNeighbour(East, FVector(100., 0., 0.), FVector(-10., 0., 0.), HalfWidth, Reach, Tuning), 0.f);
	TestEqual(TEXT("Going the same way"), CrowdPassing::AskOfNeighbour(East, FVector(100., 0., 0.), FVector(100., 0., 0.), HalfWidth, Reach, Tuning), 0.f);
	TestEqual(TEXT("Behind"), CrowdPassing::AskOfNeighbour(East, FVector(-100., 0., 0.), Coming, HalfWidth, Reach, Tuning), 0.f);
	TestEqual(TEXT("Well to the side"), CrowdPassing::AskOfNeighbour(East, FVector(100., 300., 0.), Coming, HalfWidth, Reach, Tuning), 0.f);
	// MinSpeed 0 in a saved config: a standing neighbour is still not a heading (no division by nothing)
	Tuning.MinSpeedCmPerSecond = 0.f;
	TestEqual(TEXT("MinSpeed 0: standing is still nothing"), CrowdPassing::AskOfNeighbour(East, FVector(100., 0., 0.), FVector::ZeroVector, HalfWidth, Reach, Tuning), 0.f);
	Tuning.MinSpeedCmPerSecond = 30.f;

	// The sideways acceleration: to its own left (-Y facing +X), the full amount at a full ask, none at none
	const FVector Full = CrowdPassing::SideAcceleration(East, 1.f, 0.f, Tuning);
	TestEqual(TEXT("Full ask: to the left"), Full, FVector(0., -200., 0.));
	TestEqual(TEXT("No ask, no force"), CrowdPassing::SideAcceleration(East, 0.f, 0.f, Tuning), FVector::ZeroVector);
	// Capped at MaxAsk; a defiant agent gives less way; the stride scales it up
	TestEqual(TEXT("Capped at MaxAsk"), CrowdPassing::SideAcceleration(East, 5.f, 0.f, Tuning), FVector(0., -300., 0.));
	TestEqual(TEXT("Fully defiant: 1 - DefianceDamping"), CrowdPassing::SideAcceleration(East, 1.f, 1.f, Tuning), FVector(0., -100., 0.));
	TestEqual(TEXT("Defiance beyond 1 counts as 1"), CrowdPassing::SideAcceleration(East, 1.f, 3.f, Tuning), FVector(0., -100., 0.));
	Tuning.bKeepLeft = false;
	TestEqual(TEXT("Keeping right: to the right"), CrowdPassing::SideAcceleration(East, 1.f, 0.f, Tuning), FVector(0., 200., 0.));
	Tuning.bKeepLeft = true;
	Tuning.FrameStride = 2;
	TestEqual(TEXT("Stride 2: twice the force on its frames"), CrowdPassing::SideAcceleration(East, 1.f, 0.f, Tuning), FVector(0., -400., 0.));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
