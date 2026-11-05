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
	};

	FCrowdZoneQueryFilter(const FRecastQueryFilter& Default, TArray<FZone> InExcluded);

	virtual bool passVirtualFilter(const dtPolyRef Ref, const dtMeshTile* Tile, const dtPoly* Poly) const override;
	virtual INavigationQueryFilterInterface* CreateCopy() const override { return new FCrowdZoneQueryFilter(*this); }

	// The navigation data's default filter without the Excluded zones (the default filter unchanged if it isn't a navmesh's)
	static FSharedConstNavQueryFilter Make(const ANavigationData& NavData, TArray<FZone> Excluded);

private:
	TArray<FZone> Excluded;
};
