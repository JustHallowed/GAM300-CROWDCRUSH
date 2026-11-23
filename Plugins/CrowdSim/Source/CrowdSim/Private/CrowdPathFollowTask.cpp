#include "CrowdPathFollowTask.h"
#include "BaseControllerProcessor.h"
#include "CrowdZoneSubsystem.h"
#include "MassCommonFragments.h"
#include "MassNavigationFragments.h"
#include "MassStateTreeDependency.h"
#include "NavCorridor.h"
#include "NavigationData.h"
#include "StateTreeExecutionContext.h"

void FCrowdPathFollowTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Super::GetDependencies(Builder);
	Builder.AddReadOnly<UCrowdZoneSubsystem>();
}

EStateTreeRunStatus FCrowdPathFollowTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const {
	// No target: the task that finds it (Wander's Find Random Reachable Target) found nothing, as when the agent stands where the navmesh
	// has no polygon. Fail as the engine's task does, without its error for what is the other task's failure
	if (!Context.GetInstanceData<FMassNavMeshPathFollowTaskInstanceData>(*this).TargetLocation.EndOfPathPosition.IsSet()) return EStateTreeRunStatus::Failed;
	// The engine's path, corridor and speed first. It keeps the last path when the one it found has a single point (already
	// there): only a path it just found is looked at, not the agent's last walk's
	FMassNavMeshCachedPathFragment& CachedPath{ Context.GetExternalData(CachedPathHandle) };
	const FNavPathSharedPtr Before{ CachedPath.NavPath };
	const EStateTreeRunStatus Status{ Super::EnterState(Context, Transition) };
	if (Status != EStateTreeRunStatus::Running || !CachedPath.NavPath || CachedPath.NavPath == Before) return Status;
	const UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(Context.GetWorld()) };
	const ANavigationData* NavData{ CachedPath.NavPath->GetNavigationDataUsed() };
	if (!Zones || Zones->GetNumZones() == 0 || !NavData) return Status;

	// Through a lane-only zone: round it instead (replacing the corridor the engine just built), or nowhere
	const FNavAgentProperties Properties(Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(AgentHeightHandle).Height);
	FSharedConstNavQueryFilter Filter;
	const FNavPathSharedPtr Kept{ Zones->KeepOutOfZones(*NavData, Properties, CachedPath.NavPath, Filter) };
	if (Kept == CachedPath.NavPath) return Status;
	FMassMoveTargetFragment& MoveTarget{ Context.GetExternalData(MoveTargetHandle) };
	const auto StandInstead = [&]() {
		MoveTarget.CreateNewAction(EMassMovementAction::Stand, *Context.GetWorld());
		return EStateTreeRunStatus::Succeeded;
	};
	if (!Kept) return StandInstead();

	// The way round, as the engine's task sets a path up, with the filter that found it (its speed stays)
	const FMassNavMeshPathFollowTaskInstanceData& InstanceData{ Context.GetInstanceData<FMassNavMeshPathFollowTaskInstanceData>(*this) };
	Kept->RemoveOverlappingPoints(FNavCorridor::OverlappingPointTolerance);
	CachedPath.NavPath = Kept;
	CachedPath.Corridor = MakeShared<FNavCorridor>();
	FNavCorridorParams CorridorParams;
	CorridorParams.SetFromWidth(InstanceData.CorridorWidth);
	CorridorParams.PathOffsetFromBoundaries = InstanceData.OffsetFromBoundaries;
	CachedPath.Corridor->BuildFromPath(*Kept, Filter, CorridorParams);
	if (InstanceData.OffsetCornersFromBoundaries > 0.f) CachedPath.Corridor->OffsetPathLocationsFromWalls(InstanceData.OffsetCornersFromBoundaries);
	if (!CachedPath.Corridor->IsValid()) return StandInstead();
	UBaseControllerProcessor::StartShortPath(CachedPath, Context.GetExternalData(ShortPathHandle), InstanceData.EndDistanceThreshold);
	MoveTarget.CreateNewAction(EMassMovementAction::Move, *Context.GetWorld());
	return EStateTreeRunStatus::Running;
}
