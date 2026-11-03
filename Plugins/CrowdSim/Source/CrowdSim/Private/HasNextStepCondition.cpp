#include "HasNextStepCondition.h"
#include "ControllerIndexFragment.h"
#include "ControllerStorageFragment.h"
#include "MassStateTreeDependency.h"
#include "StateTreeLinker.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool FHasNextStepCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(ControllerIndexHandle);
	Linker.LinkExternalData(ControllerStorageHandle);
	return true;
}

void FHasNextStepCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadOnly<FControllerIndexFragment>();
	Builder.AddReadOnly<FControllerStorageFragment>();
}

bool FHasNextStepCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	TRACE_CPUPROFILER_EVENT_SCOPE(Has_Next_Step_Test);
	const FControllerIndexFragment* ControllerIndex{ Context.GetExternalDataPtr(ControllerIndexHandle) };
	const FControllerStorageFragment* ControllerStorage{ Context.GetExternalDataPtr(ControllerStorageHandle) };
	if (!ControllerIndex || !ControllerStorage) return false;
	return ControllerStorage->ControllerList.IsValidIndex(ControllerIndex->Index);
}