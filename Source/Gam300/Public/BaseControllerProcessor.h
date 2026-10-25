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
class GAM300_API UBaseControllerProcessor : public UMassProcessor
{
	GENERATED_BODY()
public:
	UBaseControllerProcessor();
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>&) override;

	static bool RequestPath(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, const FVector& End,
		float AgentRadius, float AgentHeight, float DesiredSpeed,
		FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath, FMassMoveTargetFragment& MoveTarget);

	static void ContinuePath(float AgentRadius, float LaneOffset, FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath);

protected:
	virtual void RegisterStationaryAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {};
	virtual void UpdateAllAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {};
	virtual void DeregisterFinishedAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {};

	FMassEntityQuery entityQuery;
};
