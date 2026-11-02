#include "ClaimWaypointTask.h"
#include "BaseWaypoint.h"
#include "ControllerIndexFragment.h"
#include "ControllerStorageFragment.h"
#include "CrowdAgentFragment.h"
#include "MassStateTreeExecutionContext.h"
#include "StateTreeLinker.h"
#include "WaypointHandlerSubsystem.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool FClaimWaypointTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(StorageHandle);
	Linker.LinkExternalData(IndexHandle);
	Linker.LinkExternalData(WaypointsHandle);
	return true;
}

EStateTreeRunStatus FClaimWaypointTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	TRACE_CPUPROFILER_EVENT_SCOPE(Crowd_Claim_Enter);
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	if (Crowd.TargetWaypoint.IsValid()) return EStateTreeRunStatus::Succeeded;
	
	const FControllerStorageFragment* Storage{ Context.GetExternalDataPtr(StorageHandle) };
	const FControllerIndexFragment* Index{ Context.GetExternalDataPtr(IndexHandle) };
	if (!Storage || !Index || !Storage->ControllerList.IsValidIndex(Index->Index)) return EStateTreeRunStatus::Failed;

	UWaypointHandlerSubsystem& Waypoints{ Context.GetExternalData(WaypointsHandle) };
	AActor* Destination{ Waypoints.ChooseRandomWaypoint(Storage->ControllerList[Index->Index]) };
	const ABaseWaypoint* Waypoint{ Cast<ABaseWaypoint>(Destination) };

	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };

	Crowd.TargetWaypoint = Destination;
	Crowd.Destination = Waypoint->GetSettledLocation();
	Waypoints.AddAgentToWaypoint(Destination, MassContext.GetEntity());
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	return EStateTreeRunStatus::Succeeded;
}