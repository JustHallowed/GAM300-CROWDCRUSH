#include "CrowdAgentCostFilter.h"
#include "CrowdLaneRouting.h"
#include "CrowdLaneSettings.h"
#include "CrowdLift.h"
#include "CrowdNavPolygon.h"
#include "CrowdRouteChoice.h"
#include "NavigationData.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastNavMesh.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshQuery.h"

namespace {
	// Mixed into a lift's id to make an agent's misjudging of it its own (not the same factor as a zone with that number)
	constexpr int32 LiftNoiseKeySalt{ 0x4C1F7 };

	// The search's guess of what's left is this share of the cheapest a centimetre can cost: a bit less, so rounding never makes it
	// more
	constexpr double HeuristicSafety{ 0.999 };

	// The way (0 along the zone's line, 1 against it) a step from A to B goes through a zone: by the line's direction at the
	// step's middle (its nearest segment)
	int32 WayOf(const FCrowdZoneCost& Zone, const FVector& A, const FVector& B) {
		const FVector2D Middle{ FVector2D(A + B) * 0.5 };
		double Nearest{ TNumericLimits<double>::Max() };
		FVector2D Direction{ FVector2D::ZeroVector };
		for (int32 i{ 1 }; i < Zone.CentreLine.Num(); ++i) {
			const FVector2D From{ Zone.CentreLine[i - 1] }, To{ Zone.CentreLine[i] };
			const FVector2D Segment{ To - From };
			const double LengthSquared{ Segment.SizeSquared() };
			const double Along{ LengthSquared > UE_SMALL_NUMBER ? FMath::Clamp(FVector2D::DotProduct(Middle - From, Segment) / LengthSquared, 0., 1.) : 0. };
			const double DistanceSquared{ FVector2D::DistSquared(Middle, From + Segment * Along) };
			if (DistanceSquared < Nearest) {
				Nearest = DistanceSquared;
				Direction = Segment;
			}
		}
		// Against the line only when the step clearly goes against it (more than 120 degrees from it, AlongZoneCos): a step across a wide zone,
		// or a side entry, is not a way against its flow (which is not a way at all where it is mandatory); it counts as along it
		const FVector2D Step{ FVector2D(B - A) };
		return FVector2D::DotProduct(Step, Direction) < -CrowdLaneRouting::AlongZoneCos * Step.Size() * Direction.Size() ? 1 : 0;
	}
}

FCrowdAgentCostFilter::FCrowdAgentCostFilter(const FRecastQueryFilter& Default, TSharedRef<const FCrowdZoneCostSnapshot> InSnapshot, TSharedPtr<const FCrowdDensityField> InDensity,
	const FCrowdRoutePreference& InPreference, const FCrowdRouteChoiceTuning& InTuning, TConstArrayView<int32> OwnZones, const FVector& InOrigin)
	: FRecastQueryFilter(Default), Snapshot(InSnapshot), Density(InDensity.IsValid() && !InDensity->IsEmpty() ? InDensity : nullptr) /* an empty field is the same as none: no lookups */, Preference(InPreference), Tuning(InTuning), Origin(InOrigin) {
	// Detour only asks a virtual filter about each step
	SetIsVirtual(true);
	const double Walk{ FMath::Max(double(Preference.WalkSpeedCmPerSecond), 1.) };

	// What each zone is to this agent as a whole: which way it crosses a belt, and what getting in costs
	Judged.SetNum(Snapshot->Zones.Num());
	double LeastNoise{ 1. };
	for (int32 Index{}; Index < Judged.Num(); ++Index) {
		const FCrowdZoneCost& Zone{ Snapshot->Zones[Index] };
		FZoneJudgement& Out{ Judged[Index] };
		Out.Noise = CrowdRouteChoice::NoiseFactor(Preference.Seed, Zone.ZoneId, double(Preference.PerceptionNoise));
		LeastNoise = FMath::Min(LeastNoise, Out.Noise);
		const bool bOwn{ OwnZones.Contains(Zone.ZoneId) };
		// How much of its queue it sees from where it plans (from the nearest point of the zone's box)
		const double Seen{ CrowdRouteChoice::Visibility(FMath::Sqrt(Zone.Bounds.ComputeSquaredDistanceToPoint(Origin)), Tuning) };
		// An agent already in the zone (pushed in, or its path starts there) can back out the way it came, a little (ZoneBackOutCm)
		Out.bOriginInside = CrowdLaneRouting::IsInZone(Zone.CentreLine, Zone.Width, Origin, Snapshot->FloorTolerance);
		if (Out.bOriginInside) Out.OriginAlong = CrowdLaneRouting::DepthInZone(Zone.CentreLine, Origin, 1);
		for (int32 Way{}; Way < 2; ++Way) {
			Out.Ways[Way] = CrowdRouteChoice::JudgeZoneWay(Zone, Way, bOwn, Preference, Tuning, Out.Noise, Seen);
		}
	}

	// What each lift's link is to this agent: the trip's wait, ride, crowd and reluctance as its weights feel them (in cm of its walking), a little
	// misjudged like a zone is. Whether routes use lifts at all is a setting
	const FCrowdLiftTuning& LiftTuning{ UCrowdLaneSettings::Get().Lift };
	bLiftsUsable = LiftTuning.bRoutesUseLifts;
	LiftCosts.SetNum(Snapshot->LiftLinks.Num());
	for (int32 Index{}; Index < LiftCosts.Num(); ++Index) {
		const FCrowdLiftLinkCost& Link{ Snapshot->LiftLinks[Index] };
		const double Noise{ CrowdRouteChoice::NoiseFactor(Preference.Seed, Link.LiftId + LiftNoiseKeySalt, double(Preference.PerceptionNoise)) };
		LeastNoise = FMath::Min(LeastNoise, Noise);
		for (const CrowdLift::ELiftDirection Direction : { CrowdLift::ELiftDirection::Up, CrowdLift::ELiftDirection::Down }) {
			const CrowdLift::FTrip& Trip{ Link.TripOf(Direction, Preference.bDisabled) };
			const double Seconds{ Trip.bAvailable ? CrowdLift::TripCostSeconds(Trip, Preference.bDisabled, Preference, LiftTuning) : 0. };
			LiftCosts[Index].Set(Direction, Trip.bAvailable ? Seconds * Walk * Noise : double(DT_UNWALKABLE_POLY_COST));
		}
	}

	// The search's guess of what's left must not be more than the cheapest a centimetre can cost: a belt's way at the agent's time
	// weight, in a zone it misjudges for the better (a bigger guess finds a path that isn't the cheapest)
	const double Cheapest{ FMath::Min(1., double(Preference.TimeWeight) * Walk / (Walk + double(Snapshot->MaxBeltCmPerSecond))) * LeastNoise };
	LeastCostPerCm = HeuristicSafety * Cheapest;
	setHeuristicScale(dtReal(LeastCostPerCm));
}

FSharedConstNavQueryFilter FCrowdAgentCostFilter::Make(const ANavigationData& NavData, TSharedRef<const FCrowdZoneCostSnapshot> Snapshot, TSharedPtr<const FCrowdDensityField> Density,
	const FCrowdRoutePreference& Preference, const FCrowdRouteChoiceTuning& Tuning, TConstArrayView<int32> OwnZones, const FVector& Origin) {
	const FSharedConstNavQueryFilter Default{ NavData.GetDefaultQueryFilter() };
	if (!Default.IsValid() || !Cast<ARecastNavMesh>(&NavData)) return Default;
	const FRecastQueryFilter* RecastDefault{ static_cast<const FRecastQueryFilter*>(Default->GetImplementation()) };
	if (!RecastDefault) return Default;
	FSharedNavQueryFilter Filter{ Default->GetCopy() };
	const FCrowdAgentCostFilter Costs(*RecastDefault, Snapshot, Density, Preference, Tuning, OwnZones, Origin);
	Filter->SetFilterImplementation(&Costs);
	return Filter;
}

int32 FCrowdAgentCostFilter::IndexOfZone(int32 ZoneId) const {
	return ZoneId == INDEX_NONE ? INDEX_NONE : Snapshot->IndexOfZone.FindRef(ZoneId, INDEX_NONE);
}

FCrowdZonesOfPolygon FCrowdAgentCostFilter::FindPolygonZones(dtPolyRef Ref, const dtMeshTile* Tile, const dtPoly* Poly) const {
	if (!Tile || !Poly || Poly->vertCount == 0 || Snapshot->Zones.IsEmpty() || !Snapshot->Polygons.IsValid()) return {};
	const FCrowdPolygonZones& Known{ *Snapshot->Polygons };
	{
		FScopeLock Lock(&Known.Lock);
		if (const FCrowdZonesOfPolygon* Cached{ Known.ZonesOf.Find(Ref) }) return *Cached;
	}
	const FCrowdNavPolygon Polygon(*Tile, *Poly);
	const FBox PolygonBox{ Polygon.Box.ExpandBy(FVector(0., 0., Snapshot->FloorTolerance)) };
	FCrowdZonesOfPolygon PolygonZones;
	for (const FCrowdZoneCost& Zone : Snapshot->Zones) {
		if (!Zone.Bounds.Intersect(PolygonBox)) continue;
		// The zone it is in: its centre in the zone, or the zone's line through it (a large polygon of a passage has its centre outside); the
		// first such zone
		const bool bIn{ Polygon.IsIn(Zone.CentreLine, Zone.Width, Snapshot->FloorTolerance) };
		if (bIn && PolygonZones.InZoneId == INDEX_NONE) PolygonZones.InZoneId = Zone.ZoneId;
		if (bIn || Polygon.MeasureInZone(Zone.CentreLine, Zone.Width, Snapshot->FloorTolerance).bOverlaps) PolygonZones.OverlappedZoneIds.Add(Zone.ZoneId);
	}
	FScopeLock Lock(&Known.Lock);
	Known.ZonesOf.Add(Ref, PolygonZones);
	return PolygonZones;
}

int32 FCrowdAgentCostFilter::ZoneIndexOfPolygon(dtPolyRef Ref, const dtMeshTile* Tile, const dtPoly* Poly) const {
	if (Snapshot->Polygons.IsValid()) {
		const FCrowdPolygonZones& Known{ *Snapshot->Polygons };
		FScopeLock Lock(&Known.Lock);
		if (const FCrowdZonesOfPolygon* Cached{ Known.ZonesOf.Find(Ref) }) return IndexOfZone(Cached->InZoneId);
	}
	return IndexOfZone(FindPolygonZones(Ref, Tile, Poly).InZoneId);
}

bool FCrowdAgentCostFilter::IsForbiddenWay(int32 ZoneIndex, int32 Way, const FVector& StepEnd) const {
	const FZoneJudgement& Judgement{ Judged[ZoneIndex] };
	if (!Judgement.Ways[Way].bForbidden) return false;
	// Backing out of the zone it stands in: not through it (how far from where it stands the step ends, going that way along the line)
	const FCrowdZoneCost& Cost{ Snapshot->Zones[ZoneIndex] };
	const double AlongFromOriginCm{ (Way == 0 ? 1. : -1.) * (CrowdLaneRouting::DepthInZone(Cost.CentreLine, StepEnd, 1) - Judgement.OriginAlong) };
	return !Judgement.bOriginInside || AlongFromOriginCm > double(Tuning.ZoneBackOutCm);
}

bool FCrowdAgentCostFilter::IsForbiddenStepThrough(int32 ZoneIndex, const FVector& A, const FVector& B) const {
	const FCrowdZoneCost& Cost{ Snapshot->Zones[ZoneIndex] };
	const CrowdLaneRouting::FStepInZone StepInZone{ CrowdLaneRouting::MeasureStepInZone(Cost.CentreLine, Cost.Width, A, B, Snapshot->FloorTolerance) };
	// Only grazing its mouth: not through it
	if (StepInZone.InsideCm <= 0. || StepInZone.DepthCm < CrowdLaneRouting::ThroughDepthCm(Cost.CentreLine)) return false;
	const int32 Way{ StepInZone.AlongCm >= 0. ? 0 : 1 };
	// A kind of zone it never uses: no way in it at all, across it too (as a step in the zone's own polygons)
	const FZoneJudgement& Judgement{ Judged[ZoneIndex] };
	if (Judgement.Ways[0].bForbidden && Judgement.Ways[1].bForbidden) return IsForbiddenWay(ZoneIndex, Way, B);
	// Otherwise only a step along it goes one of its ways: one across it goes neither
	if (FMath::Abs(StepInZone.AlongCm) < CrowdLaneRouting::AlongZoneCos * StepInZone.InsideCm) return false;
	return IsForbiddenWay(ZoneIndex, Way, B);
}

bool FCrowdAgentCostFilter::LiftLinkCost(const dtReal* Start, const dtMeshTile* Tile, const dtPoly* Poly, double& OutCm) const {
	if (!Tile || !Poly || !Tile->header || Poly->getType() == DT_POLYTYPE_GROUND) return false;
	const int32 PolyIndex{ int32(Poly - Tile->polys) };
	for (int32 i{}; i < Tile->header->offMeshConCount; ++i) {
		const dtOffMeshConnection& Connection{ Tile->offMeshCons[i] };
		if (int32(Connection.poly) != PolyIndex) continue;
		// Whose link it is: the lift whose lobbies its two ends fit best (the same rule as UCrowdLiftSubsystem::FindLeg, which says what a route rides).
		// A scan of the few lifts' links, only for the polygon of a link: no other step comes here
		const FVector EndA{ Recast2UnrealPoint(FVector(Connection.pos[0], Connection.pos[1], Connection.pos[2])) };
		const FVector EndB{ Recast2UnrealPoint(FVector(Connection.pos[3], Connection.pos[4], Connection.pos[5])) };
		int32 Best{ INDEX_NONE };
		double BestFit{ -1. };
		bool bBestAIsLow{ false };
		for (int32 Index{}; Index < Snapshot->LiftLinks.Num() && LiftCosts.IsValidIndex(Index); ++Index) {
			bool bAIsLow;
			const double Fit{ CrowdLift::MatchLink(EndA, EndB, Snapshot->LiftLinks[Index].LowLobby, Snapshot->LiftLinks[Index].HighLobby, bAIsLow) };
			if (Fit < 0. || (Best != INDEX_NONE && Fit >= BestFit)) continue;
			Best = Index;
			BestFit = Fit;
			bBestAIsLow = bAIsLow;
		}
		// Not a lift's link (a level's own, say): costed like any step
		if (Best == INDEX_NONE) return false;
		if (!bLiftsUsable) {
			OutCm = double(DT_UNWALKABLE_POLY_COST);
			return true;
		}
		// Going up if the step starts at the lower lobby's end, down if at the upper one's
		const bool bFromA{ dtVdistSqr(Start, &Connection.pos[0]) <= dtVdistSqr(Start, &Connection.pos[3]) };
		const bool bGoingUp{ bFromA == bBestAIsLow };
		OutCm = LiftCosts[Best].Of(bGoingUp ? CrowdLift::ELiftDirection::Up : CrowdLift::ELiftDirection::Down);
		// Never less than its length at the least a centimetre costs: the link skips its distance, and a cheap trip (the cabin here, light weights)
		// could otherwise cost less than the search's guess of getting along it
		if (OutCm < double(DT_UNWALKABLE_POLY_COST)) OutCm = FMath::Max(OutCm, LeastCostPerCm * double(dtVdist(&Connection.pos[0], &Connection.pos[3])));
		return true;
	}
	return false;
}

dtReal FCrowdAgentCostFilter::getVirtualCost(const dtReal* pa, const dtReal* pb, const dtPolyRef PrevRef, const dtMeshTile* PrevTile, const dtPoly* PrevPoly,
	const dtPolyRef CurRef, const dtMeshTile* CurTile, const dtPoly* CurPoly, const dtPolyRef NextRef, const dtMeshTile* NextTile, const dtPoly* NextPoly) const {
	// A lift's link: what the trip costs this agent, not what its length would
	double LiftCm{};
	if (LiftLinkCost(pa, CurTile, CurPoly, LiftCm)) return dtReal(LiftCm);
	const dtReal Length{ dtVdist(pa, pb) };
	// What the navmesh charges for a centimetre of this area: an area that costs more or less is kept (not the fixed cost of
	// entering one, which isn't per centimetre)
	const double AreaFactor{ double(getAreaCost(CurPoly->getArea())) };
	const double Walk{ FMath::Max(double(Preference.WalkSpeedCmPerSecond), 1.) };

	CrowdRouteChoice::FStep Step;
	Step.LengthCm = float(Length);
	// Recast's up is its second axis
	Step.ClimbCm = float(pb[1] - pa[1]);

	const FVector A{ Recast2UnrealPoint(FVector(pa[0], pa[1], pa[2])) }, B{ Recast2UnrealPoint(FVector(pb[0], pb[1], pb[2])) };
	const FCrowdZonesOfPolygon PolygonZones{ FindPolygonZones(CurRef, CurTile, CurPoly) };
	// Through a zone a way it may not go: not a way at all (Detour skips a step of this cost), whichever polygon the step is in
	for (const int32 OverlappedZoneId : PolygonZones.OverlappedZoneIds) {
		const int32 OverlappedIndex{ IndexOfZone(OverlappedZoneId) };
		if (OverlappedIndex != INDEX_NONE && IsForbiddenStepThrough(OverlappedIndex, A, B)) return dtReal(DT_UNWALKABLE_POLY_COST);
	}
	const int32 Zone{ IndexOfZone(PolygonZones.InZoneId) };
	if (Zone == INDEX_NONE) {
		// Open floor: how crowded it is where the step is (its middle)
		if (Density.IsValid()) {
			const FVector Middle{ Recast2UnrealPoint(FVector((pa[0] + pb[0]) * 0.5, (pa[1] + pb[1]) * 0.5, (pa[2] + pb[2]) * 0.5)) };
			// A crowd it can't see from here isn't there for it (vision off, reach 0: no distance to measure in the search's hot path)
			const double Seen{ Tuning.VisionReachCm > 0.f ? CrowdRouteChoice::Visibility(FVector::Dist(Middle, Origin), Tuning) : 1. };
			if (Seen > 0.) Step.DensityPerM2 = float(double(Density->DensityAt(Middle)) * Seen);
		}
		return dtReal(double(CrowdRouteChoice::StepCost(Step, true, Preference, Tuning).Total) * Walk * AreaFactor);
	}

	const FCrowdZoneCost& Cost{ Snapshot->Zones[Zone] };
	const FZoneJudgement& Judgement{ Judged[Zone] };
	const int32 Way{ WayOf(Cost, A, B) };
	const CrowdRouteChoice::FWayJudgement& ThisWay{ Judgement.Ways[Way] };
	// In the zone's own polygons any step is one of its ways (WayOf: across counts as along), so a kind of zone the agent never uses refuses
	// a step across it too, as IsForbiddenStepThrough does; against a mandatory flow is no way either. Backing out a little still is
	if (IsForbiddenWay(Zone, Way, B)) return dtReal(DT_UNWALKABLE_POLY_COST);
	// Inside a zone only the zone's own numbers count (its zone graph: line, belt, lane loads, gate), not the navmesh's: the climb is the
	// zone line's slope, not the polygons' heights, and the navmesh's area cost doesn't scale it. The steps only say how far along it goes
	const double ClimbPerCm{ Cost.LengthCm > 0.f && Cost.CentreLine.Num() >= 2 ? (Cost.CentreLine.Last().Z - Cost.CentreLine[0].Z) / double(Cost.LengthCm) : 0. };
	Step.ClimbCm = float((Way == 0 ? ClimbPerCm : -ClimbPerCm) * double(Length));
	Step.BeltCmPerSecond = Cost.Ways[Way].BeltCmPerSecond;
	Step.WalkLoadPerLane = ThisWay.WalkLoad;
	Step.StandLoadPerLane = ThisWay.StandLoad;
	Step.LaneStretchCm = Cost.LengthCm;
	double Total{ double(CrowdRouteChoice::StepCost(Step, ThisWay.bWalks, Preference, Tuning).Total) * Walk * Judgement.Noise };
	// Getting in: where a queue forms, once, not for every polygon of the zone. Not for a path that starts in the zone (no polygon
	// before: it is in already)
	if (PrevPoly && ZoneIndexOfPolygon(PrevRef, PrevTile, PrevPoly) != Zone) Total += ThisWay.EntryCm;
	return dtReal(Total);
}
