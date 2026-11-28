// Automation tests for where agents stop between steps: the judging of a place to stand (CrowdDwell, no world) and the keep-clear distances the queue owners give

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdDwell.h"
#include "CrowdChoicePoint.h"
#include "CrowdHesitate.h"
#include "CrowdHurry.h"
#include "CrowdLaneSettings.h"
#include "CrowdAgentFragment.h"
#include "PersonalityRollCondition.h"
#include "CrowdDwellTask.h"
#include "CrowdMovementTask.h"
#include "QueueAtGateTask.h"
#include "WalkToDestinationTask.h"
#include "CrowdDensityField.h"
#include "CrowdLaneRouting.h"
#include "CrowdLiftSubsystem.h"
#include "CrowdQueueOwner.h"

namespace {
	// A place with the wall at WallCm, the crowd at Density, DistanceCm from the agent, clear by Clear
	CrowdDwell::FSpotFacts Facts(float DistanceCm, float WallCm, float Density, float Clear = 2000.f) {
		CrowdDwell::FSpotFacts Spot;
		Spot.DistanceCm = DistanceCm;
		Spot.WallCm = WallCm;
		Spot.DensityPerM2 = Density;
		Spot.ClearCm = Clear;
		return Spot;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushDwellJudging, "CrowdCrush.Dwell.Judging", CC_TEST_FLAGS)
bool FCrowdCrushDwellJudging::RunTest(const FString& Parameters) {
	const FCrowdDwellTuning Tuning;
	const CrowdDwell::FWeights Calm{ CrowdDwell::WeightsFor(Tuning, 0.5f, 0.5f, 0.5f) };

	// Where to stand at all: clear of what is kept clear, and not more crowded than the agent puts up with
	TestTrue(TEXT("Clear and quiet: a place"), CrowdDwell::IsAdmissible(Facts(0.f, 100.f, 0.f), Calm, Tuning));
	TestFalse(TEXT("Inside the margin of a queue: not"), CrowdDwell::IsAdmissible(Facts(0.f, 100.f, 0.f, Tuning.KeepClearCm - 1.f), Calm, Tuning));
	TestFalse(TEXT("Inside a strip (negative clearance): not"), CrowdDwell::IsAdmissible(Facts(0.f, 100.f, 0.f, -50.f), Calm, Tuning));
	TestFalse(TEXT("More crowded than it puts up with: not"), CrowdDwell::IsAdmissible(Facts(0.f, 100.f, Calm.DensityTolerance + 0.5f), Calm, Tuning));
	const CrowdDwell::FWeights Patient{ CrowdDwell::WeightsFor(Tuning, 0.5f, 0.5f, 1.f) };
	const CrowdDwell::FWeights Impatient{ CrowdDwell::WeightsFor(Tuning, 0.5f, 0.5f, 0.f) };
	TestTrue(TEXT("The patient put up with a bigger crowd"), Patient.DensityTolerance > Impatient.DensityTolerance);

	// What a place is worth: a wall helps, a crowd and a walk cost
	TestTrue(TEXT("By a wall beats the open floor"), CrowdDwell::Score(Facts(0.f, 50.f, 0.f), Calm, Tuning) > CrowdDwell::Score(Facts(0.f, 2000.f, 0.f), Calm, Tuning));
	TestTrue(TEXT("Quiet beats crowded"), CrowdDwell::Score(Facts(0.f, 50.f, 0.f), Calm, Tuning) > CrowdDwell::Score(Facts(0.f, 50.f, 0.5f), Calm, Tuning));
	TestTrue(TEXT("Near beats far"), CrowdDwell::Score(Facts(100.f, 50.f, 0.f), Calm, Tuning) > CrowdDwell::Score(Facts(900.f, 50.f, 0.f), Calm, Tuning));
	TestTrue(TEXT("A wall within the comfortable distance has all of the wall's appeal"),
		FMath::IsNearlyEqual(CrowdDwell::Score(Facts(0.f, 10.f, 0.f), Calm, Tuning), CrowdDwell::Score(Facts(0.f, Tuning.WallComfortCm, 0.f), Calm, Tuning)));
	// The hurried won't walk far to stand; the unhurried will
	const CrowdDwell::FWeights Hurried{ CrowdDwell::WeightsFor(Tuning, 0.5f, 1.f, 0.f) };
	const CrowdDwell::FWeights Idle{ CrowdDwell::WeightsFor(Tuning, 0.5f, 0.f, 1.f) };
	TestTrue(TEXT("A walk costs the hurried more"), Hurried.Walk > Idle.Walk);
	// Curiosity: how far it looks
	TestTrue(TEXT("The curious look further"), CrowdDwell::WeightsFor(Tuning, 1.f, 0.5f, 0.5f).ReachCm > CrowdDwell::WeightsFor(Tuning, 0.f, 0.5f, 0.5f).ReachCm);

	// Where it stands is fine and nothing is better: it pauses (the first place is where it stands)
	TArray<float> Scores;
	Scores.Add(CrowdDwell::Score(Facts(0.f, 50.f, 0.f), Calm, Tuning));
	Scores.Add(CrowdDwell::Score(Facts(600.f, 2000.f, 0.f), Calm, Tuning));
	TestEqual(TEXT("It stays where it is"), CrowdDwell::Choose(Scores, Tuning.ChoiceTolerance, 0.5f), 0);
	// Where it stands is a place to keep clear: it steps aside to the one that isn't
	Scores[0] = CrowdDwell::NotAPlace;
	TestEqual(TEXT("It steps aside"), CrowdDwell::Choose(Scores, Tuning.ChoiceTolerance, 0.5f), 1);
	Scores[1] = CrowdDwell::NotAPlace;
	TestEqual(TEXT("Nowhere to stand: none"), CrowdDwell::Choose(Scores, Tuning.ChoiceTolerance, 0.5f), int32(INDEX_NONE));
	// Places about as good as the best share the choice
	TArray<float> Tied{ 1.f, 0.95f, 0.2f };
	TestTrue(TEXT("The roll picks among the near-best, never the poor one"), CrowdDwell::Choose(Tied, 0.15f, 0.f) == 0 && CrowdDwell::Choose(Tied, 0.15f, 0.99f) == 1);

	// How long it stays: the patient longer, varied by the roll
	TestTrue(TEXT("The patient stay longer"), CrowdDwell::StaySeconds(Tuning, 1.f, 0.5f) > CrowdDwell::StaySeconds(Tuning, 0.f, 0.5f));
	TestTrue(TEXT("The roll varies it"), CrowdDwell::StaySeconds(Tuning, 0.5f, 1.f) > CrowdDwell::StaySeconds(Tuning, 0.5f, 0.f));
	TestTrue(TEXT("A walk to a place is below its walking speed"), CrowdDwell::WalkSpeed(Tuning, 0.5f, 140.f) < 140.f);

	// Staying: it goes on once the place turned bad
	TestFalse(TEXT("A quiet place: it stays"), CrowdDwell::ShouldMoveOn(Facts(0.f, 50.f, 0.f), Calm, Tuning));
	TestFalse(TEXT("A little over what it puts up with: it stays (the leave margin)"), CrowdDwell::ShouldMoveOn(Facts(0.f, 50.f, Calm.DensityTolerance * (1.f + 0.5f * Tuning.DensityLeaveMargin)), Calm, Tuning));
	TestTrue(TEXT("The crowd grew well past it: it goes on"), CrowdDwell::ShouldMoveOn(Facts(0.f, 50.f, Calm.DensityTolerance * (1.f + 2.f * Tuning.DensityLeaveMargin) + 0.1f), Calm, Tuning));
	TestTrue(TEXT("A queue formed beside it: it goes on"), CrowdDwell::ShouldMoveOn(Facts(0.f, 50.f, 0.f, 100.f), Calm, Tuning));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushDwellClearance, "CrowdCrush.Dwell.Clearance", CC_TEST_FLAGS)
bool FCrowdCrushDwellClearance::RunTest(const FString& Parameters) {
	// A strip along x from 0 to 1000 at height 0, 200 wide
	const TArray<FVector> Line{ FVector(0., 0., 0.), FVector(1000., 0., 0.) };
	TestTrue(TEXT("On its line: inside by half its width"), FMath::IsNearlyEqual(CrowdLaneRouting::ClearanceFromStrip(FVector(500., 0., 0.), Line, 200.f, 100.f), -100.f, 0.01f));
	TestTrue(TEXT("Beside it: the distance from its side"), FMath::IsNearlyEqual(CrowdLaneRouting::ClearanceFromStrip(FVector(500., 400., 0.), Line, 200.f, 100.f), 300.f, 0.01f));
	TestTrue(TEXT("Past its end: from the end"), FMath::IsNearlyEqual(CrowdLaneRouting::ClearanceFromStrip(FVector(1300., 0., 0.), Line, 200.f, 100.f), 200.f, 0.01f));
	TestTrue(TEXT("On another floor: nothing to keep clear of"), CrowdLaneRouting::ClearanceFromStrip(FVector(500., 0., 500.), Line, 200.f, 100.f) == CrowdDwell::NoneNear);
	TestTrue(TEXT("No line: nothing"), CrowdLaneRouting::ClearanceFromStrip(FVector::ZeroVector, TConstArrayView<FVector>(), 200.f, 100.f) == CrowdDwell::NoneNear);

	// A lift keeps its lobby clear, on its floor
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdQueueDirectory* Directory = TestWorld.World->GetSubsystem<UCrowdQueueDirectory>();
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	if (!TestNotNull(TEXT("Directory"), Directory) || !TestNotNull(TEXT("Lift subsystem"), Lifts)) return false;
	TestTrue(TEXT("No lift, no zone: nothing is kept clear"), Directory->GetKeepClearDistance(FVector(0., 0., 20.)) == CrowdDwell::NoneNear);
	FCrowdLiftSetup Setup;
	Setup.StopHeightsCm = { 20.f, 470.f };
	Setup.Lobbies = { FVector(200., 0., 20.), FVector(200., 0., 470.) };
	Setup.CabinSizeCm = FVector2D(200., 200.);
	Setup.Inward = FVector(-1., 0., 0.);
	Lifts->AddLift(Setup);
	TestTrue(TEXT("At the lobby: inside by the doorway's half width"), FMath::IsNearlyEqual(Directory->GetKeepClearDistance(FVector(200., 0., 20.)), -100.f, 0.01f));
	TestTrue(TEXT("Five metres from the lobby on its floor: that far less the doorway's half width"), FMath::IsNearlyEqual(Directory->GetKeepClearDistance(FVector(700., 0., 20.)), 400.f, 0.01f));
	TestTrue(TEXT("Between the floors: the lobbies are on neither, so nothing is kept clear"), Directory->GetKeepClearDistance(FVector(200., 0., 250.)) == CrowdDwell::NoneNear);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushDwellDeciding, "CrowdCrush.Dwell.Deciding", CC_TEST_FLAGS)
bool FCrowdCrushDwellDeciding::RunTest(const FString& Parameters) {
	const FCrowdDwellTuning Tuning;
	// The places round it are uniform over the disc of its reach
	TestTrue(TEXT("No distance roll: where it stands"), CrowdDwell::CandidateOffset(0.3f, 0.f, 800.f).IsNearlyZero());
	TestTrue(TEXT("The full distance roll: out at its reach"), FMath::IsNearlyEqual(float(CrowdDwell::CandidateOffset(0.3f, 1.f, 800.f).Size()), 800.f, 0.1f));
	TestTrue(TEXT("A quarter of the disc's area lies within half its reach"), FMath::IsNearlyEqual(float(CrowdDwell::CandidateOffset(0.f, 0.25f, 800.f).Size()), 400.f, 0.1f));
	TestTrue(TEXT("The angle roll turns it round: a quarter turn is up the y axis"), CrowdDwell::CandidateOffset(0.25f, 1.f, 100.f).Equals(FVector2D(0., 100.), 0.01));
	// What it does with its choice
	TestTrue(TEXT("None chosen: nowhere"), CrowdDwell::Decide(INDEX_NONE, 0.f, Tuning.ArriveCm) == CrowdDwell::EDecision::Nowhere);
	TestTrue(TEXT("Its own place: it pauses"), CrowdDwell::Decide(0, 0.f, Tuning.ArriveCm) == CrowdDwell::EDecision::Pause);
	TestTrue(TEXT("Within arriving distance: it pauses"), CrowdDwell::Decide(3, Tuning.ArriveCm * 0.5f, Tuning.ArriveCm) == CrowdDwell::EDecision::Pause);
	TestTrue(TEXT("Further: it walks"), CrowdDwell::Decide(3, Tuning.ArriveCm * 2.f, Tuning.ArriveCm) == CrowdDwell::EDecision::Walk);

	// A lone agent in the open pauses: the density it reads at its own place is its own share, which is taken off
	const FVector Where(1030., 530., 0.);
	const TSharedRef<FCrowdDensityField> Alone{ FCrowdDensityField::Build(TConstArrayView<FVector>(&Where, 1), 200.f, 300.f) };
	const float Own{ Alone->OwnShareAt(Where) };
	TestTrue(TEXT("Its own share is what the field reads at its place when it is the only one"), FMath::IsNearlyEqual(Alone->DensityAt(Where), Own, 0.0001f) && Own > 0.f);
	const CrowdDwell::FWeights Calm{ CrowdDwell::WeightsFor(Tuning, 0.5f, 0.5f, 0.5f) };
	CrowdDwell::FSpotFacts HereFacts;
	HereFacts.DensityPerM2 = FMath::Max(0.f, Alone->DensityAt(Where) - Own);
	HereFacts.WallCm = 300.f;
	CrowdDwell::FSpotFacts ElsewhereFacts{ HereFacts };
	ElsewhereFacts.DistanceCm = 100.f;
	TArray<float> Scores{ CrowdDwell::Score(HereFacts, Calm, Tuning), CrowdDwell::Score(ElsewhereFacts, Calm, Tuning) };
	TestEqual(TEXT("A lone agent with an equally empty place beside it pauses where it is"), CrowdDwell::Choose(Scores, 0.f, 0.5f), 0);
	// With the own share left in, the same agent would step aside from a place no worse than its own: the bias this guards against
	CrowdDwell::FSpotFacts Biased{ HereFacts };
	Biased.DensityPerM2 = Alone->DensityAt(Where);
	TArray<float> BiasedScores{ CrowdDwell::Score(Biased, Calm, Tuning), CrowdDwell::Score(ElsewhereFacts, Calm, Tuning) };
	TestEqual(TEXT("Counting itself, it would not (the bias)"), CrowdDwell::Choose(BiasedScores, 0.f, 0.5f), 1);
	// Others near it are still counted: three more in its cell raise the density by their share, whatever its own
	TArray<FVector> Crowd{ Where, Where + FVector(20., 0., 0.), Where + FVector(0., 20., 0.), Where + FVector(20., 20., 0.) };
	const TSharedRef<FCrowdDensityField> Busy{ FCrowdDensityField::Build(Crowd, 200.f, 300.f) };
	TestTrue(TEXT("In a crowd the others still count after its own share is taken off"), Busy->DensityAt(Where) - Busy->OwnShareAt(Where) > Alone->DensityAt(Where) * 2.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHesitating, "CrowdCrush.Hesitate.Rules", CC_TEST_FLAGS)
bool FCrowdCrushHesitating::RunTest(const FString& Parameters) {
	const FCrowdHesitateTuning Tuning;
	// The band: outside where people queue, near enough to be deciding
	TestFalse(TEXT("Too near the choice point (in the queue's room)"), CrowdHesitate::IsInBand(Tuning.BandCm.Min - 1.f, Tuning));
	TestTrue(TEXT("In the band"), CrowdHesitate::IsInBand(0.5f * (Tuning.BandCm.Min + Tuning.BandCm.Max), Tuning));
	TestFalse(TEXT("Too far to see the choice"), CrowdHesitate::IsInBand(Tuning.BandCm.Max + 1.f, Tuning));
	TestTrue(TEXT("The band starts beyond what Dwell keeps clear, so a stop never blocks a queue"), Tuning.BandCm.Min > FCrowdDwellTuning().KeepClearCm);
	// Who stops: the unsure, more in a crowd
	TestTrue(TEXT("The sure never stop at an empty choice point"), FMath::IsNearlyZero(CrowdHesitate::Chance(Tuning, 0.f, 0.f, 1.f)));
	TestTrue(TEXT("The nervous stop more"), CrowdHesitate::Chance(Tuning, 1.f, 0.f, 1.f) > CrowdHesitate::Chance(Tuning, 0.3f, 0.f, 1.f));
	TestTrue(TEXT("A crowd makes the unsure stop more"), CrowdHesitate::Chance(Tuning, 0.5f, 1.f, 1.f) > CrowdHesitate::Chance(Tuning, 0.5f, 0.f, 1.f));
	TestTrue(TEXT("A crowd makes no difference to the sure"), FMath::IsNearlyZero(CrowdHesitate::Chance(Tuning, 0.f, 1.f, 1.f)));
	TestTrue(TEXT("A chance is a chance (0..1)"), CrowdHesitate::Chance(Tuning, 1.f, 5.f, 1.f) <= 1.f && CrowdHesitate::Chance(Tuning, 1.f, 5.f, 1.f) >= 0.f);
	FCrowdHesitateTuning NoCrowdEffect;
	NoCrowdEffect.CrowdChanceGain = 0.f;
	TestTrue(TEXT("With no crowd gain the crowd changes nothing"), FMath::IsNearlyEqual(CrowdHesitate::Chance(NoCrowdEffect, 0.5f, 1.f, 1.f), CrowdHesitate::Chance(NoCrowdEffect, 0.5f, 0.f, 1.f)));
	// How long: the nervous longer, varied by the roll
	TestTrue(TEXT("The nervous stop longer"), CrowdHesitate::PauseSeconds(Tuning, 1.f, 0.5f) > CrowdHesitate::PauseSeconds(Tuning, 0.f, 0.5f));
	TestTrue(TEXT("The roll varies it"), CrowdHesitate::PauseSeconds(Tuning, 0.5f, 1.f) > CrowdHesitate::PauseSeconds(Tuning, 0.5f, 0.f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHesitateDeciding, "CrowdCrush.Hesitate.Deciding", CC_TEST_FLAGS)
bool FCrowdCrushHesitateDeciding::RunTest(const FString& Parameters) {
	const FCrowdHesitateTuning Tuning;
	const float InBand{ 0.5f * (Tuning.BandCm.Min + Tuning.BandCm.Max) };
	// A nervous agent in the band, in a place it can stand in, with a low roll: it stops, and its look is used up
	CrowdHesitate::FDecision Stops{ CrowdHesitate::Decide(Tuning, false, InBand, true, 1.f, 0.f, 1.f, 0.f, 0.5f) };
	TestTrue(TEXT("It stops and has looked"), Stops.bStops && Stops.bRolled && Stops.PauseSeconds > 0.f);
	// A high roll: it goes on, but this was its look
	CrowdHesitate::FDecision GoesOn{ CrowdHesitate::Decide(Tuning, false, InBand, true, 0.f, 0.f, 1.f, 0.99f, 0.5f) };
	TestTrue(TEXT("The sure one goes on, and has looked"), !GoesOn.bStops && GoesOn.bRolled);
	// Nowhere it could stand: it goes on, and this was its look
	CrowdHesitate::FDecision Nowhere{ CrowdHesitate::Decide(Tuning, false, InBand, false, 1.f, 0.f, 1.f, 0.f, 0.5f) };
	TestTrue(TEXT("Where it can not stand it goes on, and has looked"), !Nowhere.bStops && Nowhere.bRolled);
	// Out of the band it has not looked yet (its look is still to come, or has no place here)
	CrowdHesitate::FDecision Near{ CrowdHesitate::Decide(Tuning, false, Tuning.BandCm.Min - 1.f, true, 1.f, 0.f, 1.f, 0.f, 0.5f) };
	CrowdHesitate::FDecision Far{ CrowdHesitate::Decide(Tuning, false, Tuning.BandCm.Max + 1.f, true, 1.f, 0.f, 1.f, 0.f, 0.5f) };
	TestTrue(TEXT("Too near or too far: no look used up"), !Near.bRolled && !Near.bStops && !Far.bRolled && !Far.bStops);
	// Once rolled for a point, never again
	CrowdHesitate::FDecision Again{ CrowdHesitate::Decide(Tuning, true, InBand, true, 1.f, 0.f, 1.f, 0.f, 0.5f) };
	TestTrue(TEXT("A point already looked at is not rolled again"), !Again.bRolled && !Again.bStops);
	FCrowdHesitateTuning Off;
	Off.bEnabled = false;
	TestFalse(TEXT("Off: nobody stops"), CrowdHesitate::Decide(Off, false, InBand, true, 1.f, 0.f, 1.f, 0.f, 0.5f).bStops);
	// The pause: the roll's extremes give the centre less or more its variation
	const float Centre{ CrowdHesitate::PauseSeconds(Tuning, 0.5f, 0.5f) };
	TestTrue(TEXT("The pause varies by the tuning's share about its centre"),
		FMath::IsNearlyEqual(CrowdHesitate::PauseSeconds(Tuning, 0.5f, 0.f), Centre * (1.f - Tuning.PauseVariation), 0.001f)
		&& FMath::IsNearlyEqual(CrowdHesitate::PauseSeconds(Tuning, 0.5f, 1.f), Centre * (1.f + Tuning.PauseVariation), 0.001f));
	FCrowdHesitateTuning Greedy;
	Greedy.CrowdChanceGain = 50.f;
	TestTrue(TEXT("The chance never goes past 1, however much a crowd adds"), CrowdHesitate::Chance(Greedy, 1.f, 5.f, 1.f) <= 1.f);

	// Choice points: a zone and a lift of the same number are two points, and lift 0 is a point (not the 'none yet' of before)
	TestTrue(TEXT("Lift 0 is a choice point"), FCrowdChoicePoint::Lift(0).IsValid() && !(FCrowdChoicePoint() == FCrowdChoicePoint::Lift(0)));
	TestFalse(TEXT("A zone and a lift of the same number differ"), FCrowdChoicePoint::Zone(3) == FCrowdChoicePoint::Lift(3));
	TestTrue(TEXT("... and hash differently"), FCrowdChoicePoint::Zone(3).HashKey() != FCrowdChoicePoint::Lift(3).HashKey());
	TArray<FCrowdChoicePoint> Rolled{ FCrowdChoicePoint::Zone(0) };
	TestTrue(TEXT("The rolled list tells its points apart"), Rolled.Contains(FCrowdChoicePoint::Zone(0)) && !Rolled.Contains(FCrowdChoicePoint::Lift(0)));

	// The strip: where along it the nearest point is, which tells a mouth from the far end
	const TArray<FVector> Line{ FVector(0., 0., 0.), FVector(1000., 0., 0.) };
	float Share{ -1.f };
	CrowdLaneRouting::ClearanceFromStrip(FVector(-300., 0., 0.), Line, 200.f, 100.f, &Share);
	TestTrue(TEXT("Before its start: the share is 0"), FMath::IsNearlyEqual(Share, 0.f, 0.001f));
	CrowdLaneRouting::ClearanceFromStrip(FVector(1300., 0., 0.), Line, 200.f, 100.f, &Share);
	TestTrue(TEXT("Past its end: the share is 1"), FMath::IsNearlyEqual(Share, 1.f, 0.001f));
	CrowdLaneRouting::ClearanceFromStrip(FVector(250., 400., 0.), Line, 200.f, 100.f, &Share);
	TestTrue(TEXT("Beside it a quarter along: the share is a quarter"), FMath::IsNearlyEqual(Share, 0.25f, 0.001f));
	return true;
}

// The movement task base adds no property of its own, so a saved ST_Crowd needs no change for it, and the three tasks that move agents derive from it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushMovementTaskBase, "CrowdCrush.Tasks.MovementBase", CC_TEST_FLAGS)
bool FCrowdCrushMovementTaskBase::RunTest(const FString& Parameters) {
	static_assert(std::is_base_of_v<FCrowdMovementTask, FWalkToDestinationTask>, "Walk To Destination moves agents");
	static_assert(std::is_base_of_v<FCrowdMovementTask, FQueueAtGateTask>, "Queue At Gate moves agents");
	static_assert(std::is_base_of_v<FCrowdMovementTask, FCrowdDwellTask>, "Dwell moves agents");
	int32 Properties{ 0 };
	for (TFieldIterator<FProperty> It(FCrowdMovementTask::StaticStruct(), EFieldIterationFlags::None); It; ++It) ++Properties;
	TestEqual(TEXT("The base declares no property of its own (the saved StateTree sees no change)"), Properties, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHurry, "CrowdCrush.Hurry.Rules", CC_TEST_FLAGS)
bool FCrowdCrushHurry::RunTest(const FString& Parameters) {
	const FCrowdHurryTuning Tuning;
	FCrowdPersonality Brisk;
	Brisk.Pace = 1.f;
	Brisk.Patience = 0.f;
	FCrowdPersonality Calm;
	Calm.Pace = 0.f;
	Calm.Patience = 1.f;
	// Who is hurried: the inclined more often, never when it is off, and the same answer for the same seed
	int32 BriskCount{ 0 }, CalmCount{ 0 };
	for (int32 Seed{ 1 }; Seed <= 2000; ++Seed) {
		BriskCount += CrowdHurry::IsHurried(Tuning, Brisk, Seed) ? 1 : 0;
		CalmCount += CrowdHurry::IsHurried(Tuning, Calm, Seed) ? 1 : 0;
		TestEqual(TEXT("The same seed gives the same answer"), CrowdHurry::IsHurried(Tuning, Brisk, Seed), CrowdHurry::IsHurried(Tuning, Brisk, Seed));
	}
	TestTrue(TEXT("The brisk and impatient are hurried far more often than the calm"), BriskCount > 4 * CalmCount && BriskCount > 800);
	TestTrue(TEXT("The brisk share is about the tuning's top chance"), FMath::Abs(float(BriskCount) / 2000.f - Tuning.ChanceByHurry.Max) < 0.06f);
	FCrowdHurryTuning Off;
	Off.bEnabled = false;
	bool bAnyOff{ false };
	for (int32 Seed{ 1 }; Seed <= 200; ++Seed) bAnyOff |= CrowdHurry::IsHurried(Off, Brisk, Seed);
	TestFalse(TEXT("Off: nobody is hurried"), bAnyOff);

	// What it does to a hurried agent: briefer and less patient; an unhurried one is as it is
	int32 HurriedSeed{ INDEX_NONE }, CalmSeed{ INDEX_NONE };
	FCrowdPersonality Middling;
	Middling.Pace = 0.6f;
	Middling.Patience = 0.4f;
	for (int32 Seed{ 1 }; Seed <= 2000 && (HurriedSeed == INDEX_NONE || CalmSeed == INDEX_NONE); ++Seed) {
		if (CrowdHurry::IsHurried(Tuning, Middling, Seed)) { if (HurriedSeed == INDEX_NONE) HurriedSeed = Seed; }
		else if (CalmSeed == INDEX_NONE) CalmSeed = Seed;
	}
	if (!TestTrue(TEXT("Both kinds of step occur"), HurriedSeed != INDEX_NONE && CalmSeed != INDEX_NONE)) return false;
	const FCrowdPersonality Hurried{ CrowdHurry::Effective(Tuning, Middling, HurriedSeed) };
	TestTrue(TEXT("Hurried: briefer"), Hurried.Pace > Middling.Pace && Hurried.Pace <= 1.f);
	TestTrue(TEXT("Hurried: less patient"), Hurried.Patience < Middling.Patience && Hurried.Patience >= 0.f);
	TestTrue(TEXT("Hurried: its other traits are its own"), Hurried.Curiosity == Middling.Curiosity && Hurried.Nervousness == Middling.Nervousness && Hurried.bDisabled == Middling.bDisabled);
	const FCrowdPersonality Unhurried{ CrowdHurry::Effective(Tuning, Middling, CalmSeed) };
	TestTrue(TEXT("Not hurried: as it is"), Unhurried.Pace == Middling.Pace && Unhurried.Patience == Middling.Patience);
	TestTrue(TEXT("Hurried, its measure of hurry (Pace x (1 - Patience)) is higher, so route choice and the belts follow"),
		CrowdTuning::Hurry(Hurried.Pace, Hurried.Patience) > CrowdTuning::Hurry(Middling.Pace, Middling.Patience));
	// How much faster: never slower, more for the brisk
	TestTrue(TEXT("Never slower"), CrowdHurry::SpeedFactor(Tuning, 0.f) >= 1.f);
	TestTrue(TEXT("More for the brisk"), CrowdHurry::SpeedFactor(Tuning, 1.f) > CrowdHurry::SpeedFactor(Tuning, 0.f));
	return true;
}

// The roll that gates Dwell fails while the agent is hurried (unless the state opts out), and the agent-level helpers agree with the pure ones
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHurryPasses, "CrowdCrush.Hurry.Passes", CC_TEST_FLAGS)
bool FCrowdCrushHurryPasses::RunTest(const FString& Parameters) {
	const FCrowdHurryTuning Tuning;
	// A seed it is hurried at, and one it is not, found by looking (not by relying on seed 0)
	FCrowdAgentFragment Hurried, Calm;
	Hurried.Personality.Curiosity = Calm.Personality.Curiosity = 1.f;
	Hurried.Personality.Pace = Calm.Personality.Pace = 1.f;
	Hurried.Personality.Patience = Calm.Personality.Patience = 0.f;
	Hurried.DecisionSeed = INDEX_NONE;
	Calm.DecisionSeed = INDEX_NONE;
	for (int32 Seed{ 1 }; Seed <= 2000 && (Hurried.DecisionSeed == INDEX_NONE || Calm.DecisionSeed == INDEX_NONE); ++Seed) {
		if (CrowdHurry::IsHurried(Tuning, Hurried.Personality, Seed)) { if (Hurried.DecisionSeed == INDEX_NONE) Hurried.DecisionSeed = Seed; }
		else if (Calm.DecisionSeed == INDEX_NONE) Calm.DecisionSeed = Seed;
	}
	if (!TestTrue(TEXT("Both kinds of step occur"), Hurried.DecisionSeed != INDEX_NONE && Calm.DecisionSeed != INDEX_NONE)) return false;
	// The agent-level helpers read the project's tuning (its defaults here): they agree with the pure ones, which the seeds above were found with
	TestTrue(TEXT("The helper sees the hurried seed as hurried and the other as not"), CrowdHurry::IsHurried(Hurried) && !CrowdHurry::IsHurried(Calm));
	FPersonalityRollInstanceData Roll;
	Roll.ChanceAtOne = 1.f;
	TestTrue(TEXT("Not hurried: the roll passes"), FPersonalityRollCondition::Passes(Calm, Roll, 0.f));
	TestFalse(TEXT("Hurried: no stopping on the way"), FPersonalityRollCondition::Passes(Hurried, Roll, 0.f));
	Roll.bNotWhenHurried = false;
	TestTrue(TEXT("... unless the state opts out"), FPersonalityRollCondition::Passes(Hurried, Roll, 0.f));
	return true;
}

#endif
