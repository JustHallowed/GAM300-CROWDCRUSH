#include "CrowdZoneSubsystem.h"
#include "CrowdZoneInternal.h"
#include "CrowdAgentCostFilter.h"
#include "CrowdDensityField.h"
#include "CrowdDensitySubsystem.h"
#include "WaypointHandlerSubsystem.h"
#include "NavigationData.h"
#include "Engine/World.h"

// UCrowdZoneSubsystem's smart pathing (Docs/MassCrowd.md, "Smart pathing"): the zones' costs as the path searches see them (a
// snapshot, made again when the queues change) and the filter that makes an agent's path search find the path that costs it
// least. The costing itself is CrowdRouteChoice (no world) and the search's cost function FCrowdAgentCostFilter; what this does
// is read the zones: their lanes' loads, gates' queues and whether their way is open.

TSharedRef<FCrowdZoneCostSnapshot> UCrowdZoneSubsystem::MakeZoneCostSnapshot(double Now) {
	const UCrowdLaneSettings& Settings{ UCrowdLaneSettings::Get() };
	// A gate's turn that has not been measured yet takes the walk through it at this pace (the asker's own isn't known: the
	// snapshot is the same for every agent)
	const double Pace{ FMath::Max(double(Settings.RouteChoice.UnmeasuredTurnSpeedCmPerSecond), 1.) };
	TSharedRef<FCrowdZoneCostSnapshot> Snapshot{ MakeShared<FCrowdZoneCostSnapshot>() };
	Snapshot->Time = Now;
	Snapshot->FloorTolerance = Settings.Layout.FloorTolerance;
	Snapshot->Polygons = PolygonZones;

	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		const FZoneGraphStorage* Storage{ GetStorage(Pair.Key) };
		if (Zone.bRemoved || !Storage || Zone.BuiltCentreLine.Num() < 2) continue;
		Snapshot->IndexOfZone.Add(Pair.Key, Snapshot->Zones.Num());
		FCrowdZoneCost& Cost{ Snapshot->Zones.AddDefaulted_GetRef() };
		Cost.ZoneId = Pair.Key;
		Cost.CentreLine = Zone.BuiltCentreLine;
		Cost.Width = Zone.BuiltWidth;
		Cost.Bounds = Zone.BuiltBounds.ExpandBy(FVector(0., 0., Settings.Layout.FloorTolerance));
		Cost.LengthCm = float(CrowdLaneRouting::Length(Zone.BuiltCentreLine));
		Cost.BeltCmPerSecond = Zone.BuiltSettings.BeltCmPerSecond;
		Snapshot->MaxBeltCmPerSecond = FMath::Max(Snapshot->MaxBeltCmPerSecond, Cost.BeltCmPerSecond);

		for (int32 Way{}; Way < 2; ++Way) {
			// Going along the line: from its first point to its last (what FindZoneRun gives a path that goes that way)
			const int32 Direction{ Way == 0 ? 1 : -1 };
			FCrowdZoneRun Run;
			Run.Direction = Direction;
			Run.PathIn = Direction > 0 ? Zone.BuiltCentreLine[0] : Zone.BuiltCentreLine.Last();
			Run.PathOut = Direction > 0 ? Zone.BuiltCentreLine.Last() : Zone.BuiltCentreLine[0];
			const TArray<FCrowdLaneCrossing> Lanes{ CrowdLaneRouting::LanesForRun(Run, *Storage, Settings.Routes.MinLaneStretch) };
			FCrowdZoneCost::FWay& Out{ Cost.Ways[Way] };

			// Closed to that way for now (one-way the other way, alternating and going the other way), or a zone only lanes may
			// go through with none going that way: only asked, as route planning asks. One that turns (alternating) will open
			const bool bAllowed{ CheckAccess(Pair.Key, Direction, FMassEntityHandle(), false, Now, false) == ECrowdZoneAccess::Allowed
				&& (!Lanes.IsEmpty() || !CrowdZoneFlow::IsLaneOnly(Zone.BuiltSettings)) };
			Out.bOpen = bAllowed;
			Out.bClosedForNow = !bAllowed && CrowdZoneFlow::CanTurn(Zone.BuiltSettings.Flow);
			// The lane it would take is the one with fewest others heading into it, in each kind (walking, standing)
			int32 WalkLoad{ MAX_int32 }, StandLoad{ MAX_int32 };
			for (const FCrowdLaneCrossing& Lane : Lanes) {
				const int32 Load{ LaneClaims.Load({ Pair.Key, Lane.LaneIndex }, Now, FMassEntityHandle()) };
				if (Zone.IsStandingLane(Lane.LaneIndex)) StandLoad = FMath::Min(StandLoad, Load);
				else WalkLoad = FMath::Min(WalkLoad, Load);
			}
			Out.bHasWalkingLanes = WalkLoad != MAX_int32;
			if (WalkLoad == MAX_int32) WalkLoad = StandLoad == MAX_int32 ? 0 : StandLoad;
			if (StandLoad == MAX_int32) StandLoad = WalkLoad;
			Out.WalkLoad = float(WalkLoad);
			Out.StandLoad = float(StandLoad);
			// A belt carries along the lanes that go that way; where none does, it carries against
			Out.BeltCmPerSecond = Lanes.IsEmpty() ? -Cost.BeltCmPerSecond : Cost.BeltCmPerSecond;
			if (Zone.BuiltSettings.MaxAgentsInside > 0) {
				// A gate: the wait as ChooseOtherGate judges another gantry, the queue at it and those on their way there
				FScopeLock Lock(&FlowLock);
				const int32 Ahead{ GateAhead(Zone, Pair.Key, FMassEntityHandle(), Now) };
				Out.GateWaitSeconds = float(GateWaitSeconds(Zone, Ahead, Pace));
				Out.GateWaitIfOneFewer = float(GateWaitSeconds(Zone, FMath::Max(Ahead - 1, 0), Pace));
			}
		}
	}
	return Snapshot;
}

TSharedRef<const FCrowdZoneCostSnapshot> UCrowdZoneSubsystem::GetZoneCostSnapshot() {
	const double Now{ GetWorld()->GetTimeSeconds() };
	const float Refresh{ UCrowdLaneSettings::Get().RouteChoice.ZoneCostRefreshSeconds };
	// The polygons it has found zones for are the navmesh's it was made on
	const UWaypointHandlerSubsystem* Waypoints{ GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>() };
	const int32 Generation{ Waypoints ? Waypoints->GetNavGeneration() : 0 };
	FScopeLock Lock(&CostSnapshotLock);
	if (!PolygonZones.IsValid() || PolygonZonesNavGeneration != Generation) {
		PolygonZones = MakeShared<FCrowdPolygonZones>();
		PolygonZonesNavGeneration = Generation;
		bCostSnapshotStale = true;
	}
	if (!CostSnapshot.IsValid() || bCostSnapshotStale || FMath::Abs(Now - CostSnapshot->Time) >= double(Refresh)) {
		CostSnapshot = MakeZoneCostSnapshot(Now);
		bCostSnapshotStale = false;
	}
	return CostSnapshot.ToSharedRef();
}

FSharedConstNavQueryFilter UCrowdZoneSubsystem::MakeAgentQueryFilter(const ANavigationData& NavData, const FCrowdRoutePreference& Preference, FMassEntityHandle Agent) {
	const FCrowdRouteChoiceTuning& Choice{ UCrowdLaneSettings::Get().RouteChoice };
	if (!Choice.bEnabled || GetNumZones() == 0) return nullptr;
	// The zones it already heads into: it is not its own queue there
	TArray<int32, TInlineAllocator<4>> OwnZones;
	for (const FCrowdLaneKey& Lane : LaneClaims.LanesOf(Agent)) OwnZones.AddUnique(Lane.ZoneId);
	// How crowded the open floor is, if the agents were counted recently (the processor counts every DensitySampleSeconds)
	const UCrowdDensitySubsystem* Density{ GetWorld()->GetSubsystem<UCrowdDensitySubsystem>() };
	const TSharedPtr<const FCrowdDensityField> Crowd{ Density ? Density->GetField(double(Choice.DensityMaxAgeSamples) * double(Choice.DensitySampleSeconds)) : nullptr };
	return FCrowdAgentCostFilter::Make(NavData, GetZoneCostSnapshot(), Crowd, Preference, Choice, OwnZones);
}
