#include "CrowdZoneSubsystem.h"
#include "CrowdZoneInternal.h"
#include "CrowdZoneQueryFilter.h"
#include "NavCorridor.h"
#include "NavigationData.h"
#include "Engine/World.h"

// UCrowdZoneSubsystem's route planning: routes along lanes (BuildRoute, PlanAlong), ways round closed zones, waiting spots
// beside their mouths, how agents walk into lanes (FunnelFor). Zones themselves, flow, belts: CrowdZoneSubsystem.cpp

TOptional<FVector> UCrowdZoneSubsystem::ClampSpotToNavmesh(const ANavigationData& NavData, const FCrowdZone& Zone, int32 Direction, double Setback,
	double Aside, int32 Side) const {
	// Out across from the line, back from the mouth, on the navmesh: a wall closer than the spot brings it in (or leaves no
	// room on this side), so it isn't snapped through the wall into the next room
	const FVector Base{ CrowdLaneRouting::WaitingSpot(Zone.BuiltCentreLine, Zone.BuiltWidth, Direction, Setback, -Zone.BuiltWidth * 0.5, Side) };
	const FVector Wanted{ CrowdLaneRouting::WaitingSpot(Zone.BuiltCentreLine, Zone.BuiltWidth, Direction, Setback, Aside, Side) };
	const FCrowdWaitTuning& Tuning{ UCrowdLaneSettings::Get().Waiting };
	FNavLocation From;
	if (!NavData.ProjectPoint(Base, From, Tuning.WaitSpotSearch)) return {};
	const FVector Out{ (Wanted - Base).GetSafeNormal2D() };
	FVector Spot{ From.Location + Out * FVector::Dist2D(Base, Wanted) };
	FVector Hit;
	if (NavData.Raycast(From.Location, Spot, Hit, NavData.GetDefaultQueryFilter(), this)) {
		if (FVector::Dist2D(From.Location, Hit) < Zone.BuiltWidth * 0.5 + Tuning.WaitBesideRoom) return {};
		Spot = Hit - Out * Tuning.WaitWallMargin;
	}
	FNavLocation OnNavmesh;
	if (!NavData.ProjectPoint(Spot, OnNavmesh, Tuning.WaitSpotSearch)) return {};
	return OnNavmesh.Location;
}

FNavPathSharedPtr UCrowdZoneSubsystem::PathToWaitingSpot(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FVector& Start,
	const FRouteAttempt& Route, TConstArrayView<int32> Closed) const {
	const FCrowdZone* Zone{ Zones.Find(Route.ClosedZone) };
	if (!Zone || Zone->BuiltCentreLine.Num() < 2) return nullptr;
	// Its own spot for this zone, the same each time it tries again (so waiters spread out and stay put): on the side of
	// the mouth it's coming from, or either side if it's coming straight at it
	const FCrowdWaitTuning& Tuning{ UCrowdLaneSettings::Get().Waiting };
	FRandomStream Pick(int32(HashCombine(GetTypeHash(Agent.Entity), GetTypeHash(Route.ClosedZone))));
	const double Setback{ Tuning.PickSetback(Pick) };
	const double Aside{ Tuning.PickAside(Pick) };
	const double FromSide{ CrowdLaneRouting::AcrossMouth(Zone->BuiltCentreLine, Route.ClosedRun.Direction, Start) };
	const int32 Side{ FMath::Abs(FromSide) > Zone->BuiltWidth * 0.25 ? (FromSide > 0. ? 1 : -1) : (Pick.FRand() < 0.5f ? 1 : -1) };
	TArray<int32> LeftOut{ Closed };
	LeftOut.Add(Route.ClosedZone);
	for (const int32 TrySide : { Side, -Side }) {
		const TOptional<FVector> Spot{ ClampSpotToNavmesh(NavData, *Zone, Route.ClosedRun.Direction, Setback, Aside, TrySide) };
		if (!Spot) continue;
		// There already: it waits where it is
		if (FVector::Dist2D(Start, *Spot) < Tuning.WaitSpotReached) return nullptr;
		// Not through the zone it waits for or others closed to it (as a way round)
		FSharedConstNavQueryFilter Filter;
		const FNavPathSharedPtr Path{ FindWayRound(NavData, Agent, Start, *Spot, false, LeftOut, Filter) };
		if (!Path) continue;
		const double Length{ Path->GetLength() };
		if (Length > Tuning.MaxWalkToSpot || Length > Tuning.WaitDetourFactor * FVector::Dist(Start, *Spot) + Tuning.WaitDetourSlack) continue;
		return Path;
	}
	return nullptr;
}

FCrowdLaneFunnel UCrowdZoneSubsystem::FunnelFor(const ANavigationData& NavData, const FCrowdZone& Zone, const FZoneGraphStorage& Storage,
	const FCrowdLaneCrossing& Crossing, const FCrowdZoneRun& Run) const {
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	FCrowdLaneFunnel Funnel;
	Funnel.MergeLength = Tuning.Routes.MergeLength;
	const double HalfLane{ (Storage.Lanes.IsValidIndex(Crossing.LaneIndex) ? Storage.Lanes[Crossing.LaneIndex].Width : Tuning.Layout.LaneWidth) * 0.5 };
	const double Usable{ FMath::Max(0., Zone.BuiltWidth * 0.5 - Tuning.Layout.WallClearance) };
	const auto MakeEnd = [&](const FVector& At, const FVector& Toward, bool bExit, FCrowdLaneFunnel::FEnd& OutEnd) {
		// Only at the zone's ends: joined or left further in (through a side door), it's a plain lane there
		if (CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, At, bExit ? -Run.Direction : Run.Direction) > Funnel.MergeLength) return;
		const FVector Right{ CrowdLaneRouting::StretchRight(Storage, Crossing, bExit) };
		double LeftRoom, RightRoom;
		CrowdLaneRouting::ZoneRoom(Zone.BuiltCentreLine, Usable, CrowdZoneFlow::HasLanesBothWays(Zone.BuiltSettings.Flow), At, Right, LeftRoom, RightRoom);
		// Only as far as the navmesh goes across (a wall the zone was drawn past, a pillar at the mouth), at the mouth and
		// where it has narrowed to the lane, from points on the navmesh (lanes are a little below it)
		const FVector Inward{ FVector::CrossProduct(Right, FVector::UpVector) * (bExit ? -1. : 1.) };
		for (const FVector& From : { At, At + Inward * Funnel.MergeLength }) {
			FNavLocation OnNavmesh;
			if (!NavData.ProjectPoint(From, OnNavmesh, NavData.GetDefaultQueryExtent())) continue;
			FVector Hit;
			if (NavData.Raycast(OnNavmesh.Location, OnNavmesh.Location + Right * LeftRoom, Hit, NavData.GetDefaultQueryFilter(), this)) {
				LeftRoom = -FMath::Max(HalfLane, FVector::Dist2D(OnNavmesh.Location, Hit));
			}
			if (NavData.Raycast(OnNavmesh.Location, OnNavmesh.Location + Right * RightRoom, Hit, NavData.GetDefaultQueryFilter(), this)) {
				RightRoom = FMath::Max(HalfLane, FVector::Dist2D(OnNavmesh.Location, Hit));
			}
		}
		// Where its path comes into (or goes out of) the zone, across the mouth
		const double Across{ FVector::DotProduct(FVector(FVector2D(Toward - At), 0.), Right) };
		OutEnd = { LeftRoom, RightRoom, FMath::Clamp(Across, LeftRoom, RightRoom) };
	};
	MakeEnd(Crossing.Entry, Run.PathIn, false, Funnel.Entry);
	MakeEnd(Crossing.Exit, Run.PathOut, true, Funnel.Exit);
	return Funnel;
}

bool UCrowdZoneSubsystem::FindZoneHit(TConstArrayView<FVector> Path, TConstArrayView<int32> SkipZones, FCrowdZoneHit& OutHit) const {
	OutHit = {};
	// Sampled once for every zone
	const TArray<FVector> Samples{ CrowdLaneRouting::SamplePath(Path) };
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	double FirstAlong{ TNumericLimits<double>::Max() };
	for (const TPair<int32, FCrowdZone>& Zone : Zones) {
		if (SkipZones.Contains(Zone.Key) || !GetStorage(Zone.Key)) continue;
		FCrowdZoneRun Run;
		if (!CrowdZones::RunsAlong(Zone.Value, Samples, Run)) {
			continue;
		}
		// The zone the path reaches first
		const double Along{ CrowdLaneRouting::DistanceAlong(Path, Run.PathIn) };
		if (Along >= FirstAlong) continue;
		FirstAlong = Along;
		OutHit.ZoneId = Zone.Key;
		OutHit.Run = Run;
	}
	if (OutHit.ZoneId == INDEX_NONE) return false;
	OutHit.Lanes = CrowdLaneRouting::LanesForRun(OutHit.Run, *GetStorage(OutHit.ZoneId), CrowdZones::MinStretchOf(Zones[OutHit.ZoneId], Tuning.Routes.MinLaneStretch));
	for (FCrowdLaneCrossing& Crossing : OutHit.Lanes) Crossing.ZoneId = OutHit.ZoneId;
	return true;
}

ECrowdRouteResult UCrowdZoneSubsystem::BuildRoute(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FNavigationPath& NavPath,
	const FVector& End, const FNavCorridorParams& Params, FNavCorridor& OutCorridor, FNavPathSharedPtr& OutNavPath) {
	// A route is made with all the rules (the zones' flows, lanes, gates, belts: PlanRoute). One that comes out Planned but whose corridor
	// still goes against a mandatory flow is made again with that zone avoided: round it as a closed zone is gone round, with its lanes
	// planned along the way (by distance, not by the agent's costs: PlanAlong searches with the plain filter once a zone is closed to it).
	// If there is no way round there is no route now (Blocked: the agent tries again by ST_Crowd's Retry, no waiter is registered as the
	// zone is wrong-way for good), never a plain path
	TArray<int32> Avoid;
	for (;;) {
		ECrowdRouteResult Result{ PlanRoute(NavData, Agent, NavPath, End, Params, OutCorridor, OutNavPath, Avoid) };
		const bool bReplanned{ !Avoid.IsEmpty() };
		int32 Against{ INDEX_NONE };
		if (Result == ECrowdRouteResult::Planned) {
			Against = FindCorridorAgainstFlow(OutCorridor);
			if (Against == INDEX_NONE) return Result;
			if (!Avoid.Contains(Against) && Avoid.Num() < UCrowdLaneSettings::Get().Routes.MaxClosedZonesPerRoute) {
				UE_LOG(LogCrowdZones, Verbose, TEXT("Route against zone %d's flow: planned again round it"), Against);
				Avoid.Add(Against);
				continue;
			}
			Result = ECrowdRouteResult::Blocked;
		}
		else if (!bReplanned) return Result;
		// A first plan that was Planned and claimed lanes has been replaced by one that isn't: its claims, gates and waiting go
		// (NoRoute would send the agent along the original path, which goes against the flow)
		UE_LOG(LogCrowdZones, Verbose, TEXT("Route against a flow, and no way round: %s"), Result == ECrowdRouteResult::ToWaitingSpot ? TEXT("waiting") : TEXT("no route now"));
		ReleaseLanes(Agent.Entity);
		if (Result != ECrowdRouteResult::ToWaitingSpot) {
			OutCorridor.Reset();
			OutNavPath.Reset();
			return ECrowdRouteResult::Blocked;
		}
		return Result;
	}
}

ECrowdRouteResult UCrowdZoneSubsystem::PlanRoute(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FNavigationPath& NavPath,
	const FVector& End, const FNavCorridorParams& Params, FNavCorridor& OutCorridor, FNavPathSharedPtr& OutNavPath, TConstArrayView<int32> Avoid) {
	OutCorridor.Reset();
	OutNavPath.Reset();
	if (NavPath.GetPathPoints().IsEmpty()) return ECrowdRouteResult::NoRoute;
	const double Now{ GetWorld()->GetTimeSeconds() };
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	UE_LOG(LogCrowdZones, Verbose, TEXT("Route from %s: %d path points, %d zones"), *NavPath.GetPathPoints()[0].Location.ToCompactString(),
		NavPath.GetPathPoints().Num(), Zones.Num());

	// Along the path; if it goes through a zone closed to it, the path again without that zone (and any closed before), or,
	// where the zone and the agent allow it, through the zone against its flow
	TArray<int32> Closed, AgainstFlow;
	// Its corridors keep out of the lane-only zones it isn't routed along (MakeCorridorFilter)
	FSharedConstNavQueryFilter Filter{ MakeCorridorFilter(NavData, NavPath) };
	// Planning again: it waits for nothing until this route says it does
	Waiters.Remove(Agent.Entity);
	const FNavigationPath* Path{ &NavPath };
	const FVector Start{ NavPath.GetPathPoints()[0].Location };
	// It waits: an agent that only asked (it might have gone against the flow) now counts as waiting there. It waits beside
	// the zone's mouth, out of the way of those coming out: standing in front of it, the waiting crowd jammed it
	const auto Wait = [&](const FRouteAttempt& Route) {
		// Not going into any zone now: out of the queues it was in (an alternating gantry that turned would otherwise let it
		// in the closed way, by the way it queued)
		LeaveGates(Agent.Entity, {});
		if (Route.bOnlyAsked) CheckAccess(Route.ClosedZone, Route.ClosedRun.Direction, Agent.Entity, false, Now);
		// It keeps asking while it waits (FCrowdZoneWaiters), and plans again when the zone turns: for as long as it takes to
		// walk to its spot (at the slowest pace a claim assumes; it doesn't ask on the way), and WaiterRegistrationSeconds more
		const FNavPathSharedPtr ToSpot{ PathToWaitingSpot(NavData, Agent, Start, Route, Closed) };
		const double WalkSeconds{ ToSpot ? ToSpot->GetLength() / FMath::Max(double(Agent.Speed), double(Tuning.LaneChoice.MinClaimSpeed)) : 0. };
		Waiters.Wait(Agent.Entity, Route.ClosedZone, Route.ClosedRun.Direction, Now + WalkSeconds + Tuning.Waiting.WaiterRegistrationSeconds);
		if (!ToSpot) return ECrowdRouteResult::Blocked;
		OutCorridor.Reset();
		BuildCorridorKeepingOut(OutCorridor, *ToSpot, MakeCorridorFilter(NavData, *ToSpot), Params);
		OutNavPath = ToSpot;
		return ECrowdRouteResult::ToWaitingSpot;
	};
	// Going round zones: the route from here on is the way round them, its navmesh paths keeping out of them too
	const auto GoRound = [&](TConstArrayView<int32> RoundZones, const FNavPathSharedPtr& Round, const FSharedConstNavQueryFilter& RoundFilter) {
		Closed.Append(RoundZones);
		// The way round keeps out of the zones it went round and of the others it doesn't run along (it was found keeping out of the first)
		Filter = Round.IsValid() ? MakeCorridorFilter(NavData, *Round, Closed) : RoundFilter;
		OutNavPath = Round;
		Path = OutNavPath.Get();
	};
	// Zones this route must not go through (a first plan went against their flow): the way round them first
	if (!Avoid.IsEmpty()) {
		FSharedConstNavQueryFilter RoundFilter;
		const FNavPathSharedPtr Round{ FindWayRound(NavData, Agent, Start, End, NavPath.IsPartial(), Avoid, RoundFilter) };
		if (!Round) return ECrowdRouteResult::Blocked;
		GoRound(Avoid, Round, RoundFilter);
	}
	// Stuck at a zone a moment ago: round it if that's not much further, otherwise into the same zone again (other lanes)
	if (const FCrowdStuckMemory::FEntry* Stuck{ StuckMemory.Find(Agent.Entity, Now) }) {
		FSharedConstNavQueryFilter RoundFilter;
		const FNavPathSharedPtr Round{ FindWayRound(NavData, Agent, Start, End, NavPath.IsPartial(), Stuck->Zones, RoundFilter) };
		const double Extra{ Round ? Round->GetLength() - NavPath.GetLength() : 0. };
		if (Round && Extra <= Tuning.Stuck.MaxStuckDetour) {
			GoRound(Stuck->Zones, Round, RoundFilter);
			UE_LOG(LogCrowdZones, Verbose, TEXT("Stuck there before: going round %d zone(s), %.0f cm further"), Stuck->Zones.Num(), Extra);
		}
	}
	FRouteAttempt Route;
	for (int32 Attempt{}; Attempt <= Tuning.Routes.MaxClosedZonesPerRoute; ++Attempt) {
		Route = PlanAlong(NavData, Agent, *Path, End, Params, Filter, Closed, AgainstFlow, Now, OutCorridor);
		if (Route.bPlanned) {
			// The agent's lanes now (none if it walks the navmesh all the way), in place of its last route's
			ClaimLanes(Agent.Entity, Route.Taken);
			return ECrowdRouteResult::Planned;
		}
		if (Route.ClosedZone == INDEX_NONE) {
			LeaveGates(Agent.Entity, {});
			return ECrowdRouteResult::NoRoute;
		}

		// The way round it, or through it against its flow (where the zone and the agent allow it)
		TArray<int32> LeftOut{ Closed };
		LeftOut.Add(Route.ClosedZone);
		FSharedConstNavQueryFilter RoundFilter;
		const FNavPathSharedPtr Round{ FindWayRound(NavData, Agent, Start, End, NavPath.IsPartial(), LeftOut, RoundFilter) };
		const double ExtraRound{ Round ? Round->GetLength() - Path->GetLength() : 0. };
		const FCrowdZone& ClosedZone{ Zones[Route.ClosedZone] };
		// A path found by its own costs that goes against a flow the zone lets it (Route.bOnlyAsked: not mandatory, and it may) did so
		// because that costs it less than the way round, queues and all: that is the choice. Otherwise by the way round's distance
		if ((Agent.bPathByCost && Route.bOnlyAsked) || CrowdZoneFlow::ShouldGoAgainstFlow(ClosedZone.BuiltSettings, Agent.LanePreference, Agent.Speed,
			FVector::Dist(Route.ClosedRun.PathIn, Route.ClosedRun.PathOut), Round.IsValid(), ExtraRound, Tuning.Flow)) {
			AgainstFlow.Add(Route.ClosedZone);
			UE_LOG(LogCrowdZones, Verbose, TEXT("Going against zone %d's flow (way round: %s)"), Route.ClosedZone,
				Round ? *FString::Printf(TEXT("%.0f cm further"), ExtraRound) : TEXT("none"));
			continue;
		}
		if (!Round) {
			UE_LOG(LogCrowdZones, Verbose, TEXT("No way round zone %d: blocked for now"), Route.ClosedZone);
			return Wait(Route);
		}
		GoRound({ Route.ClosedZone }, Round, RoundFilter);
		UE_LOG(LogCrowdZones, Verbose, TEXT("Going round zone %d"), Route.ClosedZone);
	}
	// Out of attempts (too many closed zones on the way)
	return Wait(Route);
}

FSharedConstNavQueryFilter UCrowdZoneSubsystem::MakeCorridorFilter(const ANavigationData& NavData, const FNavigationPath& Path, TConstArrayView<int32> AlwaysExclude) const {
	const TArray<FNavPathPoint>& Points{ Path.GetPathPoints() };
	if (Points.Num() < 2) return NavData.GetDefaultQueryFilter();
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	const TArray<FVector> Samples{ CrowdLaneRouting::SamplePath(CrowdZones::PathPoints(Path)) };
	TArray<FCrowdZoneQueryFilter::FZone> Excluded;
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved || !GetStorage(Pair.Key) || !CrowdZoneFlow::IsLaneOnly(Zone.BuiltSettings)) continue;
		FCrowdZoneRun Run;
		const bool bRunsAlong{ !AlwaysExclude.Contains(Pair.Key) && CrowdZones::RunsAlong(Zone, Samples, Run) };
		if (!bRunsAlong) {
			const float Reach{ Zone.BuiltWidth + 2.f * Tuning.Routes.CorridorKeepOutMargin };
			Excluded.Add({ Zone.BuiltCentreLine, Reach, Zone.BuiltBounds.ExpandBy(FVector(Reach, Reach, Tuning.Layout.FloorTolerance)) });
		}
	}
	if (Excluded.IsEmpty()) return NavData.GetDefaultQueryFilter();
	return FCrowdZoneQueryFilter::Make(NavData, MoveTemp(Excluded), { Points[0].Location, Points.Last().Location }, Tuning.Layout.FloorTolerance);
}

namespace CrowdZones {
	// How far apart a route's points are taken when it is looked at against a zone (cm)
	constexpr double RouteSampleCm{ 25. };

	// The points of a route's pulled-taut line, those of its portals
	inline TArray<FVector> PulledLine(const FNavCorridor& Corridor) {
		TArray<FVector> Line;
		Line.Reserve(Corridor.Portals.Num());
		for (const FNavCorridorPortal& Portal : Corridor.Portals) Line.Add(Portal.Location);
		return Line;
	}

	// Calls Visit(Point) for the points of Line every RouteSampleCm (and its corners)
	template <class FVisit> void ForEachSample(TConstArrayView<FVector> Line, FVisit&& Visit) {
		for (int32 i{ 1 }; i < Line.Num(); ++i) {
			const int32 Steps{ FMath::Max<int32>(1, FMath::CeilToInt32(FVector::Dist(Line[i - 1], Line[i]) / RouteSampleCm)) };
			for (int32 Step{}; Step <= Steps; ++Step) Visit(FMath::Lerp(Line[i - 1], Line[i], double(Step) / Steps));
		}
	}

	// Whether a point is in the zone (its box first: most points are nowhere near)
	inline bool ZoneHas(const FCrowdZone& Zone, const FVector& Point, double FloorTolerance) {
		return Zone.MayContain(Point, 0., FloorTolerance) && CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Point, FloorTolerance);
	}
}

int32 UCrowdZoneSubsystem::FindCorridorAgainstFlow(const FNavCorridor& Corridor) const {
	if (Corridor.Portals.Num() < 2) return INDEX_NONE;
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	const double FloorTolerance{ Tuning.Layout.FloorTolerance };
	const TArray<FVector> Pulled{ CrowdZones::PulledLine(Corridor) };
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved || !GetStorage(Pair.Key) || !CrowdZoneFlow::IsMandatoryOneWay(Zone.BuiltSettings) || Zone.BuiltCentreLine.Num() < 2) continue;
		// How far along the zone's line (cm from its start; its flow is along it) the route is at the first and the last of its points inside
		double First{}, Last{};
		bool bAny{ false };
		CrowdZones::ForEachSample(Pulled, [&](const FVector& Point) {
			if (!CrowdZones::ZoneHas(Zone, Point, FloorTolerance)) return;
			const double Along{ CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Point, 1) };
			if (!bAny) First = Along;
			Last = Along;
			bAny = true;
		});
		// A route that starts in the zone (the agent stands in it) backs out of it as far as the search let it (ZoneBackOutCm)
		if (bAny && Last - First < -double(Tuning.RouteChoice.ZoneBackOutCm)) return Pair.Key;
	}
	return INDEX_NONE;
}

FNavCorridorParams UCrowdZoneSubsystem::TightCorridorParams(const FNavCorridorParams& Params) const {
	FNavCorridorParams Tight{ Params };
	Tight.SetFromWidth(UCrowdLaneSettings::Get().Routes.TightCorridorWidth);
	return Tight;
}

bool UCrowdZoneSubsystem::CorridorCutsZone(const FNavCorridor& Corridor, const FNavigationPath& Path, TConstArrayView<int32> RoutedZones) const {
	if (Corridor.Portals.IsEmpty() || Path.GetPathPoints().Num() < 2) return false;
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	const double FloorTolerance{ Tuning.Layout.FloorTolerance };
	const TArray<FVector> PathSamples{ CrowdLaneRouting::SamplePath(CrowdZones::PathPoints(Path)) };
	const TArray<FVector> Pulled{ CrowdZones::PulledLine(Corridor) };
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved || !GetStorage(Pair.Key) || !CrowdZoneFlow::IsLaneOnly(Zone.BuiltSettings) || RoutedZones.Contains(Pair.Key)) continue;
		// The path itself goes through it (along it, or across it): not the corridor's doing, and the search's costs already judged it
		if (PathSamples.ContainsByPredicate([&](const FVector& Sample) { return CrowdZones::ZoneHas(Zone, Sample, FloorTolerance); })) continue;
		bool bCuts{ false };
		CrowdZones::ForEachSample(Pulled, [&](const FVector& Point) { bCuts = bCuts || CrowdZones::ZoneHas(Zone, Point, FloorTolerance); });
		if (bCuts) return true;
	}
	return false;
}

void UCrowdZoneSubsystem::BuildCorridorKeepingOut(FNavCorridor& Out, const FNavigationPath& Path, const FSharedConstNavQueryFilter& Filter, const FNavCorridorParams& Params,
	TConstArrayView<int32> RoutedZones) const {
	Out.BuildFromPath(Path, Filter, Params);
	if (!CorridorCutsZone(Out, Path, RoutedZones)) return;
	Out.Reset();
	Out.BuildFromPath(Path, Filter, TightCorridorParams(Params));
}

FNavPathSharedPtr UCrowdZoneSubsystem::KeepOutOfZones(const ANavigationData& NavData, const FNavAgentProperties& Properties,
	const FNavPathSharedPtr& Path, FSharedConstNavQueryFilter& OutFilter) const {
	OutFilter = NavData.GetDefaultQueryFilter();
	if (!Path || Path->GetPathPoints().Num() < 2) return Path;
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	TArray<int32> KeptOut;
	bool bRunsAlongOne{ false };
	const TArray<FVector> Samples{ CrowdLaneRouting::SamplePath(CrowdZones::PathPoints(*Path)) };
	for (const TPair<int32, FCrowdZone>& Pair : Zones) {
		const FCrowdZone& Zone{ Pair.Value };
		if (Zone.bRemoved || !GetStorage(Pair.Key) || !CrowdZoneFlow::IsLaneOnly(Zone.BuiltSettings)) continue;
		KeptOut.Add(Pair.Key);
		FCrowdZoneRun Run;
		bRunsAlongOne = bRunsAlongOne || CrowdZones::RunsAlong(Zone, Samples, Run);
	}
	if (!bRunsAlongOne) return Path;
	// Round all of them, not only the one it ran along: the way round one gantry is often through the next of its bank
	const TArray<FNavPathPoint>& Points{ Path->GetPathPoints() };
	return FindWayRound(NavData, FCrowdRouteAgent{ Properties }, Points[0].Location, Points.Last().Location, Path->IsPartial(), KeptOut, OutFilter);
}

FNavPathSharedPtr UCrowdZoneSubsystem::FindPathRoundZones(const ANavigationData& NavData, const FNavAgentProperties& Properties, const FVector& Start,
	const FVector& End, TConstArrayView<int32> LeftOut) const {
	const double FloorTolerance{ UCrowdLaneSettings::Get().Layout.FloorTolerance };
	TArray<int32> RoundZones;
	for (const int32 ZoneId : LeftOut) {
		const FCrowdZone* Zone{ Zones.Find(ZoneId) };
		if (!Zone || CrowdLaneRouting::IsInZone(Zone->BuiltCentreLine, Zone->BuiltWidth, Start, FloorTolerance)
			|| CrowdLaneRouting::IsInZone(Zone->BuiltCentreLine, Zone->BuiltWidth, End, FloorTolerance)) continue;
		RoundZones.Add(ZoneId);
	}
	FSharedConstNavQueryFilter Filter;
	return FindWayRound(NavData, FCrowdRouteAgent{ Properties }, Start, End, /*bPartialAllowed*/ false, RoundZones, Filter);
}

FNavPathSharedPtr UCrowdZoneSubsystem::FindWayRound(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FVector& Start,
	const FVector& End, bool bPartialAllowed, TConstArrayView<int32> LeftOut, FSharedConstNavQueryFilter& OutFilter) const {
	// One list for both the filter and the check after
	TArray<const FCrowdZone*> LeftOutZones;
	TArray<FCrowdZoneQueryFilter::FZone> Excluded;
	for (const int32 ZoneId : LeftOut) {
		if (const FCrowdZone* Zone{ Zones.Find(ZoneId) }) {
			LeftOutZones.Add(Zone);
			Excluded.Add({ Zone->BuiltCentreLine, Zone->BuiltWidth });
		}
	}
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	OutFilter = FCrowdZoneQueryFilter::Make(NavData, MoveTemp(Excluded), { Start, End }, Tuning.Layout.FloorTolerance);
	const FNavPathSharedPtr Round{ CrowdZones::FindNavPath(NavData, Agent.Properties, Start, End, OutFilter, this) };
	if (!Round || (Round->IsPartial() && !bPartialAllowed)) {
		UE_LOG(LogCrowdZones, Verbose, TEXT("Way round %d zone(s): %s"), LeftOut.Num(), Round ? TEXT("only a partial navmesh path") : TEXT("no navmesh path"));
		return nullptr;
	}
	const TArray<FVector> Samples{ CrowdLaneRouting::SamplePath(CrowdZones::PathPoints(*Round)) };
	for (int32 i{}; i < LeftOutZones.Num(); ++i) {
		const FCrowdZone* Zone{ LeftOutZones[i] };
		FCrowdZoneRun Run;
		// An agent standing in the zone walking out of it (the way round starts inside it) isn't going along it
		const bool bStartsInside{ CrowdLaneRouting::IsInZone(Zone->BuiltCentreLine, Zone->BuiltWidth, Start, Tuning.Layout.FloorTolerance) };
		if (CrowdZones::RunsAlong(*Zone, Samples, Run) && !(bStartsInside && Run.PathIn.Equals(Samples[0], 1.))) {
			UE_LOG(LogCrowdZones, Verbose, TEXT("Way round still runs along a left-out zone, from %s to %s"), *Run.PathIn.ToCompactString(),
				*Run.PathOut.ToCompactString());
			return nullptr;
		}
	}
	return Round;
}

UCrowdZoneSubsystem::FRouteAttempt UCrowdZoneSubsystem::PlanAlong(const ANavigationData& NavData, const FCrowdRouteAgent& Agent,
	const FNavigationPath& NavPath, const FVector& End, const FNavCorridorParams& Params, const FSharedConstNavQueryFilter& Filter,
	TConstArrayView<int32> Closed, TConstArrayView<int32> AgainstFlow, double Now, FNavCorridor& OutCorridor) {
	OutCorridor.Reset();
	FRouteAttempt Attempt;
	const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
	// The zones the route has gone along so far (and those closed): a piece of navmesh that ends at one's mouth doesn't cut it
	TArray<int32> UsedZones{ Closed };
	const auto AppendNavmesh = [&](const FNavigationPath& Path) {
		FNavCorridor Piece;
		BuildCorridorKeepingOut(Piece, Path, Filter, Params, UsedZones);
		CrowdLaneRouting::AppendPortals(Piece.Portals, OutCorridor);
	};
	// Navmesh paths to and from lanes keep out of the zones closed to the agent too
	// With its own costs while no zone is gone round (a way round is found keeping out of the closed zones, by Filter)
	const FSharedConstNavQueryFilter& SearchFilter{ Closed.IsEmpty() && Agent.CostFilter.IsValid() ? Agent.CostFilter : Filter };
	const auto FindPath = [&](const FVector& From, const FVector& To) {
		const FNavPathSharedPtr Found{ CrowdZones::FindNavPath(NavData, Agent.Properties, From, To, SearchFilter, this) };
		// A goal inside a way it may not take costs FLT_MAX to reach (Detour doesn't skip a goal's step): no path
		return Found && Found->GetCost() >= double(FLT_MAX) * 0.5 ? FNavPathSharedPtr() : Found;
	};
	// The route's ends: an agent in a zone, or going to a place in one, is let through it whichever way
	const FVector Start{ NavPath.GetPathPoints()[0].Location };
	// A lane stretch walkable on the navmesh in straight lines (an obstacle placed in the zone blocks the lanes it crosses)
	const auto IsClear = [&](TConstArrayView<FVector> Points) {
		FVector Hit;
		for (int32 i{}; i + 1 < Points.Num(); ++i) {
			if (NavData.Raycast(Points[i], Points[i + 1], Hit, NavData.GetDefaultQueryFilter(), this)) return false;
		}
		return true;
	};

	// Along the navmesh path until it runs along a zone; the navmesh up to a clear lane there, the lane, then on from where
	// it leaves it. A zone none of whose lanes can be taken is walked on the navmesh (and not looked at again)
	FNavPathSharedPtr Remaining;	// owns the path Current points into, after the first lane
	const FNavigationPath* Current{ &NavPath };
	double WalkedBefore{};	// how far the route has gone up to Current's start
	FCrowdZoneHit Hit;
	// The route can't go through this zone (its way closed, or none of its lanes takeable): BuildRoute goes round it or waits
	const auto CloseZone = [&Attempt](const FCrowdZoneHit& Closing, bool bOnlyAsked) {
		Attempt.ClosedZone = Closing.ZoneId;
		Attempt.ClosedRun = Closing.Run;
		Attempt.bOnlyAsked = bOnlyAsked;
	};
	while (UsedZones.Num() - Closed.Num() < Tuning.Routes.MaxZonesPerRoute && FindZoneHit(CrowdZones::PathPoints(*Current), UsedZones, Hit)) {
		UsedZones.Add(Hit.ZoneId);
		// Its way through the zone may be closed to it (one-way the other way, an alternating zone going the other way)
		const FCrowdZone& Zone{ Zones[Hit.ZoneId] };
		// Starting in it counts only past its entrance: those waiting there get pushed a little way in, and would otherwise
		// all be let through, so it never empties
		const bool bEndInIt{ (CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Start, Tuning.Layout.FloorTolerance)
				&& CrowdLaneRouting::DepthInZone(Zone.BuiltCentreLine, Start, Hit.Run.Direction) > CrowdZones::EntranceDepthOf(Zone.BuiltCentreLine))
			|| CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, End, Tuning.Layout.FloorTolerance) };
		// A kind of zone the agent never goes through (its personality's BlockedZones: a standard gantry, an escalator) is closed to it:
		// round it, or nowhere. Not one it already stands in (pushed in: it walks out)
		if (Agent.LanePreference.BlockedZones != ECrowdZoneKind::None && !bEndInIt && EnumHasAnyFlags(KindsOf(Zone), Agent.LanePreference.BlockedZones)) {
			UE_LOG(LogCrowdZones, Verbose, TEXT("Zone %d is a kind this agent never goes through"), Hit.ZoneId);
			CloseZone(Hit, false);
			return Attempt;
		}
		// Going against its flow (BuildRoute chose to): through it on the navmesh, as no lane goes its way. An agent that
		// might go against it only asks: if it does go against it, it waits for nothing and mustn't hold the zone up
		const bool bOnlyAsk{ !Zone.BuiltSettings.bFlowMandatory && Agent.LanePreference.MayGoAgainstFlow() };
		const ECrowdZoneAccess Access{ AgainstFlow.Contains(Hit.ZoneId) ? ECrowdZoneAccess::Allowed
			: CheckAccess(Hit.ZoneId, Hit.Run.Direction, Agent.Entity, bEndInIt, Now, !bOnlyAsk) };
		if (Access != ECrowdZoneAccess::Allowed) {
			UE_LOG(LogCrowdZones, Verbose, TEXT("Zone %d closed to this way (%d): %s"), Hit.ZoneId, Hit.Run.Direction,
				Access == ECrowdZoneAccess::WrongWay ? TEXT("one-way the other way") : TEXT("going the other way for now"));
			CloseZone(Hit, bOnlyAsk);
			return Attempt;
		}
		// A zone only routes along its lanes may go through (a gantry, a one-way zone, an escalator), none of whose lanes it
		// can take: closed to it (round it, or wait), not walked through on the navmesh, where nothing queues it, holds it at
		// the gate or re-routes it when the zone turns (it went through gantries ungated, against their new way, 2026-11-17).
		// Not one it starts in (pushed in: it walks out), nor one it goes through against its flow by choice
		const bool bClosedIfUntaken{ CrowdZoneFlow::IsLaneOnly(Zone.BuiltSettings) && !bEndInIt && !AgainstFlow.Contains(Hit.ZoneId) };
		// Logged once per zone at Log level: a lane blocked for good (an obstacle on it, a navmesh gap at its mouth) keeps the
		// zone closed to every route through it
		const auto CloseUntaken = [&]() {
			UE_LOG(LogCrowdZones, Verbose, TEXT("Zone %d: no lane of it can be taken, closed to this route"), Hit.ZoneId);
			if (!UntakenZonesLogged.Contains(Hit.ZoneId)) {
				UntakenZonesLogged.Add(Hit.ZoneId);
				UE_LOG(LogCrowdZones, Log, TEXT("Zone %d closed to a route because none of its lanes could be taken (blocked lane, or no navmesh at its mouth?)"),
					Hit.ZoneId);
			}
			CloseZone(Hit, false);
		};
		if (Hit.Lanes.IsEmpty()) {
			if (bClosedIfUntaken) {
				CloseUntaken();
				return Attempt;
			}
			continue;
		}

		const FZoneGraphStorage& Storage{ *GetStorage(Hit.ZoneId) };
		// Cheapest for this agent first: near its path and with few other agents heading into it (its own last route's
		// claims don't count: they're about to be replaced). A lane it was stuck on a moment ago counts as crowded. On a belt,
		// a lane of the other side to its own (standing on the left, walking on the right) counts as EtiquetteLoad more
		const FCrowdStuckMemory::FEntry* Stuck{ StuckMemory.Find(Agent.Entity, Now) };
		CrowdLaneRouting::SortByCost(Hit.Lanes,
			[this, &Agent, Stuck, &Tuning, &Zone](const FCrowdLaneCrossing& Crossing) {
				const bool bStuckOn{ Stuck && Stuck->Lanes.Contains(FCrowdLaneKey{ Crossing.ZoneId, Crossing.LaneIndex }) };
				const bool bOtherSide{ !Zone.StandingLanes.IsEmpty() && Zone.IsStandingLane(Crossing.LaneIndex) == Agent.LanePreference.bWalksOnBelts };
				return GetLaneLoad(Crossing.ZoneId, Crossing.LaneIndex, Agent.Entity) + (bStuckOn ? Tuning.Stuck.StuckLaneLoad : 0)
					+ (bOtherSide ? Tuning.Belts.EtiquetteLoad : 0);
			},
			Agent.LanePreference, Tuning.LaneChoice);
		bool bTaken{ false };
		for (const FCrowdLaneCrossing& Crossing : Hit.Lanes) {
			// Walked in and out on its own line across the zone's mouths; failing that (an obstacle on that line, or no navmesh
			// path to where it starts), aimed at the lane's ends
			for (const FCrowdLaneFunnel& Funnel : { FunnelFor(NavData, Zone, Storage, Crossing, Hit.Run), FCrowdLaneFunnel() }) {
				const TArray<FNavCorridorPortal> Walk{ CrowdLaneRouting::StretchPortals(Storage, Crossing, Funnel) };
				TArray<FVector> Stretch;
				for (const FNavCorridorPortal& Portal : Walk) Stretch.Add(Portal.Location);
				if (Stretch.Num() < 2 || !IsClear(Stretch)) continue;
				// Partial paths stop short of where they were asked to go: a lane they don't reach isn't taken (leaving it may
				// be partial only if the whole route was). Joined and left where the stretch is walked in and out
				const FNavPathSharedPtr ToLane{ FindPath(Current->GetPathPoints()[0].Location, Stretch[0]) };
				const FNavPathSharedPtr FromLane{ ToLane && !ToLane->IsPartial() ? FindPath(Stretch.Last(), End) : nullptr };
				if (!FromLane || (FromLane->IsPartial() && !NavPath.IsPartial())) continue;

				UE_LOG(LogCrowdZones, Verbose, TEXT("Zone %d lane %d taken (%d others heading into it), %s to %s"), Crossing.ZoneId, Crossing.LaneIndex,
					GetLaneLoad(Crossing.ZoneId, Crossing.LaneIndex, Agent.Entity), *Stretch[0].ToCompactString(), *Stretch.Last().ToCompactString());
				// On the lane until it should be through: the route so far, the walk to the lane, along it
				const double ToLaneLength{ ToLane->GetLength() };
				const double StretchLength{ CrowdLaneRouting::Length(Stretch) };
				Attempt.Taken.Add({ { Crossing.ZoneId, Crossing.LaneIndex },
					Now + CrowdLaneRouting::ClaimSeconds(WalkedBefore, ToLaneLength, StretchLength,
					CrowdZones::ClaimSpeed(Zone, Agent, Tuning.LaneChoice), Tuning.LaneChoice.MinClaimSpeed) });
				WalkedBefore += ToLaneLength + StretchLength;
				// One portal where the navmesh path ends and the stretch starts (the same place across), and where it ends and
				// the next navmesh path starts
				AppendNavmesh(*ToLane);
				CrowdLaneRouting::AppendLaneStretch(Walk, OutCorridor);
				Remaining = FromLane;
				Current = Remaining.Get();
				bTaken = true;
				break;
			}
			if (bTaken) break;
			UE_LOG(LogCrowdZones, Verbose, TEXT("Zone %d lane %d: not clear, or can't be reached or left on the navmesh"), Crossing.ZoneId, Crossing.LaneIndex);
		}
		if (!bTaken && bClosedIfUntaken) {
			CloseUntaken();
			return Attempt;
		}
	}
	AppendNavmesh(*Current);
	Attempt.bPlanned = OutCorridor.IsValid();
	return Attempt;
}
