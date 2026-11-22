// Fill out your copyright notice in the Description page of Project Settings.

#include "BaseControllerProcessor.h"

#include "ControllerStorageFragment.h"
#include "ControllerIndexFragment.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneSubsystem.h"
#include "WaypointHandlerSubsystem.h"
#include "MassCommonFragments.h"
#include "CrowdAgentFragment.h"


// Named, not anonymous: unity builds compile this file together with CrowdAgentProcessor.cpp, which has the same names
namespace ControllerPath {
	// Same values as the engine's FMassNavMeshPathFollowTask defaults
	constexpr static float CorridorWidth{ 600.f };
	constexpr static float OffsetFromBoundaries{ 10.f };

	// How far above/below a waypoint actor to look for navmesh
	const static FVector WaypointProjectExtent{ 100.f, 100.f, 300.f };

	// How far to look for walkable ground when an agent is off the navmesh, e.g. a wall was placed on top of it
	const static FVector AgentProjectExtent{ 300.f, 300.f, 150.f };
}


UBaseControllerProcessor::UBaseControllerProcessor() : entityQuery(*this) {
	// Pathfinding and reading waypoint actors both need the game thread
	bRequiresGameThreadExecution = true;

	// Behavior runs before Tasks, where UMassNavMeshPathFollowProcessor turns the short path into move targets
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Behavior;

	// Not run: ST_Crowd runs the steps (Floor's Execute is a stub, an End step is ST_Crowd's sequence finished → Despawn,
	// Loop and Queue do nothing). Registered, each would still be a game-thread processor in Mass's graph every frame, a
	// sync point that holds back the processors that could run in parallel. Set it true in a subclass's constructor to
	// bring that one back
	bAutoRegisterWithProcessingPhases = false;
}

void UBaseControllerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	entityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadWrite);
	entityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	entityQuery.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
	entityQuery.AddRequirement<FAgentHeightFragment>(EMassFragmentAccess::ReadOnly);
	entityQuery.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
	entityQuery.AddRequirement<FMassNavMeshCachedPathFragment>(EMassFragmentAccess::ReadWrite);
	entityQuery.AddRequirement<FMassNavMeshShortPathFragment>(EMassFragmentAccess::ReadWrite);
	entityQuery.AddRequirement<FControllerIndexFragment>(EMassFragmentAccess::ReadWrite);
	entityQuery.AddConstSharedRequirement<FControllerStorageFragment>(EMassFragmentPresence::All);
}

bool UBaseControllerProcessor::RequestPath(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, const FVector& End,
	float AgentRadius, float AgentHeight, float DesiredSpeed,
	FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath, FMassMoveTargetFragment& MoveTarget,
	const FCrowdLanePreference& LanePreference, FMassEntityHandle Entity, bool bThroughZones,
	const FCrowdRoutePreference* RoutePreference) {

	// Mirrors FMassNavMeshPathFollowTask::RequestPath, without needing a StateTree
	const FNavAgentProperties AgentProps(AgentRadius, AgentHeight);
	const ANavigationData* NavData{ NavSys.GetNavDataForProps(AgentProps, Start) };
	if (!NavData) return false;

	// An agent can be off the navmesh, e.g. inside a wall placed on top of it: start from the nearest walkable point
	FNavLocation StartOnNav;
	const FVector PathStart{ NavSys.ProjectPointToNavigation(Start, StartOnNav, ControllerPath::AgentProjectExtent, NavData) ? StartOnNav.Location : Start };

	// Smart pathing: the path that costs this agent least (its time, effort, queues and crowds, by its personality) rather than
	// the shortest, if it has a preference. Not one queuing at or let into a gate: it stays in its queue, which planning again
	// mustn't send to another gantry every time the costs shift (ChooseOtherGate moves it when that's worth it to it)
	UCrowdZoneSubsystem* Zones{ World.GetSubsystem<UCrowdZoneSubsystem>() };
	FSharedConstNavQueryFilter AgentFilter;
	if (RoutePreference && bThroughZones && Zones && !Zones->IsAtGate(Entity)) AgentFilter = Zones->MakeAgentQueryFilter(*NavData, *RoutePreference, Entity, PathStart);
	const FPathFindingQuery Query(&NavSys, *NavData, PathStart, End, AgentFilter);
	const FPathFindingResult Result{ NavData->FindPath(AgentProps, Query) };
	if (!Result.IsSuccessful()) return false;

	Result.Path->RemoveOverlappingPoints(FNavCorridor::OverlappingPointTolerance);
	if (Result.Path->GetPathPoints().Num() < 2) return false;

	CachedPath.NavPath = Result.Path;
	CachedPath.PathSource = EMassNavigationPathSource::NavMesh;
	CachedPath.Corridor = MakeShared<FNavCorridor>();

	FNavCorridorParams CorridorParams;
	CorridorParams.SetFromWidth(ControllerPath::CorridorWidth);
	CorridorParams.PathOffsetFromBoundaries = ControllerPath::OffsetFromBoundaries;
	// Through corridor zones along their lanes (hybrid navigation); without zones, the navmesh path as it is
	const FCrowdRouteAgent RouteAgent{ AgentProps, DesiredSpeed, LanePreference, Entity };
	FNavPathSharedPtr RoundPath;
	const ECrowdRouteResult Route{ bThroughZones && Zones && Zones->GetNumZones() > 0
		? Zones->BuildRoute(*NavData, RouteAgent, *CachedPath.NavPath, End, CorridorParams, *CachedPath.Corridor, RoundPath)
		: ECrowdRouteResult::NoRoute };
	// Its way is through a zone closed to it with no way round: no path for now (Walk To Destination fails, Retry waits)
	if (Route == ECrowdRouteResult::Blocked) return false;
	if (Route == ECrowdRouteResult::NoRoute) {
		CachedPath.Corridor->BuildFromPath(*CachedPath.NavPath, NavData->GetDefaultQueryFilter(), CorridorParams);
	} else if (RoundPath) {
		// It goes round a closed zone (or to a spot beside it to wait): that's its navmesh path now
		CachedPath.NavPath = RoundPath;
	}
	// The short path needs at least two portals
	if (!CachedPath.Corridor->IsValid()) return false;

	StartShortPath(CachedPath, ShortPath, 10.f);

	MoveTarget.DesiredSpeed.Set(DesiredSpeed);
	MoveTarget.CreateNewAction(EMassMovementAction::Move, World);
	return true;
}

void UBaseControllerProcessor::StartShortPath(FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath,
	float EndReachedDistance) {
	ShortPath.RequestShortPath(CachedPath.Corridor, /*NavCorridorStartIndex*/0, /*NumLeadingPoints*/0, EndReachedDistance);
	CachedPath.NavPathNextStartIndex = (uint16)FMath::Max(
		ShortPath.NumPoints - FMassNavMeshShortPathFragment::NumPointsBeyondUpdate - FMassNavMeshCachedPathFragment::NumLeadingPoints, 0);
}

void UBaseControllerProcessor::ContinuePath(float AgentRadius, FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath) {
	ShortPath.RequestShortPath(CachedPath.Corridor, CachedPath.NavPathNextStartIndex, FMassNavMeshCachedPathFragment::NumLeadingPoints, 10.f);
	CachedPath.NavPathNextStartIndex += (uint16)FMath::Max(ShortPath.NumPoints - FMassNavMeshShortPathFragment::NumPointsBeyondUpdate - FMassNavMeshCachedPathFragment::NumLeadingPoints, 0);
}

