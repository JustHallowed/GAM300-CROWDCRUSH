#pragma once

#include "CoreMinimal.h"
#include "CrowdLaneRouting.h"
#include "NavMesh/RecastHelpers.h"
#include "Detour/DetourNavMesh.h"

/**
 * A navmesh polygon as the zone filters see it (FCrowdZoneQueryFilter, FCrowdAgentCostFilter): its corners and centre in Unreal space, and
 * which zones it is in or goes through. One place, so both filters judge a polygon and a zone the same way.
 */
struct FCrowdNavPolygon {
	TArray<FVector, TInlineAllocator<8>> Corners;
	FVector Centre{ FVector::ZeroVector };
	FBox Box{ ForceInit };

	FCrowdNavPolygon(const dtMeshTile& Tile, const dtPoly& Poly) {
		dtReal Sum[3]{};
		for (int32 i{}; i < Poly.vertCount; ++i) {
			dtReal Vertex[3];
			Tile.verts[Poly.verts[i]].toWorld(Tile.header->bmin, Vertex);
			for (int32 Axis{}; Axis < 3; ++Axis) Sum[Axis] += Vertex[Axis];
			Corners.Add(Recast2UnrealPoint(FVector(Vertex[0], Vertex[1], Vertex[2])));
			Box += Corners.Last();
		}
		if (Poly.vertCount > 0) Centre = Recast2UnrealPoint(FVector(Sum[0], Sum[1], Sum[2]) / double(Poly.vertCount));
	}

	// In the zone: its centre is, or the zone's line runs through it (CrowdLaneRouting::IsPolygonInZone)
	bool IsIn(TConstArrayView<FVector> CentreLine, float Width, double FloorTolerance) const {
		return CrowdLaneRouting::IsPolygonInZone(Corners, Centre, CentreLine, Width, FloorTolerance);
	}

	// Its part inside the zone (CrowdLaneRouting::MeasurePolygonInZone)
	CrowdLaneRouting::FPolygonInZone MeasureInZone(TConstArrayView<FVector> CentreLine, float Width, double FloorTolerance) const {
		return CrowdLaneRouting::MeasurePolygonInZone(Corners, CentreLine, Width, FloorTolerance);
	}

	// A way through the zone: in it, or no wider than it and reaching into it past its mouth (ThroughDepthCm). A navmesh tile's edge through a
	// gantry's passage leaves a thin polygon that starts inside the passage and reaches far out of it: neither its centre nor the line is in it,
	// but it goes through. The open floor a lane zone is painted on (it doesn't cut the navmesh) is far wider than the zone: it isn't the zone's
	bool GoesThrough(TConstArrayView<FVector> CentreLine, float Width, double FloorTolerance) const {
		if (IsIn(CentreLine, Width, FloorTolerance)) return true;
		const CrowdLaneRouting::FPolygonInZone Inside{ MeasureInZone(CentreLine, Width, FloorTolerance) };
		return Inside.AcrossCm <= Width && Inside.DepthCm >= CrowdLaneRouting::ThroughDepthCm(CentreLine);
	}
};
