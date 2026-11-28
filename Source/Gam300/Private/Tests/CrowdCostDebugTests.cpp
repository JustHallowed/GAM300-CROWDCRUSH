#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdCostDebug.h"
#include "CrowdCrushTestHelpers.h"
#include "CrowdLaneClaims.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneSubsystem.h"
#include "HAL/IConsoleManager.h"

// The cost debug view (crowd.debug.costs): the colours of a wait, an agent's route line, and drawing the zones with the view on
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesCostDebug, "CrowdCrush.Routes.CostDebug", CC_TEST_FLAGS)
bool FCrowdCrushRoutesCostDebug::RunTest(const FString& Parameters) {
	const FColor None{ CrowdCostDebug::WaitColor(0., 5., 20.) }, Warn{ CrowdCostDebug::WaitColor(5., 5., 20.) },
		Long{ CrowdCostDebug::WaitColor(20., 5., 20.) }, Longer{ CrowdCostDebug::WaitColor(500., 5., 20.) };
	TestTrue(TEXT("No wait is green"), None.G > None.R);
	TestTrue(TEXT("The warning wait is yellow (red and green both high)"), Warn.R > 150 && Warn.G > 150);
	TestTrue(TEXT("The alarm wait is red"), Long.R > Long.G && Long.R > 200);
	TestTrue(TEXT("Longer waits stay red"), Longer == Long);

	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
	FCrowdZoneSettings Gantry;
	Gantry.Flow = ECrowdLaneFlow::OneWay;
	Gantry.MaxAgentsInside = 1;
	const int32 Zone = Zones->AddCorridor({ FVector(0., 0., 0.), FVector(1000., 0., 0.) }, 120.f, Gantry);
	Zones->ApplyChanges();
	const FMassEntityHandle Agent(1, 1);
	FCrowdRoutePreference Preference;
	Preference.WaitWeight = 1.5f;
	TestTrue(TEXT("An agent with no route heads into no zone"), Zones->DescribeRouteCosts(Agent, FVector(500., 0., 0.), Preference).Contains(TEXT("no zone")));
	Zones->ClaimLanes(Agent, { FCrowdLaneClaim{ FCrowdLaneKey{ Zone, 0 }, 1e6 } });
	const FString Line = Zones->DescribeRouteCosts(Agent, FVector(500., 0., 0.), Preference);
	TestTrue(TEXT("Its weights are in the line"), Line.Contains(TEXT("wait 1.5")));
	TestTrue(*FString::Printf(TEXT("The zone it heads into is in the line (%s)"), *Line), Line.Contains(FString::Printf(TEXT("Z%d "), Zone)));

	// With the view on a tick draws the zones (nothing to see without a player's HUD: this only checks it runs)
	IConsoleVariable* View = IConsoleManager::Get().FindConsoleVariable(TEXT("crowd.debug.costs"));
	if (!TestNotNull(TEXT("The console variable exists"), View)) return false;
	View->Set(1);
	TestEqual(TEXT("The view reads the variable"), CrowdCostDebug::Mode(), 1);
	Zones->DrawCostDebug();
	View->Set(0);
	TestEqual(TEXT("...and off again"), CrowdCostDebug::Mode(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
