#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdAgentProcessor.generated.h"

class ANavigationData;
class UNavigationSystemV1;
struct FMassMoveTargetFragment;
struct FMassNavMeshCachedPathFragment;
struct FMassNavMeshShortPathFragment;

/**
 * Same behaviour as ATestAIController, for Mass agents: walk a navmesh path to a random AWaypoint,
 * wait there for a few seconds, then pick a different waypoint.
 * Walking speed, waiting time, arrival spread and lanes come live from UCrowdSettingsSubsystem.
 */
UCLASS()
class GAM300_API UCrowdAgentProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdAgentProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	// Pathfinding is done on the game thread, so spread requests over frames when many agents start moving at once
	UPROPERTY(EditDefaultsOnly, Category = "Crowd")
	int32 MaxPathRequestsPerFrame = 50;

	// Distance from the waypoint at which an agent counts as arrived
	UPROPERTY(EditDefaultsOnly, Category = "Crowd")
	float ArrivalDistance = 50.f;

private:
	void RefreshWaypoints(UWorld& World, UNavigationSystemV1& NavSys);

	// Bumps PathVersion so walking agents re-plan around walls placed or moved at runtime (needs a Dynamic navmesh)
	UFUNCTION()
	void HandleNavigationGenerationFinished(ANavigationData* NavData);

	bool RequestPath(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, const FVector& End,
		float AgentRadius, float AgentHeight, float DesiredSpeed, float LaneOffset,
		FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath, FMassMoveTargetFragment& MoveTarget) const;

	void ContinuePath(float AgentRadius, float LaneOffset, FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath) const;

	/** Moves the short path's points sideways within the corridor by LaneOffset (cm, signed). The final goal is kept. */
	void ApplyLane(float AgentRadius, float LaneOffset, FMassNavMeshShortPathFragment& ShortPath) const;

	FMassEntityQuery EntityQuery;

	// Waypoint locations projected onto the navmesh
	TArray<FVector> Waypoints;
	TWeakObjectPtr<UWorld> WaypointWorld;
	double LastWaypointRefreshTime = 0.0;

	// Incremented every time the navmesh finishes rebuilding or the waypoints are added, moved or removed.
	// Walking agents whose path is older re-plan it.
	int32 PathVersion = 0;
	TWeakObjectPtr<UNavigationSystemV1> BoundNavSys;
};
