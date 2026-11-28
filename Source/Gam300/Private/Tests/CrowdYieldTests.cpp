// Automation tests for giving way to someone who needs room (CrowdYield, no world)

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdYield.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushYieldRules, "CrowdCrush.Yield.Rules", CC_TEST_FLAGS)
bool FCrowdCrushYieldRules::RunTest(const FString& Parameters) {
	const FCrowdYieldTuning Tuning;
	// Who needs room: a disabled agent most; a hurried one by its own tuning (none by default); anyone else nothing
	TestTrue(TEXT("A disabled agent needs the most"), CrowdYield::NeedOf(Tuning, true, false) >= CrowdYield::NeedOf(Tuning, false, true));
	TestTrue(TEXT("A disabled agent needs its tuning's room"), FMath::IsNearlyEqual(CrowdYield::NeedOf(Tuning, true, true), Tuning.NeedDisabled));
	TestTrue(TEXT("Nobody else needs any by default (a hurried agent's need is 0)"), CrowdYield::NeedOf(Tuning, false, false) == 0.f && CrowdYield::NeedOf(Tuning, false, true) == 0.f);
	FCrowdYieldTuning Hurrying;
	Hurrying.NeedHurried = 0.3f;
	TestTrue(TEXT("With the tuning, a hurried agent needs some"), FMath::IsNearlyEqual(CrowdYield::NeedOf(Hurrying, false, true), 0.3f));

	// How readily an agent gives way: the patient more, the defiant less
	TestTrue(TEXT("The patient give way more readily"), CrowdYield::Consideration(Tuning, 1.f, 0.f) > CrowdYield::Consideration(Tuning, 0.f, 0.f));
	TestTrue(TEXT("The defiant less"), CrowdYield::Consideration(Tuning, 0.5f, 1.f) < CrowdYield::Consideration(Tuning, 0.5f, 0.f));
	TestTrue(TEXT("Always within 0..1"), CrowdYield::Consideration(Tuning, 1.f, 0.f) <= 1.f && CrowdYield::Consideration(Tuning, 0.f, 1.f) >= 0.f);

	// Who is asked: the agents ahead of the asker in its way, not those behind it, beyond its reach or out of its width
	const FVector Forward(1., 0., 0.);
	const float Reach{ Tuning.ReachCm }, Half{ 100.f };
	TestTrue(TEXT("Ahead and in line: asked"), CrowdYield::AskOf(Forward, FVector(Reach * 0.3f, 0., 0.), Reach, Half).Amount > 0.f);
	TestEqual(TEXT("Behind: not asked"), CrowdYield::AskOf(Forward, FVector(-100., 0., 0.), Reach, Half).Amount, 0.f);
	TestEqual(TEXT("Beyond its reach: not asked"), CrowdYield::AskOf(Forward, FVector(Reach + 10.f, 0., 0.), Reach, Half).Amount, 0.f);
	TestEqual(TEXT("Wide of its line: not asked"), CrowdYield::AskOf(Forward, FVector(Reach * 0.3f, Half + 10.f, 0.), Reach, Half).Amount, 0.f);
	TestTrue(TEXT("Nearer is asked more"), CrowdYield::AskOf(Forward, FVector(Reach * 0.2f, 0., 0.), Reach, Half).Amount > CrowdYield::AskOf(Forward, FVector(Reach * 0.7f, 0., 0.), Reach, Half).Amount);
	// Which side of its line: in Unreal +Y is right, so an offset of +Y is on the asker's right (SideOfLine -1) and -Y on its left (+1)
	const CrowdYield::FAsk OnRight{ CrowdYield::AskOf(Forward, FVector(Reach * 0.3f, 40., 0.), Reach, Half) };
	const CrowdYield::FAsk OnLeft{ CrowdYield::AskOf(Forward, FVector(Reach * 0.3f, -40., 0.), Reach, Half) };
	const CrowdYield::FAsk InLine{ CrowdYield::AskOf(Forward, FVector(Reach * 0.3f, 0., 0.), Reach, Half) };
	TestTrue(TEXT("The two sides are told apart, in line is neither"), OnRight.SideOfLine == -1.f && OnLeft.SideOfLine == 1.f && InLine.SideOfLine == 0.f);

	// What it does: steps across the asker's heading, to the side it is on; in line to the preferred side; more for a bigger need, nothing for none
	const FVector RightStep{ CrowdYield::SideAcceleration(Tuning, Forward, OnRight, 1.f, 1.f, true) };
	const FVector LeftStep{ CrowdYield::SideAcceleration(Tuning, Forward, OnLeft, 1.f, 1.f, true) };
	TestTrue(TEXT("It steps across the asker's heading"), FMath::IsNearlyZero(FVector::DotProduct(RightStep, Forward), 0.001) && RightStep.Size2D() > 0.);
	TestTrue(TEXT("To the side it is on: the one on the right steps right, the one on the left left"), RightStep.Y > 0. && LeftStep.Y < 0.);
	const FVector InLineLeft{ CrowdYield::SideAcceleration(Tuning, Forward, InLine, 1.f, 1.f, true) };
	const FVector InLineRight{ CrowdYield::SideAcceleration(Tuning, Forward, InLine, 1.f, 1.f, false) };
	TestTrue(TEXT("Exactly in line: to the preferred side (left: -Y, as passing keeps left)"), InLineLeft.Y < 0. && InLineRight.Y > 0.);
	TestTrue(TEXT("A smaller need or less consideration: a gentler step"),
		CrowdYield::SideAcceleration(Tuning, Forward, OnRight, 0.5f, 1.f, true).Size2D() < RightStep.Size2D() && CrowdYield::SideAcceleration(Tuning, Forward, OnRight, 1.f, 0.5f, true).Size2D() < RightStep.Size2D());
	TestTrue(TEXT("No need, or no consideration, or not asked: no step"),
		CrowdYield::SideAcceleration(Tuning, Forward, OnRight, 0.f, 1.f, true).IsZero() && CrowdYield::SideAcceleration(Tuning, Forward, OnRight, 1.f, 0.f, true).IsZero()
		&& CrowdYield::SideAcceleration(Tuning, Forward, CrowdYield::FAsk(), 1.f, 1.f, true).IsZero());
	TestTrue(TEXT("The step is at most the tuning's acceleration"), RightStep.Size2D() <= Tuning.MaxSideAccelerationCmPerSecond2 + 0.01);
	return true;
}

#endif
