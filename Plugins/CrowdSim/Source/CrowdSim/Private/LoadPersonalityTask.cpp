#include "LoadPersonalityTask.h"
#include "StateTreeLinker.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool FLoadPersonalityTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	return true;
}

EStateTreeRunStatus FLoadPersonalityTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	TRACE_CPUPROFILER_EVENT_SCOPE(Load_Personality_Enter);
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	Data.WanderRadius = FMath::Lerp(Data.MinWanderRadius, Data.MaxWanderRadius, Crowd.Personality.Curiosity);

	return EStateTreeRunStatus::Running;
}