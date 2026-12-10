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
struct FCrowdRoutePreference;
struct FCrowdRouteExplanation;
enum class ECrowdPathFailure : uint8;
namespace CrowdLift { struct FLeg; }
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
	// false: the plain navmesh path, no lanes or claims (a short walk that never goes along a zone: up a queue).
	// RoutePreference (smart pathing): how the agent weighs the cost of a path: its path search then finds the one that costs it
	// least (UCrowdZoneSubsystem::MakeAgentQueryFilter), not always the shortest. Null: the shortest
	static bool RequestPath(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, const FVector& End,
		float AgentRadius, float AgentHeight, float DesiredSpeed,
		FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath, FMassMoveTargetFragment& MoveTarget,
		const FCrowdLanePreference& LanePreference, FMassEntityHandle Entity, bool bThroughZones = true,
		const FCrowdRoutePreference* RoutePreference = nullptr, CrowdLift::FLeg* OutLiftLeg = nullptr, bool bKeepOutOfZones = false,
		ECrowdPathFailure* OutFailure = nullptr);
	// bKeepOutOfZones (with bThroughZones off): the path goes round every lane-only zone (UCrowdZoneSubsystem::KeepOutOfZones) or there is no path: for a walk
	// that takes no lanes to somewhere that isn't along a zone (stopping to stand, Dwell), so it can't cross a gantry or an escalator without a lane
	// OutLiftLeg: set if its path goes by a lift (Crowd Lanes → Lift: routes use lifts): the route is then to the lobby, and this says which lift,
	// the stops and where it comes out. Nothing takes it up yet (the walk task will). A path over a lift's link is no route when lifts aren't used;
	// a path over any other link is left as it was
	// OutFailure: why there is no path when it returns false (diagnostics: UCrowdAgentDiagnostics)

	// What a path from Start to each of Ends costs the agent (its search's cost, in cm of walking at its pace, as its weights see it:
	// smart pathing's filter, made once for all of them), without planning a route: no corridor, no lane claims, nothing changed.
	// Negative for an end it can't get to (no path, or only a partial one). For weighing destinations against each other
	// (CrowdDestinationChoice)
	static void EstimatePathCosts(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, TConstArrayView<FVector> Ends,
		float AgentRadius, float AgentHeight, FMassEntityHandle Entity, const FCrowdRoutePreference& RoutePreference, TArray<double>& OutCosts);

	// A route check that changes nothing (the layout agent's explain_route and validate_layout): the path an agent weighing costs by
	// Preference would find from Start to End (its own cost search, RequestPath's first step), the zones it runs along and the lift it
	// rides, or why there is none, and then whether one would be found without its blocked kinds of zone, or ignoring every zone's rules.
	// No lanes are planned and nothing is claimed, queued at or waited for, so what lanes, queues and alternating zones do at the moment
	// isn't in it. Game thread
	static void ExplainPath(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, const FVector& End, float AgentRadius, float AgentHeight,
		const FCrowdRoutePreference& Preference, FCrowdRouteExplanation& Out);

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
