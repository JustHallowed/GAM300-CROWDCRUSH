#include "GetDestinationTask.h"
#include "CrowdAgentFragment.h"
#include "StateTreeLinker.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool FGetDestinationTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	return true;
}

EStateTreeRunStatus FGetDestinationTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	TRACE_CPUPROFILER_EVENT_SCOPE(Get_Destination_Enter);
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle)};
	if (!Crowd.TargetWaypoint.IsValid()) return EStateTreeRunStatus::Failed;

	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	Data.Position = Crowd.Destination;
	Data.Destination.EndOfPathPosition = Crowd.Destination;

	return EStateTreeRunStatus::Succeeded;
}