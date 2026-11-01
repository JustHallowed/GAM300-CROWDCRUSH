#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "CrowdPersonality.h"
#include "CrowdAgentFragment.generated.h"

class ACrowdSpawner;

USTRUCT()
struct CROWDSIM_API FCrowdAgentFragment : public FMassFragment { 
	GENERATED_BODY()

	UPROPERTY()
	TWeakObjectPtr<ACrowdSpawner> Spawner;

	UPROPERTY()
	FCrowdPersonality Personality;

	UPROPERTY()
	int32 CrowdID{};

	// Index into UCrowdAgentProcessor's waypoint list, INDEX_NONE before the first pick
	UPROPERTY()
	int32 CurrentWaypoint = INDEX_NONE;	// Can be deprecated

	// Seconds left to wait at the current waypoint before picking the next one
	UPROPERTY()
	float IdleTimeLeft{};

	UPROPERTY()
	bool bMovingToWaypoint = false;

	UPROPERTY()
	bool bWander = false;

	// UCrowdAgentProcessor's path version when the current path was found. A mismatch means the navmesh
	// has been rebuilt (a wall was placed or moved) or the waypoints changed since, so the path is re-planned.
	UPROPERTY()
	int32 PathVersion{};

	UPROPERTY()
	FVector Destination{};

	// Waypoint the current Floor step walks to (UControllerFloorProcessor), null while it has none: not picked yet,
	// or the step's target doesn't exist, in which case the agent waits
	UPROPERTY()
	TWeakObjectPtr<AActor> TargetWaypoint;

	// Seconds until a path to TargetWaypoint is asked for again after none was found (target unreachable)
	UPROPERTY()
	float PathRetryTimeLeft{};
};
