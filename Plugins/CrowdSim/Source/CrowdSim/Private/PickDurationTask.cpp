#include "PickDurationTask.h"
#include "StateTreeLinker.h"

bool FPickDurationTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	return true;
}

EStateTreeRunStatus FPickDurationTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	const float Base{ FMath::Lerp(Data.MinDuration, Data.MaxDuration, Crowd.Personality.Get(Data.Trait)) };
	Data.Duration = Base * FMath::FRandRange(1.f - Data.Jitter, 1.f + Data.Jitter);

	return EStateTreeRunStatus::Succeeded;
}