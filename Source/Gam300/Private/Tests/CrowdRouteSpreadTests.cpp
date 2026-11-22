// Automation test for how a crowd spreads over parallel ways (smart pathing): agents planning together all start by the nearer of two
// escalators; how many of them use the further one is what is measured. Counts go to the log (grep "SpreadTest").

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BaseControllerProcessor.h"
#include "CrowdLaneSettings.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneSubsystem.h"
#include "LayoutEditorSystem.h"
#include "MassNavMeshNavigationFragments.h"
#include "Misc/ScopeExit.h"
#include "NavigationSystem.h"
#include "RuntimeNavigationSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogSpreadTest, Log, All);

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesSpread, "CrowdCrush.Routes.Spread", CC_TEST_FLAGS)
bool FCrowdCrushRoutesSpread::RunTest(const FString& Parameters) {
	// Two parallel belted one-way zones (escalators without their ramps), each between two walls, 6 m apart, in a partition across the floor:
	// the only ways are through A or through B. A crowd arrives in front of A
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

	FCrowdZoneSettings Belt;
	Belt.Flow = ECrowdLaneFlow::OneWay;
	Belt.BeltCmPerSecond = 75.f;
	const int32 ZoneA = Zones->AddCorridor({ FVector(-500., -300., Top), FVector(500., -300., Top) }, 300.f, Belt);
	const int32 ZoneB = Zones->AddCorridor({ FVector(-500., 300., Top), FVector(500., 300., Top) }, 300.f, Belt);
	for (const double Y : { -470., -130., 130., 470. }) {
		AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(0., Y, Top), 0.f);
		if (!TestNotNull(TEXT("Wall placed"), Wall)) return false;
		Wall->SetActorScale3D(FVector(14., 0.2, 3.));
	}
	// A partition across the floor between the two corridors' mouths (and outside them): the only ways through are the corridors
	for (const FVector2D Piece : { FVector2D(-985., 10.3), FVector2D(0., 2.6), FVector2D(985., 10.3) }) {
		AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(0., Piece.X, Top), 0.f);
		if (!TestNotNull(TEXT("Partition placed"), Wall)) return false;
		Wall->SetActorScale3D(FVector(0.2, Piece.Y, 3.));
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	URuntimeNavigationSubsystem* RuntimeNavigation = World->GetSubsystem<URuntimeNavigationSubsystem>();
	if (!TestNotNull(TEXT("Navigation system"), NavSys) || !TestNotNull(TEXT("Runtime navigation"), RuntimeNavigation)) return false;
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
	Settings->RouteChoice.ZoneCostRefreshSeconds = 100.f;  // looked at again whenever lanes are claimed
	ON_SCOPE_EXIT { Settings->RouteChoice.ZoneCostRefreshSeconds = OldRefresh; };

	for (const int32 Crowd : { 10, 30, 60, 120 }) {
		FRandomStream Random(11);
		int32 InA{}, InB{}, Round{};
		for (int32 i{}; i < Crowd; ++i) {
			FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
			Preference.PerceptionNoise = Settings->RouteChoice.PerceptionNoiseByCuriosity.Max * Random.FRand();
			Preference.Seed = 100 + i;
			Preference.bMayWalkOnBelts = Random.FRand() < 0.3f;
			const FMassEntityHandle Agent(1000 + i, 1);
			const FVector Start(-800., -300. + Random.FRandRange(-100., 100.), Top);
			FMassNavMeshCachedPathFragment Cached;
			FMassNavMeshShortPathFragment Short;
			FMassMoveTargetFragment MoveTarget;
			if (!UBaseControllerProcessor::RequestPath(*World, *NavSys, Start, FVector(800., -300., Top), 40.f, 180.f, 150.f,
				Cached, Short, MoveTarget, FCrowdLanePreference::Default(), Agent, true, &Preference)) {
				AddError(TEXT("RequestPath found no path"));
				return false;
			}
			bool bA{}, bB{};
			for (const FCrowdLaneKey& Lane : Zones->GetLaneClaims().LanesOf(Agent)) {
				bA |= Lane.ZoneId == ZoneA;
				bB |= Lane.ZoneId == ZoneB;
			}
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

#endif // WITH_DEV_AUTOMATION_TESTS
