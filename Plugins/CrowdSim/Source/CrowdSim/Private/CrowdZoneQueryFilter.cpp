#include "CrowdZoneQueryFilter.h"
#include "CrowdLaneRouting.h"
#include "NavigationData.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastNavMesh.h"
#include "Detour/DetourNavMesh.h"

FCrowdZoneQueryFilter::FCrowdZoneQueryFilter(const FRecastQueryFilter& Default, TArray<FZone> InExcluded)
	: FRecastQueryFilter(Default), Excluded(MoveTemp(InExcluded)) {
	// Detour only asks a virtual filter about each polygon
	SetIsVirtual(true);
}

bool FCrowdZoneQueryFilter::passVirtualFilter(const dtPolyRef Ref, const dtMeshTile* Tile, const dtPoly* Poly) const {
	if (!passInlineFilter(Ref, Tile, Poly)) return false;
	if (!Tile || !Poly || Poly->vertCount == 0) return true;
	// The polygon's centre, in Unreal space
	dtReal Sum[3]{};
	for (int32 i{}; i < Poly->vertCount; ++i) {
		dtReal Vertex[3];
		Tile->verts[Poly->verts[i]].toWorld(Tile->header->bmin, Vertex);
		for (int32 Axis{}; Axis < 3; ++Axis) Sum[Axis] += Vertex[Axis];
	}
	const FVector Centre{ Recast2UnrealPoint(FVector(Sum[0], Sum[1], Sum[2]) / double(Poly->vertCount)) };
	for (const FZone& Zone : Excluded) {
		if (CrowdLaneRouting::IsInZone(Zone.CentreLine, Zone.Width, Centre)) return false;
	}
	return true;
}

FSharedConstNavQueryFilter FCrowdZoneQueryFilter::Make(const ANavigationData& NavData, TArray<FZone> Excluded) {
	const FSharedConstNavQueryFilter Default{ NavData.GetDefaultQueryFilter() };
	if (!Default.IsValid() || Excluded.IsEmpty() || !NavData.IsA<ARecastNavMesh>()) return Default;
	const FRecastQueryFilter* RecastDefault{ static_cast<const FRecastQueryFilter*>(Default->GetImplementation()) };
	if (!RecastDefault) return Default;
	FSharedNavQueryFilter Filter{ Default->GetCopy() };
	const FCrowdZoneQueryFilter Zones(*RecastDefault, MoveTemp(Excluded));
	Filter->SetFilterImplementation(&Zones);
	return Filter;
}
