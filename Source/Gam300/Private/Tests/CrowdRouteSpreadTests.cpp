// Automation test for how a crowd spreads over parallel ways (smart pathing): agents planning together all start by the nearer of two
// escalators; how many of them use the further one is what is measured. Counts go to the log (grep "SpreadTest").

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BaseControllerProcessor.h"
#include "CrowdDestinationChoice.h"
#include "CrowdLaneSettings.h"
#include "CrowdRouteChoice.h"
#include "CrowdRoutePreference.h"
#include "HAL/PlatformTime.h"
#include "CrowdZoneCostSnapshot.h"
#include "CrowdZoneSubsystem.h"
#include "LayoutEditorSystem.h"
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
			FMassNavMeshCachedPathFragment Cached;
			FMassNavMeshShortPathFragment Short;
			FMassMoveTargetFragment MoveTarget;
			if (!UBaseControllerProcessor::RequestPath(*World, *NavSys, Start, FVector(800., -300., Top), 40.f, 180.f, 150.f,
				Cached, Short, MoveTarget, FCrowdLanePreference::Default(), Agent, true, &Preference)) {
				Test.AddError(TEXT("RequestPath found no path"));
				return false;
			}
			bOutA = bOutB = false;
			for (const FCrowdLaneKey& Lane : Zones->GetLaneClaims().LanesOf(Agent)) {
				bOutA |= Lane.ZoneId == ZoneA;
				bOutB |= Lane.ZoneId == ZoneB;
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
	const FCrowdRouteChoiceTuning Tuning;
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
	Zone.Ways[1].bOpen = false;
	TestTrue(TEXT("A way that stays closed costs its penalty"), CrowdRouteChoice::ExpectedEntrySeconds(Zone, 1, false, Preference, Tuning, 1.) >= double(Tuning.ClosedWaySeconds));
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

#endif // WITH_DEV_AUTOMATION_TESTS
