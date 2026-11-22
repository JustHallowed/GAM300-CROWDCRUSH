#include "CrowdAgentCostFilter.h"
#include "CrowdLaneRouting.h"
#include "CrowdRouteChoice.h"
#include "NavigationData.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastNavMesh.h"
#include "Detour/DetourNavMesh.h"

namespace {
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
		return FVector2D::DotProduct(FVector2D(B - A), Direction) >= 0. ? 0 : 1;
	}
}

FCrowdAgentCostFilter::FCrowdAgentCostFilter(const FRecastQueryFilter& Default, TSharedRef<const FCrowdZoneCostSnapshot> InSnapshot, TSharedPtr<const FCrowdDensityField> InDensity,
	const FCrowdRoutePreference& InPreference, const FCrowdRouteChoiceTuning& InTuning, TConstArrayView<int32> OwnZones)
	: FRecastQueryFilter(Default), Snapshot(InSnapshot), Density(InDensity.IsValid() && !InDensity->IsEmpty() ? InDensity : nullptr) /* an empty field is the same as none: no lookups */, Preference(InPreference), Tuning(InTuning) {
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
		const float Climb{ Zone.CentreLine.Num() >= 2 ? float(Zone.CentreLine.Last().Z - Zone.CentreLine[0].Z) : 0.f };
		for (int32 Way{}; Way < 2; ++Way) {
			const FCrowdZoneCost::FWay& W{ Zone.Ways[Way] };
			// An agent that already heads into the zone (its last route's claims, planning again) is not its own queue
			Out.WalkLoad[Way] = bOwn ? FMath::Max(W.WalkLoad - 1.f, 0.f) : W.WalkLoad;
			Out.StandLoad[Way] = bOwn ? FMath::Max(W.StandLoad - 1.f, 0.f) : W.StandLoad;
			const double GateWait{ bOwn ? double(W.GateWaitIfOneFewer) : double(W.GateWaitSeconds) };
			CrowdRouteChoice::FStep Whole;
			Whole.LengthCm = Zone.LengthCm;
			Whole.ClimbCm = Way == 0 ? Climb : -Climb;
			Whole.BeltCmPerSecond = W.BeltCmPerSecond;
			Whole.WalkLoadPerLane = Out.WalkLoad[Way];
			Whole.StandLoadPerLane = Out.StandLoad[Way];
			Whole.LaneStretchCm = Zone.LengthCm;
			Out.bWalks[Way] = W.BeltCmPerSecond <= 0.f || CrowdRouteChoice::WalksBelt(Whole, W.bHasWalkingLanes, GateWait, Preference, Tuning);
			double WaitSeconds{ CrowdRouteChoice::PassCost(Whole, Out.bWalks[Way], GateWait, Preference, Tuning).EntryWaitSeconds };
			// A way closed for now (an alternating zone that will turn) costs the time to turn; one that stays closed, much more
			if (!W.bOpen) WaitSeconds += double(W.bClosedForNow ? Tuning.SwitchWaitSeconds : Tuning.ClosedWaySeconds);
			Out.EntryCm[Way] = WaitSeconds * double(Preference.WaitWeight) * Walk * Out.Noise;
		}
	}

	// The search's guess of what's left must not be more than the cheapest a centimetre can cost: a belt's way at the agent's time
	// weight, in a zone it misjudges for the better (a bigger guess finds a path that isn't the cheapest)
	const double Cheapest{ FMath::Min(1., double(Preference.TimeWeight) * Walk / (Walk + double(Snapshot->MaxBeltCmPerSecond))) * LeastNoise };
	setHeuristicScale(dtReal(HeuristicSafety * Cheapest));
}

FSharedConstNavQueryFilter FCrowdAgentCostFilter::Make(const ANavigationData& NavData, TSharedRef<const FCrowdZoneCostSnapshot> Snapshot, TSharedPtr<const FCrowdDensityField> Density,
	const FCrowdRoutePreference& Preference, const FCrowdRouteChoiceTuning& Tuning, TConstArrayView<int32> OwnZones) {
	const FSharedConstNavQueryFilter Default{ NavData.GetDefaultQueryFilter() };
	if (!Default.IsValid() || !Cast<ARecastNavMesh>(&NavData)) return Default;
	const FRecastQueryFilter* RecastDefault{ static_cast<const FRecastQueryFilter*>(Default->GetImplementation()) };
	if (!RecastDefault) return Default;
	FSharedNavQueryFilter Filter{ Default->GetCopy() };
	const FCrowdAgentCostFilter Costs(*RecastDefault, Snapshot, Density, Preference, Tuning, OwnZones);
	Filter->SetFilterImplementation(&Costs);
	return Filter;
}

int32 FCrowdAgentCostFilter::ZoneOf(dtPolyRef Ref, const dtMeshTile* Tile, const dtPoly* Poly) const {
	if (!Tile || !Poly || Poly->vertCount == 0 || Snapshot->Zones.IsEmpty() || !Snapshot->Polygons.IsValid()) return INDEX_NONE;
	const FCrowdPolygonZones& Known{ *Snapshot->Polygons };
	const auto IndexOf = [this](int32 ZoneId) { return ZoneId == INDEX_NONE ? INDEX_NONE : Snapshot->IndexOfZone.FindRef(ZoneId, INDEX_NONE); };
	{
		FScopeLock Lock(&Known.Lock);
		if (const int32* Found{ Known.ZoneIdOf.Find(Ref) }) return IndexOf(*Found);
	}
	// The polygon's centre, in Unreal space (as FCrowdZoneQueryFilter finds it)
	dtReal Sum[3]{};
	for (int32 i{}; i < Poly->vertCount; ++i) {
		dtReal Vertex[3];
		Tile->verts[Poly->verts[i]].toWorld(Tile->header->bmin, Vertex);
		for (int32 Axis{}; Axis < 3; ++Axis) Sum[Axis] += Vertex[Axis];
	}
	const FVector Centre{ Recast2UnrealPoint(FVector(Sum[0], Sum[1], Sum[2]) / double(Poly->vertCount)) };
	int32 FoundId{ INDEX_NONE };
	for (const FCrowdZoneCost& Zone : Snapshot->Zones) {
		if (Zone.Bounds.IsInsideOrOn(Centre) && CrowdLaneRouting::IsInZone(Zone.CentreLine, Zone.Width, Centre, Snapshot->FloorTolerance)) {
			FoundId = Zone.ZoneId;
			break;
		}
	}
	FScopeLock Lock(&Known.Lock);
	Known.ZoneIdOf.Add(Ref, FoundId);
	return IndexOf(FoundId);
}

dtReal FCrowdAgentCostFilter::getVirtualCost(const dtReal* pa, const dtReal* pb, const dtPolyRef PrevRef, const dtMeshTile* PrevTile, const dtPoly* PrevPoly,
	const dtPolyRef CurRef, const dtMeshTile* CurTile, const dtPoly* CurPoly, const dtPolyRef NextRef, const dtMeshTile* NextTile, const dtPoly* NextPoly) const {
	const dtReal Length{ dtVdist(pa, pb) };
	// What the navmesh charges for a centimetre of this area: an area that costs more or less is kept (not the fixed cost of
	// entering one, which isn't per centimetre)
	const double AreaFactor{ double(getAreaCost(CurPoly->getArea())) };
	const double Walk{ FMath::Max(double(Preference.WalkSpeedCmPerSecond), 1.) };

	CrowdRouteChoice::FStep Step;
	Step.LengthCm = float(Length);
	// Recast's up is its second axis
	Step.ClimbCm = float(pb[1] - pa[1]);

	const int32 Zone{ ZoneOf(CurRef, CurTile, CurPoly) };
	if (Zone == INDEX_NONE) {
		// Open floor: how crowded it is where the step is (its middle)
		if (Density.IsValid()) {
			Step.DensityPerM2 = Density->DensityAt(Recast2UnrealPoint(FVector((pa[0] + pb[0]) * 0.5, (pa[1] + pb[1]) * 0.5, (pa[2] + pb[2]) * 0.5)));
		}
		return dtReal(double(CrowdRouteChoice::StepCost(Step, true, Preference, Tuning).Total) * Walk * AreaFactor);
	}

	const FCrowdZoneCost& Cost{ Snapshot->Zones[Zone] };
	const FZoneJudgement& Judgement{ Judged[Zone] };
	const int32 Way{ WayOf(Cost, Recast2UnrealPoint(FVector(pa[0], pa[1], pa[2])), Recast2UnrealPoint(FVector(pb[0], pb[1], pb[2]))) };
	Step.BeltCmPerSecond = Cost.Ways[Way].BeltCmPerSecond;
	Step.WalkLoadPerLane = Judgement.WalkLoad[Way];
	Step.StandLoadPerLane = Judgement.StandLoad[Way];
	Step.LaneStretchCm = Cost.LengthCm;
	double Total{ double(CrowdRouteChoice::StepCost(Step, Judgement.bWalks[Way], Preference, Tuning).Total) * Walk * AreaFactor * Judgement.Noise };
	// Getting in: where a queue forms, once, not for every polygon of the zone. Not for a path that starts in the zone (no polygon
	// before: it is in already)
	if (PrevPoly && ZoneOf(PrevRef, PrevTile, PrevPoly) != Zone) Total += Judgement.EntryCm[Way];
	return dtReal(Total);
}
