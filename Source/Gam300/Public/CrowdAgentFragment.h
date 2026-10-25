#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"

#include "CrowdAgentFragment.generated.h"

USTRUCT()
struct GAM300_API FCrowdAgentFragment : public FMassFragment { 
	GENERATED_BODY()

	UPROPERTY()
	FVector SpawnOrigin = FVector::ZeroVector;

	UPROPERTY()
	int32 CrowdID{};

	UPROPERTY()
	float WanderRadius{};

	// Index into UCrowdAgentProcessor's waypoint list, INDEX_NONE before the first pick
	UPROPERTY()
	int32 CurrentWaypoint = INDEX_NONE;	// Can be deprecated

	// Seconds left to wait at the current waypoint before picking the next one
	UPROPERTY()
	float IdleTimeLeft{};

	UPROPERTY()
	bool bMovingToWaypoint = false;

	// UCrowdAgentProcessor's path version when the current path was found. A mismatch means the navmesh
	// has been rebuilt (a wall was placed or moved) or the waypoints changed since, so the path is re-planned.
	UPROPERTY()
	int32 PathVersion{};

	UPROPERTY()
	FVector Destination{};
};
