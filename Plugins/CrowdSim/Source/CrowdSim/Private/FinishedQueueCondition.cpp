#include "FinishedQueueCondition.h"
#include "CrowdAgentFragment.h"
#include "MassStateTreeDependency.h"
#include "StateTreeLinker.h"

bool FFinishedQueueCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	return true;
}

void FFinishedQueueCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadOnly<FCrowdAgentFragment>();
}

bool FFinishedQueueCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	return Crowd.FinishedQueue;
}
