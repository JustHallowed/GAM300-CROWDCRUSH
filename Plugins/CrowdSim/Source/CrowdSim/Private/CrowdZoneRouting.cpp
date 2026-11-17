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
		if (!CrowdLaneRouting::FindZoneRun(Samples, Zone.Value.BuiltCentreLine, Zone.Value.BuiltWidth, Tuning.Routes.MinLaneStretch,
			Tuning.Layout.FloorTolerance, Run)) {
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
	OutHit.Lanes = CrowdLaneRouting::LanesForRun(OutHit.Run, *GetStorage(OutHit.ZoneId), Tuning.Routes.MinLaneStretch);
	for (FCrowdLaneCrossing& Crossing : OutHit.Lanes) Crossing.ZoneId = OutHit.ZoneId;
	return true;
}

ECrowdRouteResult UCrowdZoneSubsystem::BuildRoute(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FNavigationPath& NavPath,
	const FVector& End, const FNavCorridorParams& Params, FNavCorridor& OutCorridor, FNavPathSharedPtr& OutNavPath) {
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
	FSharedConstNavQueryFilter Filter{ NavData.GetDefaultQueryFilter() };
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
		OutCorridor.BuildFromPath(*ToSpot, NavData.GetDefaultQueryFilter(), Params);
		OutNavPath = ToSpot;
		return ECrowdRouteResult::ToWaitingSpot;
	};
	// Going round zones: the route from here on is the way round them, its navmesh paths keeping out of them too
	const auto GoRound = [&](TConstArrayView<int32> RoundZones, const FNavPathSharedPtr& Round, const FSharedConstNavQueryFilter& RoundFilter) {
		Closed.Append(RoundZones);
		Filter = RoundFilter;
		OutNavPath = Round;
		Path = OutNavPath.Get();
	};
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
		if (CrowdZoneFlow::ShouldGoAgainstFlow(ClosedZone.BuiltSettings, Agent.LanePreference, Agent.Speed,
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
		bRunsAlongOne = bRunsAlongOne || CrowdLaneRouting::FindZoneRun(Samples, Zone.BuiltCentreLine, Zone.BuiltWidth,
			Tuning.Routes.MinLaneStretch, Tuning.Layout.FloorTolerance, Run);
	}
	if (!bRunsAlongOne) return Path;
	// Round all of them, not only the one it ran along: the way round one gantry is often through the next of its bank
	const TArray<FNavPathPoint>& Points{ Path->GetPathPoints() };
	return FindWayRound(NavData, FCrowdRouteAgent{ Properties }, Points[0].Location, Points.Last().Location, Path->IsPartial(), KeptOut, OutFilter);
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
		if (CrowdLaneRouting::FindZoneRun(Samples, Zone->BuiltCentreLine, Zone->BuiltWidth, Tuning.Routes.MinLaneStretch, Tuning.Layout.FloorTolerance, Run)) {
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
	const auto AppendNavmesh = [&](const FNavigationPath& Path) {
		FNavCorridor Piece;
		Piece.BuildFromPath(Path, Filter, Params);
		CrowdLaneRouting::AppendPortals(Piece.Portals, OutCorridor);
	};
	// Navmesh paths to and from lanes keep out of the zones closed to the agent too
	const auto FindPath = [&](const FVector& From, const FVector& To) {
		return CrowdZones::FindNavPath(NavData, Agent.Properties, From, To, Filter, this);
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
	TArray<int32> UsedZones{ Closed };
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
