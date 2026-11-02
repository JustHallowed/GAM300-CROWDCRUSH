#include "ControllerSequenceFinishedCondition.h"
#include "ControllerEndFragment.h"
#include "ControllerIndexFragment.h"
#include "ControllerStorageFragment.h"
#include "StateTreeLinker.h"
#include "MassStateTreeDependency.h"
#include "StructUtils/InstancedStruct.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool IsControllerSequenceFinished(const TArray<FControllerEntry>& Steps, int32 Index) {
	return !Steps.IsValidIndex(Index) || Steps[Index].IsStep<FControllerEndFragment>();
}

bool FControllerSequenceFinishedCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(ControllerIndexHandle);
	Linker.LinkExternalData(ControllerStorageHandle);
	return true;
}

void FControllerSequenceFinishedCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadOnly<FControllerIndexFragment>();
	Builder.AddReadOnly<FControllerStorageFragment>();
}

bool FControllerSequenceFinishedCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	TRACE_CPUPROFILER_EVENT_SCOPE(Controller_Sequence_Finished_Test);
	const FControllerIndexFragment* ControllerIndex{ Context.GetExternalDataPtr(ControllerIndexHandle) };
	const FControllerStorageFragment* ControllerStorage{ Context.GetExternalDataPtr(ControllerStorageHandle) };
	// Not a spawner agent (no step list): never finished
	if (!ControllerIndex || !ControllerStorage) return false;

	return IsControllerSequenceFinished(ControllerStorage->ControllerList, ControllerIndex->Index);
}
