#include "CrowdZoneQueryFilter.h"
#include "CrowdNavPolygon.h"
#include "NavigationData.h"
#include "NavMesh/RecastNavMesh.h"

FCrowdZoneQueryFilter::FCrowdZoneQueryFilter(const FRecastQueryFilter& Default, TArray<FZone> InExcluded, TArray<NavNodeRef> InKept, double InFloorTolerance)
	: FRecastQueryFilter(Default), Excluded(MoveTemp(InExcluded)), Kept(MoveTemp(InKept)), FloorTolerance(InFloorTolerance) {
	// Detour only asks a virtual filter about each polygon
	SetIsVirtual(true);
}

bool FCrowdZoneQueryFilter::passVirtualFilter(const dtPolyRef Ref, const dtMeshTile* Tile, const dtPoly* Poly) const {
	if (!passInlineFilter(Ref, Tile, Poly)) return false;
	if (!Tile || !Poly || Poly->vertCount == 0 || Kept.Contains(NavNodeRef(Ref))) return true;
	const FCrowdNavPolygon Polygon(*Tile, *Poly);
	// Not a polygon that goes through a zone left out (in it, or reaching into it past its mouth)
	for (const FZone& Zone : Excluded) {
		if (Zone.Box.IsValid && !Zone.Box.Intersect(Polygon.Box)) continue;
		if (Polygon.GoesThrough(Zone.CentreLine, Zone.Width, FloorTolerance)) return false;
	}
	return true;
}

FSharedConstNavQueryFilter FCrowdZoneQueryFilter::Make(const ANavigationData& NavData, TArray<FZone> Excluded, TConstArrayView<FVector> KeepPoints,
	double FloorTolerance) {
	const FSharedConstNavQueryFilter Default{ NavData.GetDefaultQueryFilter() };
	const ARecastNavMesh* NavMesh{ Cast<ARecastNavMesh>(&NavData) };
	if (!Default.IsValid() || Excluded.IsEmpty() || !NavMesh) return Default;
	const FRecastQueryFilter* RecastDefault{ static_cast<const FRecastQueryFilter*>(Default->GetImplementation()) };
	if (!RecastDefault) return Default;
	TArray<NavNodeRef> Kept;
	for (const FVector& Point : KeepPoints) {
		const NavNodeRef Poly{ NavMesh->FindNearestPoly(Point, NavMesh->GetDefaultQueryExtent(), Default) };
		if (Poly != INVALID_NAVNODEREF) Kept.AddUnique(Poly);
	}
	FSharedNavQueryFilter Filter{ Default->GetCopy() };
	const FCrowdZoneQueryFilter Zones(*RecastDefault, MoveTemp(Excluded), MoveTemp(Kept), FloorTolerance);
	Filter->SetFilterImplementation(&Zones);
	return Filter;
}
