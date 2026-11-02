#include "ControllerSequenceFinishedCondition.h"
#include "ControllerIndexFragment.h"
#include "ControllerStorageFragment.h"
#include "StateTreeLinker.h"
#include "MassStateTreeDependency.h"
#include "StructUtils/InstancedStruct.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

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
	if (!ControllerIndex || !ControllerStorage) return false;

	const TArray<FControllerEntry>& ControllerList{ ControllerStorage->ControllerList };
	if (ControllerList.IsEmpty()) return false;
	return ControllerIndex->Index >= ControllerList.Num();
}