#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdCrushTestHelpers.h"
#include "CrowdRoutePreference.h"
#include "CrowdLaneClaims.h"
#include "CrowdLaneRouting.h"
#include "CrowdLaneSettings.h"
#include "CrowdRouteChoice.h"
#include "CrowdZoneCostSnapshot.h"
#include "CrowdZoneSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogSnapshotPerf, Log, All);

// What smart pathing's cost snapshot costs to make (UCrowdZoneSubsystem::GetZoneCostSnapshot): it is made again whenever an agent
// claims or releases lanes, which is about every plan, so with many zones and many plans a second this is the cost that matters.
// Zones of the three kinds a station has: a gantry (one at a time), a belted one-way (escalator) and a plain two-way corridor
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesSnapshotPerformance, "CrowdCrush.Routes.SnapshotPerformance", CC_TEST_FLAGS)
bool FCrowdCrushRoutesSnapshotPerformance::RunTest(const FString& Parameters) {
	for (const int32 Count : { 10, 40, 160 }) {
		CrowdCrushTests::FTestWorld TestWorld;
		UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
		if (!TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
		TArray<int32> Ids;
		for (int32 i{}; i < Count; ++i) {
			FCrowdZoneSettings Settings;
			float Width{ 380.f };
			switch (i % 3) {
			case 0:
				Settings.Flow = ECrowdLaneFlow::OneWay;
				Settings.MaxAgentsInside = 1;
				Width = 120.f;
				break;
			case 1:
				Settings.Flow = ECrowdLaneFlow::OneWay;
				Settings.BeltCmPerSecond = 50.f;
				Width = 200.f;
				break;
			default: break;
			}
			const double Y{ double(i) * 700. };
			Ids.Add(Zones->AddCorridor({ FVector(0., Y, 0.), FVector(1000., Y, 0.) }, Width, Settings));
		}
		Zones->ApplyChanges();
		if (!TestEqual(TEXT("Every zone was made"), Zones->GetNumZones(), Count)) return false;

		// One plan: an agent claims a lane (the snapshot is stale) and the next search asks for it. The best of several rounds: the first
		// pays for the allocator
		constexpr int32 Plans{ 60 };
		double BestMs{ 1e9 };
		// Each claim must make a new snapshot (else this times nothing)
		int32 Rebuilt{};
		// (kept alive: a freed one's address could be handed to the next)
		TSharedPtr<const FCrowdZoneCostSnapshot> Last;
		for (int32 Round{}; Round < 4; ++Round) {
			const double Start{ FPlatformTime::Seconds() };
			for (int32 Plan{}; Plan < Plans; ++Plan) {
				Zones->ClaimLanes(FMassEntityHandle(Plan + 1, 1), { FCrowdLaneClaim{ FCrowdLaneKey{ Ids[Plan % Count], 0 }, 1e6 } });
				const TSharedRef<const FCrowdZoneCostSnapshot> Snapshot{ Zones->GetZoneCostSnapshot() };
				if (Snapshot->Zones.Num() != Count) AddError(TEXT("The snapshot lost zones"));
				if (Snapshot != Last) ++Rebuilt;
				Last = Snapshot;
			}
			BestMs = FMath::Min(BestMs, (FPlatformTime::Seconds() - Start) * 1000. / Plans);
		}
		// What each agent's path search then pays per plan for judging the zones, the work of FCrowdAgentCostFilter's constructor repeated here
		// (the filter itself needs a navmesh): every zone judged both ways, its misjudging, its vision and whether the agent stands in it. The
		// snapshot is shared, this is per plan
		{
			const TSharedRef<const FCrowdZoneCostSnapshot> Snapshot{ Zones->GetZoneCostSnapshot() };
			const FCrowdRouteChoiceTuning& Choice{ UCrowdLaneSettings::Get().RouteChoice };
			const FCrowdRoutePreference Preference{ FCrowdRoutePreference::Default() };
			const FVector Origin{ 500., 0., 0. };
			double SetUpMs{ 1e9 };
			double Sink{};
			for (int32 Round{}; Round < 4; ++Round) {
				const double Start{ FPlatformTime::Seconds() };
				for (int32 Plan{}; Plan < Plans; ++Plan) {
					for (const FCrowdZoneCost& Zone : Snapshot->Zones) {
						const double Noise{ CrowdRouteChoice::NoiseFactor(Plan, Zone.ZoneId, 0.1) };
						const double Seen{ CrowdRouteChoice::Visibility(FMath::Sqrt(Zone.Bounds.ComputeSquaredDistanceToPoint(Origin)), Choice) };
						Sink += CrowdLaneRouting::IsInZone(Zone.CentreLine, Zone.Width, Origin, Snapshot->FloorTolerance) ? 1. : 0.;
						for (int32 Way{}; Way < 2; ++Way) Sink += CrowdRouteChoice::JudgeZoneWay(Zone, Way, false, Preference, Choice, Noise, Seen).WaitSeconds;
					}
				}
				SetUpMs = FMath::Min(SetUpMs, (FPlatformTime::Seconds() - Start) * 1000. / Plans);
			}
			UE_LOG(LogSnapshotPerf, Display, TEXT("SnapshotPerf %3d zones: %.3f ms to judge the zones for one agent (checksum %.1f)"), Count, SetUpMs, Sink);
			TestTrue(*FString::Printf(TEXT("%d zones: judging the zones for an agent costs under 5 ms (%.3f ms)"), Count, SetUpMs), SetUpMs < 5.);
		}
		TestTrue(*FString::Printf(TEXT("%d zones: every claim made a new snapshot (%d of %d rounds' plans)"), Count, Rebuilt, 4 * Plans), Rebuilt > 3 * Plans);
		UE_LOG(LogSnapshotPerf, Display, TEXT("SnapshotPerf %3d zones: %.3f ms per rebuild"), Count, BestMs);
		TestTrue(*FString::Printf(TEXT("%d zones: a rebuild costs under 5 ms (%.3f ms)"), Count, BestMs), BestMs < 5.);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
