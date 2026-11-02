#include "AdvanceStepTask.h"
#include "ControllerIndexFragment.h"
#include "StateTreeLinker.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool FAdvanceStepTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(IndexHandle);
	return true;
}

EStateTreeRunStatus FAdvanceStepTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	TRACE_CPUPROFILER_EVENT_SCOPE(Advance_Step_Enter);
	FControllerIndexFragment* ControllerIndex{ Context.GetExternalDataPtr(IndexHandle) };
	if (!ControllerIndex) return EStateTreeRunStatus::Failed;

	++ControllerIndex->Index;
	return EStateTreeRunStatus::Succeeded;
}