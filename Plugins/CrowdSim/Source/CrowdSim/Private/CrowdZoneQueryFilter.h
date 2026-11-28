#pragma once

#include "CoreMinimal.h"
#include "NavMesh/RecastQueryFilter.h"

class ANavigationData;

/**
 * A navmesh query filter that keeps paths out of some corridor zones: an agent going the wrong way through a one-way zone
 * (or one closed to its way for now) looks for a route round it. Navmesh areas are the same for every agent, so the zones
 * are left out per query instead: the default filter, plus no polygon whose centre is in one of them (the polygons along a
 * walled corridor lie inside its zone)
 */
class FCrowdZoneQueryFilter : public FRecastQueryFilter {
public:
	// A zone's line and width, as UCrowdZoneSubsystem built its lanes from
	struct FZone {
		TArray<FVector> CentreLine;
		float Width{};
		// Where the zone is, with room to spare: a polygon that doesn't reach it isn't looked at (not set: every polygon is)
		FBox Box{ ForceInit };
	};

	// The default filter's areas and costs, leaving out InExcluded except the polygons InKept (Make finds those). A polygon
	// is in a zone if it's on its floor: within InFloorTolerance (cm) of its line (FCrowdLaneLayoutTuning::FloorTolerance)
	FCrowdZoneQueryFilter(const FRecastQueryFilter& Default, TArray<FZone> InExcluded, TArray<NavNodeRef> InKept, double InFloorTolerance);

	// Detour asks this about each polygon a query reaches: the default filter's answer, and no polygon whose centre is in an
	// excluded zone (unless it's kept)
	virtual bool passVirtualFilter(const dtPolyRef Ref, const dtMeshTile* Tile, const dtPoly* Poly) const override;
	// Queries take copies of their filter
	virtual INavigationQueryFilterInterface* CreateCopy() const override { return new FCrowdZoneQueryFilter(*this); }

	/**
	 * The navigation data's default filter without the Excluded zones (the default filter unchanged if it isn't a navmesh's),
	 * except the polygons under KeepPoints: a path's start and end. An agent waiting at a closed zone's mouth stands on a
	 * polygon whose centre can be in the zone; left out, no path could start from it, even one away from the zone
	 */
	static FSharedConstNavQueryFilter Make(const ANavigationData& NavData, TArray<FZone> Excluded, TConstArrayView<FVector> KeepPoints,
		double FloorTolerance);

private:
	TArray<FZone> Excluded;
	TArray<NavNodeRef> Kept;
	double FloorTolerance{};
};
