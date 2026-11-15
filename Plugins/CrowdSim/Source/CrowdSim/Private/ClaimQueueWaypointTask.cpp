#include "ClaimQueueWaypointTask.h"
#include "BaseWaypoint.h"
#include "QueueWaypoint.h"
#include "ControllerIndexFragment.h"
#include "ControllerStorageFragment.h"
#include "CrowdAgentFragment.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeExecutionContext.h"
#include "StateTreeLinker.h"
#include "WaypointHandlerSubsystem.h"

bool FClaimQueueWaypointTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(StorageHandle);
	Linker.LinkExternalData(IndexHandle);
	Linker.LinkExternalData(WaypointsHandle);
	return true;
}

EStateTreeRunStatus FClaimQueueWaypointTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	// Running, not Succeeded, while the agent has a waypoint: this task sits on the Step state, and finishing it would
	// complete Step (and its child states) before the agent has walked anywhere
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	if (Crowd.TargetWaypoint.IsValid()) return EStateTreeRunStatus::Running;

	const FControllerStorageFragment* Storage{ Context.GetExternalDataPtr(StorageHandle) };
	const FControllerIndexFragment* Index{ Context.GetExternalDataPtr(IndexHandle) };
	if (!Storage || !Index || !Storage->ControllerList.IsValidIndex(Index->Index)) return EStateTreeRunStatus::Failed;

	// The step's target doesn't exist (deleted, or not placed yet): fail, the state tree waits and looks again.
	UWaypointHandlerSubsystem& Waypoints{ Context.GetExternalData(WaypointsHandle) };
	ABaseWaypoint* Waypoint{ Cast<ABaseWaypoint>(Waypoints.ChooseRandomWaypoint(Storage->ControllerList[Index->Index])) };
	if (!Waypoint) return EStateTreeRunStatus::Failed;

	// This task is only for queue waypoints: anything else would never queue the agent
	if (!Cast<AQueueWaypoint>(Waypoint)) return EStateTreeRunStatus::Failed;

	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	const FMassEntityHandle Agent{ MassContext.GetEntity() };

	Crowd.TargetWaypoint = Waypoint;
	Crowd.bArrivedInCrowd = false;
	Crowd.FinishedQueue = false;
	// Passing the agent makes GetWalkDestination add it to the queue (AQueueWaypoint::RegisterAgent), once per claim
	Crowd.Destination = Waypoints.GetQueueDestination(*Cast<AQueueWaypoint>(Waypoint), Agent);
	Waypoints.AddAgentToWaypoint(Waypoint, Agent);

	return EStateTreeRunStatus::Running;
}

void FClaimQueueWaypointTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadWrite<FCrowdAgentFragment>();
	Builder.AddReadOnly<FControllerIndexFragment>();
	Builder.AddReadOnly<FControllerStorageFragment>();
}
