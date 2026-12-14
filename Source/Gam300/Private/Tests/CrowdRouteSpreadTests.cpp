// Automation test for how a crowd spreads over parallel ways (smart pathing): agents planning together all start by the nearer of two
// escalators; how many of them use the further one is what is measured. Counts go to the log (grep "SpreadTest").

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BaseControllerProcessor.h"
#include "CrowdLaneSettings.h"
#include "CrowdDestinationChoice.h"
#include "CrowdGantry.h"
#include "Algo/Reverse.h"
#include "CrowdLaneRouting.h"
#include "NavCorridor.h"
#include "CrowdPersonality.h"
#include "CrowdLanePreference.h"
#include "CrowdLaneZone.h"
#include "CrowdRouteChoice.h"
#include "CrowdRouteExplanation.h"
#include "CrowdRoutePreference.h"
#include "HAL/PlatformTime.h"
#include "NavMesh/RecastNavMesh.h"
#include "CrowdZoneCostSnapshot.h"
#include "CrowdZoneSubsystem.h"
#include "EngineUtils.h"
#include "LayoutEditorSystem.h"
#include "LayoutSaveLoad.h"
#include "MassNavMeshNavigationFragments.h"
#include "Misc/ScopeExit.h"
#include "NavigationSystem.h"
#include "RuntimeNavigationSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogSpreadTest, Log, All);

namespace {
	// Two parallel belted one-way zones (escalators without their ramps), each between two walls, 6 m apart, in a partition across the
	// floor: the only ways are through A or through B. A crowd arrives in front of A
	struct FTwoEscalators {
		CrowdCrushTests::FTestWorld TestWorld{ [](UWorld& World) { FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode); } };
		UWorld* World{};
		UCrowdZoneSubsystem* Zones{};
		UNavigationSystemV1* NavSys{};
		UCrowdLaneSettings* Settings{};
		float OldRefresh{};
		double Top{};
		int32 ZoneA{ INDEX_NONE };
		int32 ZoneB{ INDEX_NONE };

		static constexpr int32 FloodAgents{ 60 };

		~FTwoEscalators() {
			if (Zones) {
				UnfloodZone(ZoneA);
				UnfloodZone(ZoneB);
			}
			if (Settings) Settings->RouteChoice.ZoneCostRefreshSeconds = OldRefresh;
		}

		// A queue at a zone, past what its lanes hold (as a rush does): FloodAgents others heading into both its lanes
		void FloodZone(int32 ZoneId) {
			const int32 First{ ZoneId == ZoneA ? 100 : 300 };
			for (int32 i{}; i < FloodAgents; ++i) Zones->ClaimLanes(FMassEntityHandle(First + i, 1), { FCrowdLaneClaim{ FCrowdLaneKey{ ZoneId, 0 }, 1e6 }, FCrowdLaneClaim{ FCrowdLaneKey{ ZoneId, 1 }, 1e6 } });
		}
		void UnfloodZone(int32 ZoneId) {
			const int32 First{ ZoneId == ZoneA ? 100 : 300 };
			for (int32 i{}; i < FloodAgents; ++i) Zones->ReleaseLanes(FMassEntityHandle(First + i, 1));
		}
		void FloodA() { FloodZone(ZoneA); }

		bool Build(FAutomationTestBase& Test) {
			World = TestWorld.World;
			ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
			Zones = World->GetSubsystem<UCrowdZoneSubsystem>();
			if (!Test.TestNotNull(TEXT("Layout editor"), Layout) || !Test.TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
			AActor* Floor = Layout->SpawnObject(Layout->FindObjectType(TEXT("Floor")), FVector(0, 0, 0), 0.f);
			if (!Test.TestNotNull(TEXT("Floor placed"), Floor)) return false;
			Floor->SetActorScale3D(FVector(4., 3., 0.4));
			FVector FloorOrigin, FloorExtent;
			Floor->GetActorBounds(true, FloorOrigin, FloorExtent);
			Top = FloorOrigin.Z + FloorExtent.Z;

			FCrowdZoneSettings Belt;
			Belt.Flow = ECrowdLaneFlow::OneWay;
			Belt.BeltCmPerSecond = 75.f;
			ZoneA = Zones->AddCorridor({ FVector(-500., -300., Top), FVector(500., -300., Top) }, 300.f, Belt);
			ZoneB = Zones->AddCorridor({ FVector(-500., 300., Top), FVector(500., 300., Top) }, 300.f, Belt);
			for (const double Y : { -470., -130., 130., 470. }) {
				AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(0., Y, Top), 0.f);
				if (!Test.TestNotNull(TEXT("Wall placed"), Wall)) return false;
				Wall->SetActorScale3D(FVector(14., 0.2, 3.));
			}
			// A partition across the floor between the two corridors' mouths (and outside them): the only ways through are the corridors
			for (const FVector2D Piece : { FVector2D(-985., 10.3), FVector2D(0., 2.6), FVector2D(985., 10.3) }) {
				AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(0., Piece.X, Top), 0.f);
				if (!Test.TestNotNull(TEXT("Partition placed"), Wall)) return false;
				Wall->SetActorScale3D(FVector(0.2, Piece.Y, 3.));
			}

			NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
			URuntimeNavigationSubsystem* RuntimeNavigation = World->GetSubsystem<URuntimeNavigationSubsystem>();
			if (!Test.TestNotNull(TEXT("Navigation system"), NavSys) || !Test.TestNotNull(TEXT("Runtime navigation"), RuntimeNavigation)) return false;
			for (int32 Frame{}; Frame < 3000; ++Frame) {
				RuntimeNavigation->Tick(0.05f);
				NavSys->Tick(0.05f);
				Zones->Tick(0.05f);
				if (Frame > 40 && NavSys->GetDefaultNavDataInstance() && !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == 2) break;
				FPlatformProcess::Sleep(0.005f);
			}
			if (!Test.TestTrue(TEXT("Navmesh built, two zones"), !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == 2)) return false;
			Zones->ApplyChanges();
			Settings = GetMutableDefault<UCrowdLaneSettings>();
			OldRefresh = Settings->RouteChoice.ZoneCostRefreshSeconds;
			Settings->RouteChoice.ZoneCostRefreshSeconds = 100.f;  // looked at again whenever lanes are claimed
			return true;
		}

		// Plans Agent from Start to behind the partition; which zones its route claims
		bool Plan(FAutomationTestBase& Test, FMassEntityHandle Agent, const FCrowdRoutePreference& Preference, const FVector& Start, bool& bOutA, bool& bOutB) {
			if (!TryPlan(Agent, Preference, Start, FVector(800., -300., Top), bOutA, bOutB)) {
				Test.AddError(TEXT("RequestPath found no path"));
				return false;
			}
			return true;
		}

		// A path from Start to Goal if there is one: which of the two zones its route claims
		bool TryPlan(FMassEntityHandle Agent, const FCrowdRoutePreference& Preference, const FVector& Start, const FVector& Goal, bool& bOutA, bool& bOutB) {
			FMassNavMeshCachedPathFragment Cached;
			FMassNavMeshShortPathFragment Short;
			FMassMoveTargetFragment MoveTarget;
			bOutA = bOutB = false;
			// Its lane preference as the game makes it, from the same Defiance
			FCrowdPersonality Personality;
			Personality.Defiance = Preference.Defiance;
			const FCrowdLanePreference LanePreference{ FCrowdLanePreference::FromPersonality(Personality, UCrowdLaneSettings::Get().Flow, UCrowdLaneSettings::Get().Belts) };
			if (!UBaseControllerProcessor::RequestPath(*World, *NavSys, Start, Goal, 40.f, 180.f, 150.f,
				Cached, Short, MoveTarget, LanePreference, Agent, true, &Preference)) return false;
			bOutA = bOutB = false;
			for (const FCrowdLaneKey& Lane : Zones->GetLaneClaims().LanesOf(Agent)) {
				bOutA |= Lane.ZoneId == ZoneA;
				bOutB |= Lane.ZoneId == ZoneB;
			}
			// ... and a path that goes against one claims none of it: where the path goes (the zones are the strips at Y = -300 and 300)
			if (Cached.NavPath.IsValid()) {
				// (A straight path is two points: sampled along)
				const TArray<FNavPathPoint>& Points = Cached.NavPath->GetPathPoints();
				for (int32 i{ 1 }; i < Points.Num(); ++i) {
					const int32 Steps = FMath::Max<int32>(1, FMath::CeilToInt32(FVector::Dist(Points[i - 1].Location, Points[i].Location) / 50.));
					for (int32 Step{}; Step <= Steps; ++Step) {
						const FVector Point = FMath::Lerp(Points[i - 1].Location, Points[i].Location, double(Step) / Steps);
						if (FMath::Abs(Point.X) > 400.) continue;
						bOutA |= FMath::Abs(Point.Y + 300.) < 100.;
						bOutB |= FMath::Abs(Point.Y - 300.) < 100.;
					}
				}
			}
			return true;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesSpread, "CrowdCrush.Routes.Spread", CC_TEST_FLAGS)
bool FCrowdCrushRoutesSpread::RunTest(const FString& Parameters) {
	FTwoEscalators Scene;
	if (!Scene.Build(*this)) return false;
	UCrowdZoneSubsystem* Zones = Scene.Zones;
	UCrowdLaneSettings* Settings = Scene.Settings;

	for (const int32 Crowd : { 10, 30, 60, 120 }) {
		FRandomStream Random(11);
		int32 InA{}, InB{}, Round{};
		for (int32 i{}; i < Crowd; ++i) {
			FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
			Preference.PerceptionNoise = Settings->RouteChoice.PerceptionNoiseByCuriosity.Max * Random.FRand();
			Preference.Seed = 100 + i;
			Preference.bMayWalkOnBelts = Random.FRand() < 0.3f;
			bool bA{}, bB{};
			if (!Scene.Plan(*this, FMassEntityHandle(1000 + i, 1), Preference, FVector(-800., -300. + Random.FRandRange(-100., 100.), Scene.Top), bA, bB)) return false;
			if (bA) ++InA; else if (bB) ++InB; else ++Round;
		}
		for (int32 i{}; i < Crowd; ++i) Zones->ReleaseLanes(FMassEntityHandle(1000 + i, 1));
		UE_LOG(LogSpreadTest, Display, TEXT("SpreadTest %3d agents in front of A: A %d, B %d, neither %d"), Crowd, InA, InB, Round);
		// The wait starts with the first agent heading in, not once the lane is full: the 6 m to the other escalator is worth it
		// for the later ones of a batch of 30
		if (Crowd == 30) TestTrue(*FString::Printf(TEXT("30 agents: the further escalator takes some (A %d, B %d, neither %d)"), InA, InB, Round), InB >= 5);
	}
	return true;
}

// Reconsidering a route while walking: an agent that chose escalator A when nobody was heading there looks again as a queue forms
// for it, finds the wait has grown by more than its margin, and plans again to take B
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesReconsider, "CrowdCrush.Routes.Reconsider", CC_TEST_FLAGS)
bool FCrowdCrushRoutesReconsider::RunTest(const FString& Parameters) {
	FTwoEscalators Scene;
	if (!Scene.Build(*this)) return false;
	UCrowdZoneSubsystem* Zones = Scene.Zones;
	const FCrowdRouteChoiceTuning& Choice = Scene.Settings->RouteChoice;
	// A look doesn't make the zone costs again for the claims since (only when their time is up), and the world's time doesn't pass
	// here: every look sees them afresh
	Scene.Settings->RouteChoice.ZoneCostRefreshSeconds = 0.f;
	const FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
	const FVector Start(-1200., -300., Scene.Top);
	const FMassEntityHandle Walker(1, 1);

	bool bA{}, bB{};
	if (!Scene.Plan(*this, Walker, Preference, Start, bA, bB)) return false;
	if (!TestTrue(TEXT("Nobody heading in: through A"), bA && !bB)) return false;

	// The world's time doesn't pass here (nothing ticks it), so the looks are given their time. The first look after planning is what
	// it later compares with
	const float Patience{ 0.5f };
	TestTrue(TEXT("It has a look due: it heads into a zone"), Zones->IsReconsiderLookDue(Walker, 0.));
	TestFalse(TEXT("First look: what it later compares with, no change"), Zones->ShouldReconsiderRoute(Walker, Start, Preference, Patience, 0.));
	double Before{};
	TestTrue(TEXT("It heads into a zone, not near it"), Zones->GetRouteWaitSeconds(Walker, Start, Preference, Before));
	const double LeastInterval{ double(Choice.ReconsiderSeconds) * (1. - double(Choice.ReconsiderJitter)) };
	TestFalse(TEXT("Its next look isn't due at once"), Zones->IsReconsiderLookDue(Walker, 0.5 * LeastInterval));

	// A queue forms at A: the wait it expects there has grown
	Scene.FloodA();
	double After{};
	TestTrue(TEXT("Still heading in"), Zones->GetRouteWaitSeconds(Walker, Start, Preference, After));
	const double Margin{ CrowdTuning::ByTrait(Choice.ReconsiderMarginByPatience, Patience) };
	TestTrue(*FString::Printf(TEXT("The wait grew by more than its margin (%.1f s to %.1f s, margin %.1f s)"), Before, After, Margin), After - Before > Margin);
	TestFalse(TEXT("Before its next look is due: no change of mind"), Zones->ShouldReconsiderRoute(Walker, Start, Preference, Patience, 0.5 * LeastInterval));
	const double Later{ 2. * double(Choice.ReconsiderSeconds) * (1. + double(Choice.ReconsiderJitter)) };
	TestTrue(TEXT("Its next look: the queue has grown past its margin, it plans again"), Zones->ShouldReconsiderRoute(Walker, Start, Preference, Patience, Later));

	// Planning again: B now
	if (!Scene.Plan(*this, Walker, Preference, Start, bA, bB)) return false;
	TestTrue(TEXT("Planned again with the queue: through B"), bB && !bA);
	// Its new route starts afresh (a new route clears what it compared the old with): the same queue is no reason to change again
	TestFalse(TEXT("New baseline: no change"), Zones->ShouldReconsiderRoute(Walker, Start, Preference, Patience, 2. * Later));
	TestFalse(TEXT("... and none at its next look"), Zones->ShouldReconsiderRoute(Walker, Start, Preference, Patience, 4. * Later));
	// It has a baseline now (B was empty). Both queues are long when it plans again for another reason (the navmesh changed: no
	// 'yes' cleared anything): what it plans into is its new baseline, not news against the old
	Scene.FloodZone(Scene.ZoneB);
	if (!Scene.Plan(*this, Walker, Preference, Start, bA, bB)) return false;
	TestFalse(TEXT("Planned into a queue: its first look after is the new baseline, not a change"), Zones->ShouldReconsiderRoute(Walker, Start, Preference, Patience, 6. * Later));

	// Near a zone's mouth it has committed: nothing to reconsider
	double Near{};
	TestFalse(TEXT("Near the mouth: committed"), Zones->GetRouteWaitSeconds(Walker, FVector(-600., bB ? 300. : -300., Scene.Top), Preference, Near));
	Zones->ReleaseLanes(Walker);
	return true;
}

// Limited vision: far from the escalators an agent doesn't see the queue at one, so it takes the nearer anyway; near, it does and goes
// to the other
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesVision, "CrowdCrush.Routes.Vision", CC_TEST_FLAGS)
bool FCrowdCrushRoutesVision::RunTest(const FString& Parameters) {
	FCrowdRouteChoiceTuning Tuning;
	Tuning.VisionReachCm = 300.f;
	Tuning.VisionFadeCm = 300.f;
	TestEqual(TEXT("Within reach: all of it"), CrowdRouteChoice::Visibility(100., Tuning), 1.);
	TestNearlyEqual(TEXT("Half way through the fade: half"), CrowdRouteChoice::Visibility(450., Tuning), 0.5, 1e-6);
	TestEqual(TEXT("Beyond: none"), CrowdRouteChoice::Visibility(700., Tuning), 0.);
	Tuning.VisionReachCm = 0.f;
	TestEqual(TEXT("Reach 0: sees everything"), CrowdRouteChoice::Visibility(1e6, Tuning), 1.);

	FTwoEscalators Scene;
	if (!Scene.Build(*this)) return false;
	UCrowdZoneSubsystem* Zones = Scene.Zones;
	FCrowdRouteChoiceTuning& Choice = Scene.Settings->RouteChoice;
	const float OldReach{ Choice.VisionReachCm }, OldFade{ Choice.VisionFadeCm };
	ON_SCOPE_EXIT { Choice.VisionReachCm = OldReach; Choice.VisionFadeCm = OldFade; };
	Choice.VisionReachCm = 300.f;
	Choice.VisionFadeCm = 300.f;

	// A long queue at A
	Scene.FloodA();
	const FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
	bool bA{}, bB{};
	// 7 m from A's box (beyond reach and fade): it doesn't see the queue
	if (!Scene.Plan(*this, FMassEntityHandle(1, 1), Preference, FVector(-1200., -300., Scene.Top), bA, bB)) return false;
	TestTrue(TEXT("Far away: it doesn't see the queue and takes the nearer, A"), bA && !bB);
	Zones->ReleaseLanes(FMassEntityHandle(1, 1));
	// 3 m from it (within its reach): it does
	if (!Scene.Plan(*this, FMassEntityHandle(2, 1), Preference, FVector(-800., -300., Scene.Top), bA, bB)) return false;
	TestTrue(*FString::Printf(TEXT("Near: it sees the queue and goes to B (A %d, B %d)"), bA, bB), bB && !bA);
	Zones->ReleaseLanes(FMassEntityHandle(2, 1));
	return true;
}

// What one way through a zone is to an agent (the pure model the planner and the reconsidering share): a queue it doesn't see is no
// wait, one it sees is, in real seconds whatever its weight of waiting
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesJudgeZoneWay, "CrowdCrush.Routes.JudgeZoneWay", CC_TEST_FLAGS)
bool FCrowdCrushRoutesJudgeZoneWay::RunTest(const FString& Parameters) {
	FCrowdRouteChoiceTuning Tuning;
	FCrowdZoneCost Zone;
	Zone.CentreLine = { FVector(0., 0., 0.), FVector(1000., 0., 0.) };
	Zone.LengthCm = 1000.f;
	Zone.Ways[0].bOpen = true;
	Zone.Ways[0].WalkLoad = 40.f;
	Zone.Ways[0].StandLoad = 40.f;
	Zone.Ways[0].BeltCmPerSecond = 75.f;
	Zone.Ways[0].bHasWalkingLanes = true;
	FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();

	const double Seen = CrowdRouteChoice::ExpectedEntrySeconds(Zone, 0, false, Preference, Tuning, 1.);
	TestTrue(*FString::Printf(TEXT("A queue it sees is a wait (%.1f s)"), Seen), Seen > 5.);
	TestEqual(TEXT("A queue it doesn't see is none"), CrowdRouteChoice::ExpectedEntrySeconds(Zone, 0, false, Preference, Tuning, 0.), 0.);
	TestTrue(TEXT("Half seen: less"), CrowdRouteChoice::ExpectedEntrySeconds(Zone, 0, false, Preference, Tuning, 0.5) < Seen);
	TestTrue(TEXT("Its own place in the queue not counted: less"), CrowdRouteChoice::ExpectedEntrySeconds(Zone, 0, true, Preference, Tuning, 1.) < Seen);
	Preference.WaitWeight = 2.5f;
	TestNearlyEqual(TEXT("Real seconds: its weight of waiting doesn't change them"), CrowdRouteChoice::ExpectedEntrySeconds(Zone, 0, false, Preference, Tuning, 1.), Seen, 1e-6);
	const CrowdRouteChoice::FWayJudgement Judged = CrowdRouteChoice::JudgeZoneWay(Zone, 0, false, Preference, Tuning, 1., 1.);
	TestNearlyEqual(TEXT("... but the cost of them is"), Judged.EntryCm, Judged.WaitSeconds * 2.5 * double(Preference.WalkSpeedCmPerSecond), 1e-3);
	// Against the flow: forbidden where the flow is mandatory; elsewhere only an agent that happens to consider it (a chance by its
	// Defiance, its own for this zone) can, and it costs it dearly
	Zone.Ways[1].bOpen = false;
	Zone.ZoneId = 3;
	Preference.Defiance = 1.f;
	Zone.bFlowMandatory = true;
	TestTrue(TEXT("Against a mandatory flow: forbidden, however defiant"), CrowdRouteChoice::JudgeZoneWay(Zone, 1, false, Preference, Tuning, 1., 1.).bForbidden);
	Zone.bFlowMandatory = false;
	Tuning.AgainstFlowChanceByDefiance = FFloatInterval(0.f, 1.f);
	const CrowdRouteChoice::FWayJudgement Defiant = CrowdRouteChoice::JudgeZoneWay(Zone, 1, false, Preference, Tuning, 1., 1.);
	TestFalse(TEXT("Not mandatory, defiant, and it considers it for sure: allowed"), Defiant.bForbidden);
	TestNearlyEqual(TEXT("... at the high cost"), Defiant.WaitSeconds, double(Tuning.AgainstFlowSeconds), 1e-6);
	Preference.Defiance = 0.f;
	TestTrue(TEXT("Not mandatory, no Defiance: never"), CrowdRouteChoice::JudgeZoneWay(Zone, 1, false, Preference, Tuning, 1., 1.).bForbidden);

	// Each agent's own, for good: the same one decides the same every time, and across agents the share that consider it is the chance
	Preference.Defiance = 0.5f;
	int32 Considering{};
	for (int32 Seed{}; Seed < 400; ++Seed) {
		Preference.Seed = Seed;
		const bool bFirst = !CrowdRouteChoice::JudgeZoneWay(Zone, 1, false, Preference, Tuning, 1., 1.).bForbidden;
		TestEqual(TEXT("The same agent decides the same each time"), bFirst, !CrowdRouteChoice::JudgeZoneWay(Zone, 1, false, Preference, Tuning, 1., 1.).bForbidden);
		Considering += bFirst ? 1 : 0;
	}
	TestTrue(*FString::Printf(TEXT("Half defiant, a chance of 0.5: about half consider it (%d of 400)"), Considering), Considering > 150 && Considering < 250);
	// By default it is a very small chance, even for the most defiant
	const FCrowdRouteChoiceTuning Default;
	Preference.Defiance = 1.f;
	int32 Rare{};
	for (int32 Seed{}; Seed < 4000; ++Seed) {
		Preference.Seed = Seed;
		Rare += CrowdRouteChoice::JudgeZoneWay(Zone, 1, false, Preference, Default, 1., 1.).bForbidden ? 0 : 1;
	}
	TestTrue(*FString::Printf(TEXT("By default, the most defiant agents consider it rarely (%d of 4000)"), Rare), Rare > 40 && Rare < 240);
	Preference.Defiance = 0.5f;
	Zone.Ways[1].bClosedForNow = true;
	TestFalse(TEXT("A way closed for now (it will turn) is waited for, never forbidden"), CrowdRouteChoice::JudgeZoneWay(Zone, 1, false, Preference, Tuning, 1., 1.).bForbidden);
	return true;
}

// What a smart path plan costs (the filter's construction and every step it is asked about, through two zones): the best of five runs
// of 400 plans, in the log (grep "PlanPerf")
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesPlanPerformance, "CrowdCrush.Routes.PlanPerformance", CC_TEST_FLAGS)
bool FCrowdCrushRoutesPlanPerformance::RunTest(const FString& Parameters) {
	FTwoEscalators Scene;
	if (!Scene.Build(*this)) return false;
	constexpr int32 Plans{ 400 };
	double BestUs{ 1e12 };
	for (int32 Run{}; Run < 5; ++Run) {
		FRandomStream Random(5);
		const double Start{ FPlatformTime::Seconds() };
		for (int32 i{}; i < Plans; ++i) {
			FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
			Preference.Seed = 100 + i;
			bool bA{}, bB{};
			if (!Scene.Plan(*this, FMassEntityHandle(2000 + i, 1), Preference, FVector(-800., -300. + Random.FRandRange(-100., 100.), Scene.Top), bA, bB)) return false;
			Scene.Zones->ReleaseLanes(FMassEntityHandle(2000 + i, 1));
		}
		BestUs = FMath::Min(BestUs, (FPlatformTime::Seconds() - Start) * 1e6 / Plans);
	}
	UE_LOG(LogSpreadTest, Display, TEXT("PlanPerf %.1f us per plan (best of 5 x %d)"), BestUs, Plans);
	TestTrue(*FString::Printf(TEXT("A plan costs under 5 ms (%.0f us)"), BestUs), BestUs < 5000.);
	return true;
}

// Choosing among equivalent destinations: the pure weighing, then a SET of two destinations behind the escalators
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesDestinationPure, "CrowdCrush.Routes.DestinationPure", CC_TEST_FLAGS)
bool FCrowdCrushRoutesDestinationPure::RunTest(const FString& Parameters) {
	const TArray<double> Distances{ 900., 100., 400., 100., 2500. };
	TestEqual(TEXT("The nearest two, ties by index"), CrowdDestinationChoice::NearestCandidates(Distances, 2), TArray<int32>({ 1, 3 }));
	TestEqual(TEXT("More wanted than there are: all, nearest first"), CrowdDestinationChoice::NearestCandidates(Distances, 9).Num(), 5);

	// Height counts: a destination on the level above is further than one beside it, though it is straight up
	const FVector Here(0., 0., 0.);
	TestTrue(TEXT("500 cm up is further than 1000 cm along when height counts 3 times"),
		CrowdDestinationChoice::WeighedDistanceSquared(Here, FVector(0., 0., 500.), 3.) > CrowdDestinationChoice::WeighedDistanceSquared(Here, FVector(1000., 0., 0.), 3.));
	TestEqual(TEXT("Factor 1: the straight line"), CrowdDestinationChoice::WeighedDistanceSquared(Here, FVector(300., 400., 0.), 1.), 250000.);
	TestEqual(TEXT("A factor under 1 is 1: height never counts for less"), CrowdDestinationChoice::WeighedDistanceSquared(Here, FVector(0., 0., 100.), 0.), 10000.);

	// The cheapest, with nothing in tolerance
	TestEqual(TEXT("The cheapest"), CrowdDestinationChoice::PickByCost({ 500., 300., 800. }, 0., 0., 0.9), 1);
	// Within tolerance (300 * 1.5 = 450 reaches 440, and 300 itself): Unit picks between those two, not the 800
	TestEqual(TEXT("Equal ones: Unit 0 the first"), CrowdDestinationChoice::PickByCost({ 440., 300., 800. }, 0.5, 0., 0.0), 0);
	TestEqual(TEXT("Equal ones: Unit near 1 the last"), CrowdDestinationChoice::PickByCost({ 440., 300., 800. }, 0.5, 0., 0.99), 1);
	TestEqual(TEXT("Slack counts: 300 + 200 reaches 480"), CrowdDestinationChoice::PickByCost({ 480., 300. }, 0., 200., 0.0), 0);
	TestEqual(TEXT("Unreachable (negative) is never picked"), CrowdDestinationChoice::PickByCost({ -1., 900. }, 0., 0., 0.), 1);
	TestEqual(TEXT("None reachable: none"), CrowdDestinationChoice::PickByCost({ -1., -1. }, 0.5, 100., 0.5), int32(INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesDestinationChoice, "CrowdCrush.Routes.DestinationChoice", CC_TEST_FLAGS)
bool FCrowdCrushRoutesDestinationChoice::RunTest(const FString& Parameters) {
	FTwoEscalators Scene;
	if (!Scene.Build(*this)) return false;
	FCrowdRouteChoiceTuning& Choice = Scene.Settings->RouteChoice;
	const FCrowdRouteChoiceTuning OldChoice{ Choice };
	ON_SCOPE_EXIT { Choice = OldChoice; };
	Choice.DestinationCandidates = 4;
	Choice.DestinationToleranceShare = 0.f;
	Choice.DestinationToleranceSlackCm = 0.f;

	// Two destinations behind the partition, one in line with each escalator
	const auto Place = [&](const FVector& Location) {
		AActor* Actor = Scene.World->SpawnActor<AActor>(Location, FRotator::ZeroRotator);
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		Actor->SetActorLocation(Location);
		return Actor;
	};
	AActor* East1 = Place(FVector(800., -300., Scene.Top));
	AActor* East2 = Place(FVector(800., 300., Scene.Top));
	const TArray<AActor*> Members{ East1, East2 };
	const FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
	const FVector Start(-800., -300., Scene.Top);
	const auto Choose = [&](int32 Seed) {
		return CrowdDestinationChoice::ChooseWaypoint(*Scene.World, *Scene.NavSys, Members, Start, 40.f, 180.f, FMassEntityHandle(1, 1), Preference, Choice, FRandomStream(Seed));
	};

	TestNull(TEXT("One member: nothing to weigh"), CrowdDestinationChoice::ChooseWaypoint(*Scene.World, *Scene.NavSys, TArray<AActor*>({ East1 }), Start, 40.f, 180.f, FMassEntityHandle(1, 1), Preference, Choice, FRandomStream(1)));

	// Nobody queued: the one in line with it costs least
	int32 Chose1{}, Chose2{};
	for (int32 Seed{}; Seed < 20; ++Seed) (Choose(Seed) == East1 ? Chose1 : Chose2)++;
	TestTrue(*FString::Printf(TEXT("No queue: the destination in line with it (%d, %d)"), Chose1, Chose2), Chose1 == 20);

	// A long queue at the escalator in line with the first: the other destination, through the other escalator, costs less
	Scene.FloodA();
	Chose1 = Chose2 = 0;
	for (int32 Seed{}; Seed < 20; ++Seed) (Choose(Seed) == East1 ? Chose1 : Chose2)++;
	TestTrue(*FString::Printf(TEXT("A queue at its escalator: the other destination (%d, %d)"), Chose1, Chose2), Chose2 == 20);
	Scene.UnfloodZone(Scene.ZoneA);

	// Costs that are the same to it (a wide tolerance): a crowd spreads over both
	Choice.DestinationToleranceShare = 2.f;
	Chose1 = Chose2 = 0;
	for (int32 Seed{}; Seed < 40; ++Seed) (Choose(Seed) == East1 ? Chose1 : Chose2)++;
	TestTrue(*FString::Printf(TEXT("Equal in its eyes: both are taken (%d, %d)"), Chose1, Chose2), Chose1 >= 8 && Chose2 >= 8);

	// A member it can't get to (off the floor, no navmesh): never picked, however near, even where its partial path would look cheap
	AActor* Island = Place(FVector(-800., 4000., Scene.Top));
	const TArray<AActor*> WithIsland{ Island, East1 };
	for (int32 Seed{}; Seed < 10; ++Seed) {
		TestTrue(TEXT("An unreachable member: the reachable one"), CrowdDestinationChoice::ChooseWaypoint(*Scene.World, *Scene.NavSys, WithIsland, Start, 40.f, 180.f,
			FMassEntityHandle(1, 1), Preference, Choice, FRandomStream(Seed)) == East1);
	}
	Island->Destroy();

	// Smart pathing off: not weighed (the caller picks at random)
	Choice.bEnabled = false;
	TestNull(TEXT("Switched off: nothing weighed"), Choose(3));
	for (AActor* Actor : Members) Actor->Destroy();
	return true;
}

// Against a zone's flow: a mandatory flow isn't a way at all (the path goes round, or nowhere); where it isn't mandatory, an agent with
// Defiance may take it, at a cost by its Defiance, and one with none never does
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesAgainstFlow, "CrowdCrush.Routes.AgainstFlow", CC_TEST_FLAGS)
bool FCrowdCrushRoutesAgainstFlow::RunTest(const FString& Parameters) {
	FTwoEscalators Scene;
	if (!Scene.Build(*this)) return false;
	UCrowdZoneSubsystem* Zones = Scene.Zones;
	FCrowdRouteChoiceTuning& Choice = Scene.Settings->RouteChoice;
	const FCrowdRouteChoiceTuning OldChoice{ Choice };
	ON_SCOPE_EXIT { Choice = OldChoice; };
	// Both zones carry agents east (+X). Going west, from beside the east mouth of the lower one
	const FVector East(800., -300., Scene.Top), West(-800., -300., Scene.Top);
	FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
	bool bA{}, bB{};

	// Both against the flow, both mandatory: neither is a way. Nothing is claimed, whatever else the search finds
	Scene.TryPlan(FMassEntityHandle(1, 1), Preference, East, West, bA, bB);
	TestTrue(*FString::Printf(TEXT("Against a mandatory flow: neither zone is taken (A %d, B %d)"), bA, bB), !bA && !bB);
	Zones->ReleaseLanes(FMassEntityHandle(1, 1));

	// B turned round (a way west): that is the way
	FCrowdZoneSettings Belt;
	Belt.Flow = ECrowdLaneFlow::OneWay;
	Belt.BeltCmPerSecond = 75.f;
	Zones->UpdateCorridor(Scene.ZoneB, { FVector(500., 300., Scene.Top), FVector(-500., 300., Scene.Top) }, 300.f, Belt);
	Zones->ApplyChanges();
	if (!TestTrue(TEXT("A way west: through B"), Scene.TryPlan(FMassEntityHandle(2, 1), Preference, East, West, bA, bB) && bB && !bA)) return false;
	Zones->ReleaseLanes(FMassEntityHandle(2, 1));

	// A's flow isn't mandatory: a defiant agent may go against it where that is cheaper than the queue at B; one with no Defiance never
	FCrowdZoneSettings Loose = Belt;
	Loose.bFlowMandatory = false;
	Zones->UpdateCorridor(Scene.ZoneA, { FVector(-500., -300., Scene.Top), FVector(500., -300., Scene.Top) }, 300.f, Loose);
	Zones->ApplyChanges();
	// (the chance is made certain here; by default it is small)
	Choice.AgainstFlowChanceByDefiance = FFloatInterval(0.f, 1.f);
	Choice.AgainstFlowSeconds = 1.f;
	Scene.FloodZone(Scene.ZoneB);
	Preference.Defiance = 1.f;
	Scene.TryPlan(FMassEntityHandle(3, 1), Preference, East, West, bA, bB);
	TestTrue(*FString::Printf(TEXT("Defiant, a queue at B, A not mandatory: against A's flow (A %d, B %d)"), bA, bB), bA && !bB);
	Zones->ReleaseLanes(FMassEntityHandle(3, 1));
	Preference.Defiance = 0.f;
	Scene.TryPlan(FMassEntityHandle(4, 1), Preference, East, West, bA, bB);
	TestTrue(*FString::Printf(TEXT("No Defiance: never against it, through B (A %d, B %d)"), bA, bB), !bA && bB);
	Zones->ReleaseLanes(FMassEntityHandle(4, 1));
	return true;
}

// The same with real Gantry objects: two gantries in a partition, one turned each way. A route never goes through one the wrong way,
// however long the queue at the right one
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesAgainstGantry, "CrowdCrush.Routes.AgainstGantry", CC_TEST_FLAGS)
bool FCrowdCrushRoutesAgainstGantry::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode);
	});
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdZoneSubsystem* Zones = World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Layout editor"), Layout) || !TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
	AActor* Floor = Layout->SpawnObject(Layout->FindObjectType(TEXT("Floor")), FVector(0, 0, 0), 0.f);
	if (!TestNotNull(TEXT("Floor placed"), Floor)) return false;
	Floor->SetActorScale3D(FVector(4., 3., 0.4));
	FVector FloorOrigin, FloorExtent;
	Floor->GetActorBounds(true, FloorOrigin, FloorExtent);
	const double Top{ FloorOrigin.Z + FloorExtent.Z };

	// One gantry carrying agents east (+X) and one west, 4 m apart, in a partition across the floor at X = 0: their passages (1 m) and
	// cabinets (45 cm either side) fill the gap between its pieces
	ACrowdGantry* East = Cast<ACrowdGantry>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Gantry")), FVector(0., -180., Top), 0.f));
	ACrowdGantry* West = Cast<ACrowdGantry>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Gantry")), FVector(0., 180., Top), 180.f));
	if (!TestNotNull(TEXT("Gantries placed"), East) || !TestNotNull(TEXT("... both"), West)) return false;
	// (Y centre, length in m): the floor's far sides, and between the gantries; each reaching a little into the cabinets
	for (const FVector2D Piece : { FVector2D(-887.5, 12.35), FVector2D(0., 1.8), FVector2D(887.5, 12.35) }) {
		AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(0., Piece.X, Top), 0.f);
		if (!TestNotNull(TEXT("Partition placed"), Wall)) return false;
		Wall->SetActorScale3D(FVector(0.2, Piece.Y, 3.));
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!TestNotNull(TEXT("Navigation system"), NavSys)) return false;
	// Ticked by hand (ticking the world draws the layout editor's ImGui panels, which it refuses twice in a frame once an earlier test
	// made its context): the gantries settle and make their zones, the navmesh and the zones follow
	URuntimeNavigationSubsystem* RuntimeNavigation = World->GetSubsystem<URuntimeNavigationSubsystem>();
	if (!TestNotNull(TEXT("Runtime navigation"), RuntimeNavigation)) return false;
	East->Tick(ACrowdLaneZone::SettleTime + 0.1f);
	West->Tick(ACrowdLaneZone::SettleTime + 0.1f);
	for (int32 Frame{}; Frame < 3000; ++Frame) {
		RuntimeNavigation->Tick(0.05f);
		NavSys->Tick(0.05f);
		Zones->Tick(0.05f);
		if (Frame > 40 && NavSys->GetDefaultNavDataInstance() && !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == 2) break;
		FPlatformProcess::Sleep(0.005f);
	}
	if (!TestTrue(TEXT("Navmesh built, two gantry zones"), !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == 2)) return false;
	Zones->ApplyChanges();
	UCrowdLaneSettings* Settings = GetMutableDefault<UCrowdLaneSettings>();
	const float OldRefresh = Settings->RouteChoice.ZoneCostRefreshSeconds;
	Settings->RouteChoice.ZoneCostRefreshSeconds = 100.f;
	ON_SCOPE_EXIT { Settings->RouteChoice.ZoneCostRefreshSeconds = OldRefresh; };

	const int32 EastId{ East->GetZoneId() }, WestId{ West->GetZoneId() };
	const FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
	const FVector Left(-800., 0., Top), Right(800., 0., Top);
	// Whether the last route claimed a lane of the east gantry: it is planned along the gantry (run along: MinStretchOf), not walked through as open floor
	bool bClaimedEast{};
	// The gantries a route from From to To claims
	const auto Through = [&](int32 Agent, const FVector& From, const FVector& To, bool& bEast, bool& bWest) {
		FMassNavMeshCachedPathFragment Cached;
		FMassNavMeshShortPathFragment Short;
		FMassMoveTargetFragment MoveTarget;
		const FMassEntityHandle Handle(Agent, 1);
		const bool bPath{ UBaseControllerProcessor::RequestPath(*World, *NavSys, From, To, 40.f, 180.f, 150.f, Cached, Short, MoveTarget,
			FCrowdLanePreference::Default(), Handle, true, &Preference) };
		bEast = bWest = bClaimedEast = false;
		for (const FCrowdLaneKey& Lane : Zones->GetLaneClaims().LanesOf(Handle)) {
			bClaimedEast |= Lane.ZoneId == EastId;
			bEast |= Lane.ZoneId == EastId;
			bWest |= Lane.ZoneId == WestId;
		}
		// Where it crosses the partition: the east gantry is on the Y < 0 side, the west on the Y > 0 side
		if (Cached.NavPath.IsValid()) {
			const TArray<FNavPathPoint>& Points = Cached.NavPath->GetPathPoints();
			for (int32 i{ 1 }; i < Points.Num(); ++i) {
				const FVector& A = Points[i - 1].Location;
				const FVector& B = Points[i].Location;
				if ((A.X < 0.) == (B.X < 0.)) continue;
				const double Y = FMath::Lerp(A.Y, B.Y, A.X / (A.X - B.X));
				bEast |= Y < 0.;
				bWest |= Y > 0.;
			}
		}
		Zones->ReleaseLanes(Handle);
		return bPath;
	};

	bool bEast{}, bWest{};
	if (!TestTrue(TEXT("East: a path"), Through(1, Left, Right, bEast, bWest))) return false;
	TestTrue(*FString::Printf(TEXT("Going east: the gantry that carries agents east (east %d, west %d)"), bEast, bWest), bEast && !bWest);
	TestTrue(TEXT("Going east: a lane of that gantry is claimed (it is run along, so its lanes and gate apply)"), bClaimedEast);
	TestTrue(TEXT("West: a path"), Through(2, Right, Left, bEast, bWest));
	TestTrue(*FString::Printf(TEXT("Going west: the other (east %d, west %d)"), bEast, bWest), bWest && !bEast);

	// A long queue at the right gantry for it: still not through the other, the wrong way
	for (int32 i{}; i < 40; ++i) Zones->ClaimLanes(FMassEntityHandle(100 + i, 1), { FCrowdLaneClaim{ FCrowdLaneKey{ EastId, 0 }, 1e6 } });
	Through(3, Left, Right, bEast, bWest);
	TestTrue(*FString::Printf(TEXT("Going east, 40 queued at its gantry: never through the west gantry (east %d, west %d)"), bEast, bWest), !bWest);
	for (int32 i{}; i < 40; ++i) Zones->ReleaseLanes(FMassEntityHandle(100 + i, 1));
	return true;
}

// How much of a navmesh polygon and of a step is inside a zone: what both zone filters judge a polygon or a step through a zone by, whichever
// polygon it is in. The thin polygon is one a navmesh tile's edge cut through a gantry's passage on PunggolCoast (2026-12-11): it reaches 6.5 m
// out of the passage, so its centre and the zone's line are both outside it, and searches slipped through the gantry along it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesStepThroughZone, "CrowdCrush.Routes.StepThroughZone", CC_TEST_FLAGS)
bool FCrowdCrushRoutesStepThroughZone::RunTest(const FString& Parameters) {
	// A gantry's passage: 150 cm along Y, 100 cm wide, its line at X = 110
	const TArray<FVector> Line{ FVector(110., -75., 0.), FVector(110., 75., 0.) };
	constexpr float Width{ 100.f };
	constexpr double Floor{ 20. };
	const double Through{ CrowdLaneRouting::ThroughDepthCm(Line) };
	TestEqual(TEXT("Through a 150 cm gantry: a quarter of it deep"), Through, 37.5, 0.01);
	TestEqual(TEXT("Through a long zone: at most MaxGrazeCm deep"), CrowdLaneRouting::ThroughDepthCm({ FVector::ZeroVector, FVector(2000., 0., 0.) }), CrowdLaneRouting::MaxGrazeCm, 0.01);

	const auto Polygon = [](std::initializer_list<FVector2D> Corners) {
		TArray<FVector> Out;
		for (const FVector2D& Corner : Corners) Out.Add(FVector(Corner, 0.));
		return Out;
	};
	const auto Measure = [&](const TArray<FVector>& Corners) { return CrowdLaneRouting::MeasurePolygonInZone(Corners, Line, Width, Floor); };
	const TArray<FVector> Sliver{ Polygon({ { 80., -5. }, { 70., -5. }, { 70., 85. }, { 80., 655. } }) };
	TestFalse(TEXT("The sliver isn't in the zone (its centre and the line are outside it)"), CrowdLaneRouting::IsPolygonInZone(Sliver, FVector(75., 182., 0.), Line, Width, Floor));
	TestTrue(TEXT("... but it overlaps it"), Measure(Sliver).bOverlaps);
	TestEqual(TEXT("... reaching 75 cm in from its north end: through it"), Measure(Sliver).DepthCm, 75., 0.5);
	TestEqual(TEXT("... 10 cm wide across it, narrower than the zone"), Measure(Sliver).AcrossCm, 10., 0.01);
	const CrowdLaneRouting::FPolygonInZone OpenFloor{ Measure(Polygon({ { -500., -400. }, { 700., -400. }, { 700., 400. }, { -500., 400. } })) };
	TestTrue(TEXT("Open floor a zone is painted on: overlaps it, to its middle"), OpenFloor.bOverlaps && OpenFloor.DepthCm >= Through);
	TestTrue(TEXT("... but is far wider than it (not the zone's polygon)"), OpenFloor.AcrossCm > Width);
	TestTrue(TEXT("The passage's own polygon overlaps it"), Measure(Polygon({ { 70., -95. }, { 70., -5. }, { 80., -5. }, { 80., -195. } })).bOverlaps);
	TestFalse(TEXT("The navmesh in front of it doesn't"), Measure(Polygon({ { 0., 120. }, { 200., 120. }, { 200., 600. }, { 0., 600. } })).bOverlaps);
	TestFalse(TEXT("One beside it, only meeting its side, doesn't"), Measure(Polygon({ { 160., -75. }, { 300., -75. }, { 300., 75. }, { 160., 75. } })).bOverlaps);
	TestFalse(TEXT("No polygon (under 3 corners) doesn't"), Measure(Polygon({ { 100., 0. }, { 120., 0. } })).bOverlaps);
	const CrowdLaneRouting::FPolygonInZone Corner{ Measure(Polygon({ { 140., 60. }, { 300., 60. }, { 300., 300. }, { 140., 300. } })) };
	TestTrue(TEXT("A polygon over the corner of its mouth overlaps it"), Corner.bOverlaps);
	TestTrue(TEXT("... but only grazes it"), Corner.DepthCm < Through);
	TestFalse(TEXT("The sliver on another floor: not"), CrowdLaneRouting::MeasurePolygonInZone({ FVector(80., -5., 500.), FVector(70., -5., 500.), FVector(70., 85., 500.),
		FVector(80., 655., 500.) }, Line, Width, Floor).bOverlaps);

	const auto Step = [&](const FVector& A, const FVector& B) { return CrowdLaneRouting::MeasureStepInZone(Line, Width, A, B, Floor); };
	// Down the sliver, out of the passage's south end: 80 cm against the line (from its north end at 75 to -5), all of it inside, 75 cm deep
	const CrowdLaneRouting::FStepInZone Down{ Step(FVector(75., 655., 0.), FVector(75., -5., 0.)) };
	TestEqual(TEXT("Down the sliver: against the line, as far as it is in the zone"), Down.AlongCm, -80., 0.01);
	TestEqual(TEXT("... that part inside"), Down.InsideCm, 80., 0.01);
	TestTrue(TEXT("... through it"), Down.DepthCm >= Through);
	const CrowdLaneRouting::FStepInZone Along{ Step(FVector(110., -300., 0.), FVector(110., 300., 0.)) };
	TestEqual(TEXT("Through it along the line"), Along.AlongCm, 150., 0.01);
	TestEqual(TEXT("... to its middle"), Along.DepthCm, 75., 0.01);
	const CrowdLaneRouting::FStepInZone Across{ Step(FVector(-100., 0., 0.), FVector(300., 0., 0.)) };
	TestEqual(TEXT("Across it: nothing along it"), Across.AlongCm, 0., 0.01);
	TestEqual(TEXT("... while it walks its width in it"), Across.InsideCm, 100., 0.01);
	// Diagonally past its north mouth at 45 degrees, clipping the corner of the passage (from Y 75 to 55 inside): 20 cm along it, 20 cm deep
	const CrowdLaneRouting::FStepInZone Graze{ Step(FVector(200., 155., 0.), FVector(100., 55., 0.)) };
	TestEqual(TEXT("Diagonally past its mouth: along it as much as across"), Graze.AlongCm, -20., 0.01);
	TestTrue(*FString::Printf(TEXT("Diagonally past its mouth: in it a little (%.0f cm)"), Graze.InsideCm), Graze.InsideCm > 0.);
	TestTrue(*FString::Printf(TEXT("... but only grazing it (%.0f cm deep)"), Graze.DepthCm), Graze.DepthCm < Through);
	TestEqual(TEXT("Beside it: not in it"), Step(FVector(200., -300., 0.), FVector(200., 300., 0.)).InsideCm, 0., 0.01);
	TestEqual(TEXT("On another floor: not in it"), Step(FVector(110., -300., 500.), FVector(110., 300., 500.)).InsideCm, 0., 0.01);
	TestEqual(TEXT("A point, no step: nothing"), Step(FVector(110., 0., 0.), FVector(110., 0., 0.)).InsideCm, 0., 0.01);
	// An escalator's line climbs: a step on the ramp is on its floor, one on the floor under its top end isn't
	const TArray<FVector> Ramp{ FVector(0., 0., 0.), FVector(1000., 0., 600.) };
	TestEqual(TEXT("Up the ramp: along it"), CrowdLaneRouting::MeasureStepInZone(Ramp, 200.f, FVector(400., 0., 240.), FVector(600., 0., 360.), Floor).AlongCm, 200., 0.01);
	TestEqual(TEXT("Under its top end: not in it"), CrowdLaneRouting::MeasureStepInZone(Ramp, 200.f, FVector(900., 0., 0.), FVector(700., 0., 0.), Floor).InsideCm, 0., 0.01);
	return true;
}

// PunggolCoast as saved (2026-12-11: four of the west bank's six gantries carrying agents out, north): going south through the bank from north of
// it, and the way in from the west exit to a platform door, a route never goes through a gantry against its flow: an agent's own cost search
// (smart pathing) and, with smart pathing off, the way round zones (FCrowdZoneQueryFilter; through the bank only). Both slipped through the north-bound Gantry_6 along a
// thin polygon a navmesh tile's edge cut in its passage; the route check refused each route, and every agent entering from the west exit retried
// for ever. Tied to the team's station (the queries are where its west bank's gantries are), so skipped with a warning when it is missing, and
// it warns when the navmesh no longer cuts such a polygon there (it then no longer checks this case)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesStationGantryBank, "CrowdCrush.Routes.StationGantryBank", CC_TEST_FLAGS)
bool FCrowdCrushRoutesStationGantryBank::RunTest(const FString& Parameters) {
	const FString Station{ FPaths::ProjectDir() / TEXT("StationLayouts/PunggolCoast.json") };
	if (!FPaths::FileExists(Station)) {
		AddWarning(TEXT("PunggolCoast.json is missing: nothing to check"));
		return true;
	}
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode);
	});
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdZoneSubsystem* Zones = World->GetSubsystem<UCrowdZoneSubsystem>();
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!TestNotNull(TEXT("Layout editor"), Layout) || !TestNotNull(TEXT("Zone subsystem"), Zones) || !TestNotNull(TEXT("Navigation system"), NavSys)) return false;
	FString Message;
	if (!TestTrue(TEXT("The station loads"), FLayoutSaveLoad::LoadFromFile(*Layout, Station, Message))) return false;
	if (!TestTrue(TEXT("Navmesh built, every zone made"), CrowdCrushTests::BuildNavAndZones(*World))) return false;

	// The west bank: the gantries on the concourse west of the middle; the queries go south through it from 2.5 m north of each, and from the west exit
	TArray<ACrowdGantry*> Bank;
	for (ACrowdGantry* Gantry : TActorRange<ACrowdGantry>(World)) {
		if (Gantry->GetActorLocation().X < 0. && Gantry->GetActorLocation().Z > 300.) Bank.Add(Gantry);
	}
	if (!TestTrue(TEXT("The west bank's gantries"), Bank.Num() >= 2)) return false;
	TArray<int32> BankZones;
	for (const ACrowdGantry* Gantry : Bank) BankZones.Add(Gantry->GetZoneId());

	// The case this checks: a polygon going through a bank gantry that isn't in it (as FCrowdNavPolygon::GoesThrough judges it, which is CrowdSim's own)
	const TSharedRef<const FCrowdZoneCostSnapshot> Snapshot{ Zones->GetZoneCostSnapshot() };
	bool bSliver{ false };
	if (const ARecastNavMesh* NavMesh = Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance())) {
		for (const FCrowdZoneCost& Zone : Snapshot->Zones) {
			if (!BankZones.Contains(Zone.ZoneId)) continue;
			TArray<FNavPoly> Polys;
			NavMesh->GetPolysInBox(Zone.Bounds, Polys);
			for (const FNavPoly& Poly : Polys) {
				TArray<FVector> Corners;
				NavMesh->GetPolyVerts(Poly.Ref, Corners);
				const CrowdLaneRouting::FPolygonInZone Inside{ CrowdLaneRouting::MeasurePolygonInZone(Corners, Zone.CentreLine, Zone.Width, Snapshot->FloorTolerance) };
				bSliver |= !CrowdLaneRouting::IsPolygonInZone(Corners, Poly.Center, Zone.CentreLine, Zone.Width, Snapshot->FloorTolerance)
					&& Inside.AcrossCm <= Zone.Width && Inside.DepthCm >= CrowdLaneRouting::ThroughDepthCm(Zone.CentreLine);
			}
		}
	}
	if (!bSliver) AddWarning(TEXT("No polygon goes through a west bank gantry without being in it any more: this no longer checks the slip"));

	TArray<TPair<FVector, FVector>> Queries;
	for (const ACrowdGantry* Gantry : Bank) {
		const FVector At{ Gantry->GetActorLocation() };
		Queries.Add({ At + FVector(0., 250., 10.), At + FVector(0., -300., 10.) });
	}
	// From the west exit to a platform door: only by an agent's own costs. The shortest path takes the up escalator and then each north-bound
	// gantry in turn, more zones to go round than a route may (MaxClosedZonesPerRoute)
	const TPair<FVector, FVector> FromWestExit{ FVector(-6802., 2791., 1110.), FVector(-4500., 500., 10.) };
	const FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
	UCrowdLaneSettings* Settings = GetMutableDefault<UCrowdLaneSettings>();
	const bool bOldEnabled{ Settings->RouteChoice.bEnabled };
	ON_SCOPE_EXIT { Settings->RouteChoice.bEnabled = bOldEnabled; };
	for (const bool bSmartPathing : { true, false }) {
		Settings->RouteChoice.bEnabled = bSmartPathing;
		TArray<TPair<FVector, FVector>> These{ Queries };
		if (bSmartPathing) These.Add(FromWestExit);
		for (const TPair<FVector, FVector>& Query : These) {
			FCrowdRouteExplanation Explained;
			UBaseControllerProcessor::ExplainPath(*World, *NavSys, Query.Key, Query.Value, 40.f, 180.f, Preference, Explained);
			const FString From{ FString::Printf(TEXT("%s from %s"), bSmartPathing ? TEXT("Smart pathing") : TEXT("Shortest path"), *Query.Key.ToCompactString()) };
			if (!TestTrue(*FString::Printf(TEXT("%s: a route"), *From), Explained.bReached)) continue;
			TestTrue(*FString::Printf(TEXT("%s: through a gantry"), *From), Explained.ZoneRuns.ContainsByPredicate([&](const FCrowdRouteZoneRun& Run) { return BankZones.Contains(Run.ZoneId); }));
			for (const FCrowdRouteZoneRun& Run : Explained.ZoneRuns) {
				TestFalse(*FString::Printf(TEXT("%s: never through a zone against its mandatory flow (zone %d)"), *From, Run.ZoneId), Run.bAgainstFlow && Run.bFlowMandatory);
			}
		}
	}
	return true;
}

// After a zone it goes along (an escalator), the rest of an agent's route is searched again from the zone's exit: with the agent's own costs,
// not the shortest path's, which goes straight through a gantry against its flow. Here the shortest way east after the escalator is through a
// wrong-way gantry; the way round is a gap beside it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesTailKeepsOut, "CrowdCrush.Routes.TailKeepsOut", CC_TEST_FLAGS)
bool FCrowdCrushRoutesTailKeepsOut::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode);
	});
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdZoneSubsystem* Zones = World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Layout editor"), Layout) || !TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
	AActor* Floor = Layout->SpawnObject(Layout->FindObjectType(TEXT("Floor")), FVector(0, 0, 0), 0.f);
	if (!TestNotNull(TEXT("Floor placed"), Floor)) return false;
	Floor->SetActorScale3D(FVector(4., 3., 0.4));
	FVector FloorOrigin, FloorExtent;
	Floor->GetActorBounds(true, FloorOrigin, FloorExtent);
	const double Top{ FloorOrigin.Z + FloorExtent.Z };

	// A first partition at X = 0 with one way through: a belted one-way zone (an escalator) east at Y = -300, between two walls
	FCrowdZoneSettings Belt;
	Belt.Flow = ECrowdLaneFlow::OneWay;
	Belt.BeltCmPerSecond = 75.f;
	Zones->AddCorridor({ FVector(-500., -300., Top), FVector(500., -300., Top) }, 300.f, Belt);
	const auto Wall = [&](double X, double Y, double LengthAlongX, double LengthAlongY) {
		AActor* Placed = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(X, Y, Top), 0.f);
		if (Placed) Placed->SetActorScale3D(FVector(LengthAlongX / 100., LengthAlongY / 100., 3.));
		return Placed != nullptr;
	};
	bool bWalls{ true };
	for (const double Y : { -470., -130. }) bWalls &= Wall(0., Y, 1400., 20.);
	for (const FVector2D Piece : { FVector2D(-985., 10.3), FVector2D(0., 2.6), FVector2D(985., 10.3) }) bWalls &= Wall(0., Piece.X, 20., Piece.Y * 100.);
	// A second at X = 1400: a gantry carrying agents west at Y = -300 (its cabinets reach -395 and -205), and a 4 m gap at Y 300 to 700
	ACrowdGantry* West = Cast<ACrowdGantry>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Gantry")), FVector(1400., -300., Top), 180.f));
	if (!TestNotNull(TEXT("Gantry placed"), West)) return false;
	for (const FVector2D Piece : { FVector2D(-947.5, 11.15), FVector2D(45., 5.1), FVector2D(1102., 8.05) }) bWalls &= Wall(1400., Piece.X, 20., Piece.Y * 100.);
	if (!TestTrue(TEXT("Walls placed"), bWalls)) return false;

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	URuntimeNavigationSubsystem* RuntimeNavigation = World->GetSubsystem<URuntimeNavigationSubsystem>();
	if (!TestNotNull(TEXT("Navigation system"), NavSys) || !TestNotNull(TEXT("Runtime navigation"), RuntimeNavigation)) return false;
	West->Tick(ACrowdLaneZone::SettleTime + 0.1f);
	for (int32 Frame{}; Frame < 3000; ++Frame) {
		RuntimeNavigation->Tick(0.05f);
		NavSys->Tick(0.05f);
		Zones->Tick(0.05f);
		if (Frame > 40 && NavSys->GetDefaultNavDataInstance() && !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == 2) break;
		FPlatformProcess::Sleep(0.005f);
	}
	if (!TestTrue(TEXT("Navmesh built, two zones"), !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == 2)) return false;
	Zones->ApplyChanges();
	UCrowdLaneSettings* Settings = GetMutableDefault<UCrowdLaneSettings>();
	const float OldRefresh = Settings->RouteChoice.ZoneCostRefreshSeconds;
	Settings->RouteChoice.ZoneCostRefreshSeconds = 100.f;
	ON_SCOPE_EXIT { Settings->RouteChoice.ZoneCostRefreshSeconds = OldRefresh; };

	FMassNavMeshCachedPathFragment Cached;
	FMassNavMeshShortPathFragment Short;
	FMassMoveTargetFragment MoveTarget;
	const FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
	if (!TestTrue(TEXT("A path east"), UBaseControllerProcessor::RequestPath(*World, *NavSys, FVector(-1200., -300., Top), FVector(1800., -300., Top), 40.f, 180.f, 150.f,
		Cached, Short, MoveTarget, FCrowdLanePreference::Default(), FMassEntityHandle(1, 1), true, &Preference))) return false;
	if (!TestTrue(TEXT("It has a route"), Cached.Corridor.IsValid() && Cached.NavPath.IsValid())) return false;
	TestTrue(TEXT("It goes along the escalator (one zone's lane claimed)"), !Zones->GetLaneClaims().LanesOf(FMassEntityHandle(1, 1)).IsEmpty());

	// Where the route (the corridor the agent steers along) crosses the second partition: in the gap, never through the gantry
	TArray<FVector> RoutePoints;
	for (const FNavCorridorPortal& Portal : Cached.Corridor->Portals) RoutePoints.Add(Portal.Location);
	int32 Crossings{};
	for (int32 i{ 1 }; i < RoutePoints.Num(); ++i) {
		if ((RoutePoints[i - 1].X < 1400.) == (RoutePoints[i].X < 1400.)) continue;
		++Crossings;
		const double Y = FMath::Lerp(RoutePoints[i - 1].Y, RoutePoints[i].Y, (1400. - RoutePoints[i - 1].X) / (RoutePoints[i].X - RoutePoints[i - 1].X));
		TestTrue(*FString::Printf(TEXT("The route crosses the second partition in the gap, not through the wrong-way gantry (at Y %.0f)"), Y), Y > 250.);
	}
	TestTrue(TEXT("It crosses the second partition"), Crossings >= 1);
	Zones->ReleaseLanes(FMassEntityHandle(1, 1));
	return true;
}

// Which navmesh polygons are in a zone: its centre is, or its line runs through it and it is small (a passage's polygon, whose centre can
// be outside the zone), not a big open one the line crosses; and on its floor
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesPolygonInZone, "CrowdCrush.Routes.PolygonInZone", CC_TEST_FLAGS)
bool FCrowdCrushRoutesPolygonInZone::RunTest(const FString& Parameters) {
	const TArray<FVector> Line{ FVector(0., 0., 0.), FVector(1000., 0., 0.) };
	const auto Square = [](double X0, double Y0, double X1, double Y1, bool bReversed) {
		TArray<FVector> Corners{ FVector(X0, Y0, 0.), FVector(X1, Y0, 0.), FVector(X1, Y1, 0.), FVector(X0, Y1, 0.) };
		if (bReversed) Algo::Reverse(Corners);
		return Corners;
	};
	const auto In = [&](const TArray<FVector>& Corners, double CentreZ = 0.) {
		FVector Centre{ FVector::ZeroVector };
		for (const FVector& C : Corners) Centre += C / double(Corners.Num());
		Centre.Z = CentreZ;
		return CrowdLaneRouting::IsPolygonInZone(Corners, Centre, Line, 100.f, 20.);
	};
	for (const bool bReversed : { false, true }) {
		TestTrue(TEXT("Its centre in the zone"), In(Square(400., -300., 600., 300., bReversed)));
		TestTrue(TEXT("Its centre outside, the line through it (a passage's polygon reaching past the zone)"), In(Square(250., -200., 750., 400., bReversed)));
		TestFalse(TEXT("Beside the zone: not"), In(Square(200., 200., 800., 400., bReversed)));
		TestFalse(TEXT("A big open polygon the line crosses: not"), In(Square(-2000., -2000., 3000., 3000., bReversed)));
	}
	TestFalse(TEXT("On another floor: not"), In(Square(400., -300., 600., 300., false), 500.));
	return true;
}

// BuildRoute's check after planning: a corridor going against a mandatory one-way zone's flow is found; one going with it, or backing
// out of it a little, is not
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesFlowGuard, "CrowdCrush.Routes.FlowGuard", CC_TEST_FLAGS)
bool FCrowdCrushRoutesFlowGuard::RunTest(const FString& Parameters) {
	FTwoEscalators Scene;
	if (!Scene.Build(*this)) return false;
	const auto Along = [&](double FromX, double ToX) {
		FNavCorridor Corridor;
		for (const double X : { FromX, (FromX + ToX) * 0.5, ToX }) {
			FNavCorridorPortal Portal;
			Portal.Location = FVector(X, -300., Scene.Top);
			Corridor.Portals.Add(Portal);
		}
		return Scene.Zones->FindCorridorAgainstFlow(Corridor);
	};
	// Both zones carry agents east (+X)
	TestEqual(TEXT("With the flow: none"), Along(-400., 400.), int32(INDEX_NONE));
	TestEqual(TEXT("Against it, through the zone: found"), Along(400., -400.), Scene.ZoneA);
	TestEqual(TEXT("Backing out of it a little (under ZoneBackOutCm): none"), Along(100., 100. - 0.5 * Scene.Settings->RouteChoice.ZoneBackOutCm), int32(INDEX_NONE));
	TestEqual(TEXT("Further than that: found"), Along(100., 100. - 2. * Scene.Settings->RouteChoice.ZoneBackOutCm), Scene.ZoneA);
	TestEqual(TEXT("Nowhere near a zone: none"), Along(-1500., -1000.), int32(INDEX_NONE));
	return true;
}

// A planned route that goes against a mandatory flow is planned again round that zone, and where there is no way round there is no route
// (never a plain path through the zone, and no lane claims left): both belts carry agents east and the partition leaves them the only way
// from the east side to the west
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesNoWayRound, "CrowdCrush.Routes.NoWayRound", CC_TEST_FLAGS)
bool FCrowdCrushRoutesNoWayRound::RunTest(const FString& Parameters) {
	FTwoEscalators Scene;
	if (!Scene.Build(*this)) return false;
	const FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
	const FMassEntityHandle Agent(7, 1);
	bool bA{}, bB{};
	const bool bPath{ Scene.TryPlan(Agent, Preference, FVector(800., -300., Scene.Top), FVector(-800., -300., Scene.Top), bA, bB) };
	TestFalse(*FString::Printf(TEXT("West through two eastbound belts: no route through either (path %d, A %d, B %d)"), bPath, bA, bB), bA || bB);
	TestTrue(TEXT("... and no lane claims left"), Scene.Zones->GetLaneClaims().LanesOf(Agent).IsEmpty());
	// East, with the flow, still works
	TestTrue(TEXT("East: a route"), Scene.TryPlan(Agent, Preference, FVector(-800., -300., Scene.Top), FVector(800., -300., Scene.Top), bA, bB));
	TestTrue(TEXT("East: along a belt"), bA || bB);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
