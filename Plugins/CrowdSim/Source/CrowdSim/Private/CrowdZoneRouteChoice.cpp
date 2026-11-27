#include "CrowdZoneSubsystem.h"
#include "CrowdZoneInternal.h"
#include "CrowdAgentCostFilter.h"
#include "CrowdDensityField.h"
#include "CrowdLaneTuning.h"
#include "CrowdLiftSubsystem.h"
#include "CrowdRouteChoice.h"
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
		Cost.bFlowMandatory = Zone.BuiltSettings.bFlowMandatory;
		Cost.Kinds = KindsOf(Zone);
		Snapshot->MaxBeltCmPerSecond = FMath::Max(Snapshot->MaxBeltCmPerSecond, Cost.BeltCmPerSecond);

		for (int32 Way{}; Way < 2; ++Way) {
			// Going along the line: from its first point to its last (what FindZoneRun gives a path that goes that way)
			const int32 Direction{ Way == 0 ? 1 : -1 };
			FCrowdZoneRun Run;
			Run.Direction = Direction;
			Run.PathIn = Direction > 0 ? Zone.BuiltCentreLine[0] : Zone.BuiltCentreLine.Last();
			Run.PathOut = Direction > 0 ? Zone.BuiltCentreLine.Last() : Zone.BuiltCentreLine[0];
			const TArray<FCrowdLaneCrossing> Lanes{ CrowdLaneRouting::LanesForRun(Run, *Storage, CrowdZones::MinStretchOf(Zone, Settings.Routes.MinLaneStretch)) };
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
	// The lifts: the trip along each link, each way, as the cabin and the queues are now (nobody queues for a lift yet: its queues feed this)
	if (const UCrowdLiftSubsystem* Lifts{ GetWorld()->GetSubsystem<UCrowdLiftSubsystem>() }) {
		TArray<int32> Ids;
		Lifts->GetLiftIds(Ids);
		for (const int32 LiftId : Ids) {
			CrowdLift::FView View;
			const FCrowdLiftSetup* Setup{ Lifts->GetSetup(LiftId) };
			if (!Setup || !Lifts->GetView(LiftId, View)) continue;
			constexpr int32 NoDisabledAhead{ 0 };
			for (int32 Low{}; Low < View.NumStops(); ++Low) {
				for (int32 High{ Low + 1 }; High < View.NumStops(); ++High) {
					FCrowdLiftLinkCost& Link{ Snapshot->LiftLinks.AddDefaulted_GetRef() };
					Link.LiftId = LiftId;
					Link.LowStop = Low;
					Link.HighStop = High;
					if (Setup->Lobbies.IsValidIndex(Low)) Link.LowLobby = Setup->Lobbies[Low];
					if (Setup->Lobbies.IsValidIndex(High)) Link.HighLobby = Setup->Lobbies[High];
					for (const CrowdLift::ELiftDirection Direction : { CrowdLift::ELiftDirection::Up, CrowdLift::ELiftDirection::Down }) {
						const bool bUp{ Direction == CrowdLift::ELiftDirection::Up };
						const int32 From{ bUp ? Low : High }, To{ bUp ? High : Low };
						for (const bool bDisabled : { false, true }) {
							// Whoever is queuing at the stop is ahead (none yet: nobody queues for a lift until its lobby queues exist), none of them disabled
							Link.TripOf(Direction, bDisabled) = CrowdLift::EstimateTrip(View, From, To, View.WaitingAt(From), NoDisabledAhead, bDisabled, Settings.Lift);
						}
					}
				}
			}
		}
	}
	return Snapshot;
}

TSharedRef<const FCrowdZoneCostSnapshot> UCrowdZoneSubsystem::GetZoneCostSnapshot(bool bMayBeStale) {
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
		bMayBeStale = false;
	}
	if (!CostSnapshot.IsValid() || (bCostSnapshotStale && !bMayBeStale) || FMath::Abs(Now - CostSnapshot->Time) >= double(Refresh)) {
		CostSnapshot = MakeZoneCostSnapshot(Now);
		bCostSnapshotStale = false;
	}
	return CostSnapshot.ToSharedRef();
}

FSharedConstNavQueryFilter UCrowdZoneSubsystem::MakeAgentQueryFilter(const ANavigationData& NavData, const FCrowdRoutePreference& Preference, FMassEntityHandle Agent, const FVector& Origin) {
	const FCrowdRouteChoiceTuning& Choice{ UCrowdLaneSettings::Get().RouteChoice };
	// With no zone and no lift there is nothing to cost
	const UCrowdLiftSubsystem* Lifts{ GetWorld()->GetSubsystem<UCrowdLiftSubsystem>() };
	if (!Choice.bEnabled || (GetNumZones() == 0 && (!Lifts || Lifts->GetNumLifts() == 0))) return nullptr;
	// The zones it already heads into: it is not its own queue there
	TArray<int32, TInlineAllocator<4>> OwnZones;
	for (const FCrowdLaneKey& Lane : LaneClaims.LanesOf(Agent)) OwnZones.AddUnique(Lane.ZoneId);
	// How crowded the open floor is, if the agents were counted recently (the processor counts every DensitySampleSeconds)
	const UCrowdDensitySubsystem* Density{ GetWorld()->GetSubsystem<UCrowdDensitySubsystem>() };
	const TSharedPtr<const FCrowdDensityField> Crowd{ Density ? Density->GetField(double(Choice.DensityMaxAgeSamples) * double(Choice.DensitySampleSeconds)) : nullptr };
	return FCrowdAgentCostFilter::Make(NavData, GetZoneCostSnapshot(), Crowd, Preference, Choice, OwnZones, Origin);
}

bool UCrowdZoneSubsystem::GetRouteWaitSeconds(FMassEntityHandle Agent, const FVector& Location, const FCrowdRoutePreference& Preference, double& OutSeconds) {
	const FCrowdRouteChoiceTuning& Choice{ UCrowdLaneSettings::Get().RouteChoice };
	TArray<int32, TInlineAllocator<4>> RouteZones;
	for (const FCrowdLaneKey& Lane : LaneClaims.LanesOf(Agent)) RouteZones.AddUnique(Lane.ZoneId);
	if (RouteZones.IsEmpty()) return false;
	// A look only reads: the snapshot as it is, not made again for the claims since (it still comes with the normal refresh)
	const TSharedRef<const FCrowdZoneCostSnapshot> Snapshot{ GetZoneCostSnapshot(true) };
	double Seconds{};
	for (const int32 ZoneId : RouteZones) {
		const int32* Index{ Snapshot->IndexOfZone.Find(ZoneId) };
		if (!Index) continue;
		const FCrowdZoneCost& Zone{ Snapshot->Zones[*Index] };
		// Near it (or in it) the agent has committed: it queues there, its place is its own. Near any one zone of its route, the
		// whole route is committed (a route through two escalators is one choice)
		if (Zone.Bounds.ExpandBy(double(Choice.ReconsiderCommitCm)).IsInsideOrOn(Location)) return false;
		const int32 Way{ CrowdRouteChoice::WayInto(Zone, Location) };
		const double Seen{ CrowdRouteChoice::Visibility(FMath::Sqrt(Zone.Bounds.ComputeSquaredDistanceToPoint(Location)), Choice) };
		Seconds += CrowdRouteChoice::ExpectedEntrySeconds(Zone, Way, true, Preference, Choice, Seen);
	}
	OutSeconds = Seconds;
	return true;
}

bool UCrowdZoneSubsystem::IsReconsiderLookDue(FMassEntityHandle Agent, double Now) const {
	const FCrowdRouteChoiceTuning& Choice{ UCrowdLaneSettings::Get().RouteChoice };
	if (!Choice.bEnabled || Choice.ReconsiderSeconds <= 0.f) return false;
	if (const FReconsidering* Own{ Reconsidering.Find(Agent) }) return Now >= Own->NextLook;
	return LaneClaims.HasClaims(Agent);
}

bool UCrowdZoneSubsystem::ShouldReconsiderRoute(FMassEntityHandle Agent, const FVector& Location, const FCrowdRoutePreference& Preference, float Patience, double Now) {
	if (!IsReconsiderLookDue(Agent, Now)) return false;
	const FCrowdRouteChoiceTuning& Choice{ UCrowdLaneSettings::Get().RouteChoice };
	FReconsidering* Own{ Reconsidering.Find(Agent) };
	double Seconds{};
	if (!GetRouteWaitSeconds(Agent, Location, Preference, Seconds)) return false;
	if (!Own) {
		// Its first look after planning: what it later compares with
		Own = &Reconsidering.Add(Agent);
		Own->PlannedSeconds = Seconds;
	}
	// The next look: about ReconsiderSeconds later, each agent its own time (a hash of its seed, not a random number: replay-safe; a
	// key of its own so the jitter isn't the factor it misjudges a zone by). Looks come with Walk To Destination's progress checks
	++Own->Looks;
	constexpr int32 LookKeySalt{ 0x5BD1E995 };
	Own->NextLook = Now + double(Choice.ReconsiderSeconds) * CrowdRouteChoice::NoiseFactor(Preference.Seed, Own->Looks + LookKeySalt, double(Choice.ReconsiderJitter));
	if (Seconds - Own->PlannedSeconds <= CrowdTuning::ByTrait(Choice.ReconsiderMarginByPatience, Patience)) return false;
	Reconsidering.Remove(Agent);
	return true;
}
