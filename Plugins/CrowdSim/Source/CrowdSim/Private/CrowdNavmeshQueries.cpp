#include "CrowdNavmeshQueries.h"
#include "AI/Navigation/NavigationTypes.h"
#include "NavigationData.h"

bool ProjectToCrowdNavmesh(const ANavigationData* NavData, const FVector& Point, const FVector& Extent, FVector& OutOnNavmesh) {
	FNavLocation Found;
	if (!NavData || !NavData->ProjectPoint(Point, Found, Extent)) return false;
	OutOnNavmesh = Found.Location;
	return true;
}
