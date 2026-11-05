#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

class ANavigationData;

// The 2D-nearest navmesh point within Extent of Point (ANavigationData::ProjectPoint). Taken as a callback by
// UCrowdGroundProcessor's decision (StepCrowdGround), so the tests can run it on a fake navmesh
using FCrowdProjectToNavmesh = TFunctionRef<bool(const FVector& Point, const FVector& Extent, FVector& OutOnNavmesh)>;

// FCrowdProjectToNavmesh on a navmesh (false without one). Asks NavData directly: the processors look it up once a frame,
// not once per query as UNavigationSystemV1::ProjectPointToNavigation does
CROWDSIM_API bool ProjectToCrowdNavmesh(const ANavigationData* NavData, const FVector& Point, const FVector& Extent, FVector& OutOnNavmesh);
