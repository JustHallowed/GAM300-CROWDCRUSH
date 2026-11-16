#include "ClaimWaypointTask.h"
#include "BaseWaypoint.h"
#include "ControllerIndexFragment.h"
#include "ControllerStorageFragment.h"
#include "CrowdAgentFragment.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeExecutionContext.h"
#include "StateTreeLinker.h"
#include "WaypointHandlerSubsystem.h"

bool FClaimWaypointTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(StorageHandle);
	Linker.LinkExternalData(IndexHandle);
	Linker.LinkExternalData(WaypointsHandle);
	return true;
}

EStateTreeRunStatus FClaimWaypointTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	// Running, not Succeeded, while the agent has a waypoint: this task sits on the Step state, and finishing it would
	// complete Step (and its child states) before the agent has walked anywhere
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	if (Crowd.TargetWaypoint.IsValid()) return EStateTreeRunStatus::Running;

	const FControllerStorageFragment* Storage{ Context.GetExternalDataPtr(StorageHandle) };
	const FControllerIndexFragment* Index{ Context.GetExternalDataPtr(IndexHandle) };
	if (!Storage || !Index || !Storage->ControllerList.IsValidIndex(Index->Index)) return EStateTreeRunStatus::Failed;

	// The step's target doesn't exist (deleted, or not placed yet): fail, the state tree waits and looks again.
	// Only ABaseWaypoints register, so every target is one
	UWaypointHandlerSubsystem& Waypoints{ Context.GetExternalData(WaypointsHandle) };
	// Drawn from the agent's own stream, so a replay's Run from Here picks the same again (FCrowdAgentFragment::Random)
	ABaseWaypoint* Waypoint{ Cast<ABaseWaypoint>(Waypoints.ChooseRandomWaypoint(Storage->ControllerList[Index->Index], Crowd.Random)) };
	if (!Waypoint) return EStateTreeRunStatus::Failed;

	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	Crowd.TargetWaypoint = Waypoint;
	Crowd.bArrivedInCrowd = false;
	// Where it settled, not where it is mid-drag (UWaypointHandlerSubsystem updates the agents once it's let go), on the navmesh
	Crowd.Destination = Waypoints.GetWalkDestination(*Waypoint, Crowd.Random);
	Crowd.MarkDecisionPoint();
	Waypoints.AddAgentToWaypoint(Waypoint, MassContext.GetEntity());

	return EStateTreeRunStatus::Running;
}

void FClaimWaypointTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadWrite<FCrowdAgentFragment>();
	Builder.AddReadOnly<FControllerIndexFragment>();
	Builder.AddReadOnly<FControllerStorageFragment>();
}
