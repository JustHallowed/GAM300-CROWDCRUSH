#include "CurrentStepIsCondition.h"
#include "ControllerIndexFragment.h"
#include "ControllerStorageFragment.h"
#include "StateTreeLinker.h"
#include "MassStateTreeDependency.h"
#include "StructUtils/InstancedStruct.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool FCurrentStepIsCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(ControllerIndexHandle);
	Linker.LinkExternalData(ControllerStorageHandle);
	return true;
}

void FCurrentStepIsCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadOnly<FControllerIndexFragment>();
	Builder.AddReadOnly<FControllerStorageFragment>();
}

bool FCurrentStepIsCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	TRACE_CPUPROFILER_EVENT_SCOPE(Current_Step_Is_Test);
	const FControllerIndexFragment* ControllerIndex{ Context.GetExternalDataPtr(ControllerIndexHandle) };
	const FControllerStorageFragment* ControllerStorage{ Context.GetExternalDataPtr(ControllerStorageHandle) };
	if (!ControllerIndex || !ControllerStorage || !ControllerStorage->ControllerList.IsValidIndex(ControllerIndex->Index)) return false;

	const FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	if (!Data.StepType) return false;

	const FControllerEntry& CurrentEntry{ ControllerStorage->ControllerList[ControllerIndex->Index] };
	return CurrentEntry.Fragment.GetScriptStruct() == Data.StepType.Get();
}