#include "DestinationChangedCondition.h"
#include "CrowdAgentFragment.h"
#include "StateTreeLinker.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool FDestinationChangedCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	return true;
}

bool FDestinationChangedCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	TRACE_CPUPROFILER_EVENT_SCOPE(Destination_Changed_Test);
	const FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	return !Context.GetExternalData(CrowdHandle).Destination.Equals(Data.WalkingTo, Data.Tolerance);
}