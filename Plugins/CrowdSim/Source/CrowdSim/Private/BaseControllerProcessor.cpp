// Fill out your copyright notice in the Description page of Project Settings.

#include "BaseControllerProcessor.h"

#include "ControllerStorageFragment.h"
#include "ControllerIndexFragment.h"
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
	FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath, FMassMoveTargetFragment& MoveTarget) {

	// Mirrors FMassNavMeshPathFollowTask::RequestPath, without needing a StateTree
	const FNavAgentProperties AgentProps(AgentRadius, AgentHeight);
	const ANavigationData* NavData{ NavSys.GetNavDataForProps(AgentProps, Start) };
	if (!NavData) return false;

	// An agent can be off the navmesh, e.g. inside a wall placed on top of it: start from the nearest walkable point
	FNavLocation StartOnNav;
	const FVector PathStart{ NavSys.ProjectPointToNavigation(Start, StartOnNav, ControllerPath::AgentProjectExtent, NavData) ? StartOnNav.Location : Start };

	const FPathFindingQuery Query(&NavSys, *NavData, PathStart, End);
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
	CachedPath.Corridor->BuildFromPath(*CachedPath.NavPath, NavData->GetDefaultQueryFilter(), CorridorParams);

	ShortPath.RequestShortPath(CachedPath.Corridor, /*NavCorridorStartIndex*/0, /*NumLeadingPoints*/0, 10.f);
	CachedPath.NavPathNextStartIndex = (uint16)FMath::Max(
		ShortPath.NumPoints - FMassNavMeshShortPathFragment::NumPointsBeyondUpdate - FMassNavMeshCachedPathFragment::NumLeadingPoints, 0);

	MoveTarget.DesiredSpeed.Set(DesiredSpeed);
	MoveTarget.CreateNewAction(EMassMovementAction::Move, World);
	return true;
}

void UBaseControllerProcessor::ContinuePath(float AgentRadius, FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath) {
	ShortPath.RequestShortPath(CachedPath.Corridor, CachedPath.NavPathNextStartIndex, FMassNavMeshCachedPathFragment::NumLeadingPoints, 10.f);
	CachedPath.NavPathNextStartIndex += (uint16)FMath::Max(ShortPath.NumPoints - FMassNavMeshShortPathFragment::NumPointsBeyondUpdate - FMassNavMeshCachedPathFragment::NumLeadingPoints, 0);
}

