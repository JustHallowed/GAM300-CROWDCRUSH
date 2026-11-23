#include "CrowdZoneQueryFilter.h"
#include "CrowdLaneRouting.h"
#include "NavigationData.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastNavMesh.h"
#include "Detour/DetourNavMesh.h"

FCrowdZoneQueryFilter::FCrowdZoneQueryFilter(const FRecastQueryFilter& Default, TArray<FZone> InExcluded, TArray<NavNodeRef> InKept, double InFloorTolerance)
	: FRecastQueryFilter(Default), Excluded(MoveTemp(InExcluded)), Kept(MoveTemp(InKept)), FloorTolerance(InFloorTolerance) {
	// Detour only asks a virtual filter about each polygon
	SetIsVirtual(true);
}

bool FCrowdZoneQueryFilter::passVirtualFilter(const dtPolyRef Ref, const dtMeshTile* Tile, const dtPoly* Poly) const {
	if (!passInlineFilter(Ref, Tile, Poly)) return false;
	if (!Tile || !Poly || Poly->vertCount == 0 || Kept.Contains(NavNodeRef(Ref))) return true;
	// The polygon's centre, in Unreal space
	dtReal Sum[3]{};
	TArray<FVector, TInlineAllocator<8>> Corners;
	for (int32 i{}; i < Poly->vertCount; ++i) {
		dtReal Vertex[3];
		Tile->verts[Poly->verts[i]].toWorld(Tile->header->bmin, Vertex);
		for (int32 Axis{}; Axis < 3; ++Axis) Sum[Axis] += Vertex[Axis];
		Corners.Add(Recast2UnrealPoint(FVector(Vertex[0], Vertex[1], Vertex[2])));
	}
	const FVector Centre{ Recast2UnrealPoint(FVector(Sum[0], Sum[1], Sum[2]) / double(Poly->vertCount)) };
	FBox PolygonBox(ForceInit);
	for (const FVector& Corner : Corners) PolygonBox += Corner;
	// Its centre in a zone, or a zone's line through it (a large polygon of a passage has its centre outside)
	for (const FZone& Zone : Excluded) {
		if (Zone.Box.IsValid && !Zone.Box.Intersect(PolygonBox)) continue;
		if (CrowdLaneRouting::IsPolygonInZone(Corners, Centre, Zone.CentreLine, Zone.Width, FloorTolerance)) return false;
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
