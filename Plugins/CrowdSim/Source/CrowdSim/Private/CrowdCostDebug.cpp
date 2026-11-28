#include "CrowdCostDebug.h"

#include "CrowdLaneSettings.h"
#include "CrowdLaneTuning.h"
#include "CrowdRouteChoice.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneCostSnapshot.h"
#include "CrowdZoneSubsystem.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

namespace CrowdCostDebug {
#if !UE_BUILD_SHIPPING
	TAutoConsoleVariable<int32> CVarCostDebug(
		TEXT("crowd.debug.costs"), 0,
		TEXT("Smart pathing cost view. 1 = each zone along its line, coloured by the wait an average agent has getting in, with what the ")
		TEXT("path search sees there. 2 = also agents near the camera: their weights and the wait they expect at the zones on their routes."),
		ECVF_Default);
#endif

	// A wait this long (s) is yellow, and this long red
	constexpr double YellowAtSeconds{ 5. };
	constexpr double RedAtSeconds{ 20. };
	// The zone's line is drawn just above the floor, its label above the middle of it (cm)
	constexpr double LineLift{ 20. };
	constexpr double LabelLift{ 200. };
	constexpr float LineThickness{ 6.f };
	// A closed way (never open to the agent)
	const FColor ClosedColor{ 90, 90, 90 };
}

int32 CrowdCostDebug::Mode() {
#if !UE_BUILD_SHIPPING
	return CVarCostDebug.GetValueOnGameThread();
#else
	return 0;
#endif
}

FColor CrowdCostDebug::WaitColor(double WaitSeconds, double YellowAt, double RedAt) {
	const FLinearColor Green{ 0.1f, 0.8f, 0.2f }, Yellow{ 0.95f, 0.85f, 0.1f }, Red{ 0.95f, 0.15f, 0.1f };
	if (WaitSeconds <= 0.) return Green.ToFColor(true);
	if (WaitSeconds <= YellowAt) return FLinearColor::LerpUsingHSV(Green, Yellow, float(WaitSeconds / FMath::Max(YellowAt, UE_SMALL_NUMBER))).ToFColor(true);
	const double Over{ (WaitSeconds - YellowAt) / FMath::Max(RedAt - YellowAt, UE_SMALL_NUMBER) };
	return FLinearColor::LerpUsingHSV(Yellow, Red, float(FMath::Clamp(Over, 0., 1.))).ToFColor(true);
}

void UCrowdZoneSubsystem::DrawCostDebug() {
#if !UE_BUILD_SHIPPING
	if (CrowdCostDebug::Mode() <= 0) return;
	UWorld* World{ GetWorld() };
	if (!World) return;
	const FCrowdRouteChoiceTuning& Choice{ UCrowdLaneSettings::Get().RouteChoice };
	// The zones as the searches see them now (not made again for the claims since: a look only reads; it still comes with the normal
	// refresh, and so does the search's)
	const TSharedRef<const FCrowdZoneCostSnapshot> Snapshot{ GetZoneCostSnapshot(true) };
	// An average agent: every weight 1, no misjudging, seeing everything
	const FCrowdRoutePreference Average{ FCrowdRoutePreference::Default() };

	for (const FCrowdZoneCost& Zone : Snapshot->Zones) {
		if (Zone.CentreLine.Num() < 2) continue;
		FString Label{ FString::Printf(TEXT("Zone %d%s"), Zone.ZoneId, Zone.bFlowMandatory ? TEXT("") : TEXT(" (flow not mandatory)")) };
		// The line is coloured by the way that is open and waits least
		double Best{ TNumericLimits<double>::Max() };
		for (int32 Way{}; Way < 2; ++Way) {
			const FCrowdZoneCost::FWay& ZoneWay{ Zone.Ways[Way] };
			const CrowdRouteChoice::FWayJudgement Judged{ CrowdRouteChoice::JudgeZoneWay(Zone, Way, false, Average, Choice, 1., 1.) };
			Label += FString::Printf(TEXT("\n%s "), Way == 0 ? TEXT("->") : TEXT("<-"));
			// Not open and not about to be: against a one-way flow, or no lane goes that way in a zone only lanes may go through. Either
			// way an average agent (Defiance 0) never takes it
			if (Judged.bForbidden) {
				Label += TEXT("closed to an average agent (against its flow, or no lane)");
				continue;
			}
			if (!ZoneWay.bOpen) Label += TEXT("closed for now, ");
			Label += FString::Printf(TEXT("wait %.1fs, load walk %.0f stand %.0f"), Judged.WaitSeconds, ZoneWay.WalkLoad, ZoneWay.StandLoad);
			if (ZoneWay.GateWaitSeconds > 0.f) Label += FString::Printf(TEXT(", gate %.1fs"), ZoneWay.GateWaitSeconds);
			if (!FMath::IsNearlyZero(ZoneWay.BeltCmPerSecond)) Label += FString::Printf(TEXT(", belt %.0f cm/s"), ZoneWay.BeltCmPerSecond);
			Best = FMath::Min(Best, Judged.WaitSeconds);
		}
		const FColor Colour{ Best == TNumericLimits<double>::Max() ? CrowdCostDebug::ClosedColor : CrowdCostDebug::WaitColor(Best, CrowdCostDebug::YellowAtSeconds, CrowdCostDebug::RedAtSeconds) };
		for (int32 i{ 1 }; i < Zone.CentreLine.Num(); ++i) {
			DrawDebugLine(World, Zone.CentreLine[i - 1] + FVector(0., 0., CrowdCostDebug::LineLift), Zone.CentreLine[i] + FVector(0., 0., CrowdCostDebug::LineLift),
				Colour, false, -1.f, SDPG_World, CrowdCostDebug::LineThickness);
		}
		const FVector Middle{ (Zone.CentreLine[0] + Zone.CentreLine.Last()) * 0.5 };
		DrawDebugString(World, Middle + FVector(0., 0., CrowdCostDebug::LabelLift), Label, nullptr, Colour, 0.f, true, 1.f);
	}
#endif
}

FString UCrowdZoneSubsystem::DescribeRouteCosts(FMassEntityHandle Agent, const FVector& Location, const FCrowdRoutePreference& Preference) {
	const FCrowdRouteChoiceTuning& Choice{ UCrowdLaneSettings::Get().RouteChoice };
	FString Out{ FString::Printf(TEXT("weights time %.1f wait %.1f effort %.1f crowd %.1f"),
		Preference.TimeWeight, Preference.WaitWeight, Preference.EffortWeight, Preference.CrowdWeight) };
	TArray<int32, TInlineAllocator<4>> RouteZones;
	for (const FCrowdLaneKey& Lane : LaneClaims.LanesOf(Agent)) RouteZones.AddUnique(Lane.ZoneId);
	if (RouteZones.IsEmpty()) return Out + TEXT("\nroute: no zone");
	const TSharedRef<const FCrowdZoneCostSnapshot> Snapshot{ GetZoneCostSnapshot(true) };
	Out += TEXT("\nroute:");
	for (const int32 ZoneId : RouteZones) {
		const int32* Index{ Snapshot->IndexOfZone.Find(ZoneId) };
		if (!Index) continue;
		const FCrowdZoneCost& Zone{ Snapshot->Zones[*Index] };
		const int32 Way{ CrowdRouteChoice::WayInto(Zone, Location) };
		// The agent's own claim isn't a queue to it; what it sees of the queue is all of it here (vision isn't drawn)
		const double Wait{ CrowdRouteChoice::ExpectedEntrySeconds(Zone, Way, true, Preference, Choice, 1.) };
		Out += FString::Printf(TEXT(" Z%d %.1fs"), ZoneId, Wait);
	}
	return Out;
}
