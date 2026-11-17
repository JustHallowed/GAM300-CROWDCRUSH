// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassCommonTypes.h" 
#include "MassEntityQuery.h"
#include "Engine/World.h"                    
#include "NavigationSystem.h"                
#include "NavigationData.h"                  
#include "NavCorridor.h"                     
#include "MassNavigationFragments.h"         
#include "MassNavMeshNavigationFragments.h"
#include "MassExecutionContext.h"
#include "CrowdLaneRouting.h"
#include "Mass/EntityHandle.h"
#include "BaseControllerProcessor.generated.h"

class ANavigationData;
class UNavigationSystemV1;
struct FMassMoveTargetFragment;
struct FMassNavMeshCachedPathFragment;
struct FMassNavMeshShortPathFragment;

/**
 * 
 */
UCLASS(Abstract)
class CROWDSIM_API UBaseControllerProcessor : public UMassProcessor
{
	GENERATED_BODY()
public:
	UBaseControllerProcessor();
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>&) override;

	// LanePreference: how the agent picks among corridor lanes going its way; Entity: the agent, whose lane claims its new
	// route replaces (hybrid navigation, UCrowdZoneSubsystem::BuildRoute; invalid: claims only end by time). bThroughZones
	// false: the plain navmesh path, no lanes or claims (a short walk that never goes along a zone: up a queue)
	static bool RequestPath(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, const FVector& End,
		float AgentRadius, float AgentHeight, float DesiredSpeed,
		FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath, FMassMoveTargetFragment& MoveTarget,
		const FCrowdLanePreference& LanePreference, FMassEntityHandle Entity, bool bThroughZones = true);

	static void ContinuePath(float AgentRadius, FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath);

	// Starts following CachedPath's corridor from its beginning (its first short path; the engine's path follower does the
	// rest), as the engine's NavMesh Path Follow does. EndReachedDistance: how near its end counts as there (cm)
	static void StartShortPath(FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath, float EndReachedDistance);

protected:
	virtual void RegisterStationaryAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {};
	virtual void UpdateAllAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {};
	virtual void DeregisterFinishedAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {};

	FMassEntityQuery entityQuery;
};
