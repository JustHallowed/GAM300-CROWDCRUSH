#include "PickDurationTask.h"
#include "MassStateTreeDependency.h"
#include "StateTreeLinker.h"

bool FPickDurationTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	return true;
}

EStateTreeRunStatus FPickDurationTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	const float Base{ FMath::Lerp(Data.MinDuration, Data.MaxDuration, Crowd.Personality.Get(Data.Trait)) };
	// From the agent's own stream, so a replay's Run from Here picks the same again (FCrowdAgentFragment::Random)
	Data.Duration = Base * Crowd.Random.FRandRange(1.f - Data.Jitter, 1.f + Data.Jitter);

	return EStateTreeRunStatus::Succeeded;
}

void FPickDurationTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	// Read-write: drawing advances the agent's random stream
	Builder.AddReadWrite<FCrowdAgentFragment>();
}
