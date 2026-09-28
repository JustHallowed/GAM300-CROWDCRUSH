#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdAgentProcessor.generated.h"

class UNavigationSystemV1;
struct FMassMoveTargetFragment;
struct FMassNavMeshCachedPathFragment;
struct FMassNavMeshShortPathFragment;

/**
 * Same behaviour as ATestAIController, for Mass agents: walk a navmesh path to a random AWaypoint,
 * wait there for a few seconds, then pick a different waypoint.
 */
UCLASS()
class GAM300_API UCrowdAgentProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdAgentProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	UPROPERTY(EditDefaultsOnly, Category = "Crowd")
	float MinIdleTime = 2.f;

	UPROPERTY(EditDefaultsOnly, Category = "Crowd")
	float MaxIdleTime = 5.f;

	// Pathfinding is done on the game thread, so spread requests over frames when many agents start moving at once
	UPROPERTY(EditDefaultsOnly, Category = "Crowd")
	int32 MaxPathRequestsPerFrame = 50;

	// Distance from the waypoint at which an agent counts as arrived
	UPROPERTY(EditDefaultsOnly, Category = "Crowd")
	float ArrivalDistance = 50.f;

private:
	void RefreshWaypoints(UWorld& World, UNavigationSystemV1& NavSys);

	bool RequestPath(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, const FVector& End,
		float AgentRadius, float AgentHeight, float DesiredSpeed,
		FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath, FMassMoveTargetFragment& MoveTarget) const;

	void ContinuePath(FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath) const;

	FMassEntityQuery EntityQuery;

	// Waypoint locations projected onto the navmesh
	TArray<FVector> Waypoints;
	TWeakObjectPtr<UWorld> WaypointWorld;
	double LastWaypointRefreshTime = 0.0;
};
