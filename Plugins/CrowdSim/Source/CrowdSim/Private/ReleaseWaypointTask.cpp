#include "ReleaseWaypointTask.h"
#include "CrowdAgentFragment.h"
#include "MassStateTreeExecutionContext.h"
#include "StateTreeLinker.h"
#include "WaypointHandlerSubsystem.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool FReleaseWaypointTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(WaypointsHandle);
	return true;
}

EStateTreeRunStatus FReleaseWaypointTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	TRACE_CPUPROFILER_EVENT_SCOPE(Release_Waypoint_Enter);
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	
	if (AActor * Waypoint{ Crowd.TargetWaypoint.Get() })
		Context.GetExternalData(WaypointsHandle).RemoveAgentFromWaypoint(Waypoint, MassContext.GetEntity());
	
	Crowd.TargetWaypoint.Reset();
	Crowd.bArrivedInCrowd = false;
	// Linger/wander rolls made on the way here are behind it now: a restore from here on doesn't repeat them
	Crowd.MarkDecisionPoint();
	return EStateTreeRunStatus::Succeeded;
}