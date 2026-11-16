#include "PersonalityRollCondition.h"
#include "MassStateTreeDependency.h"
#include "StateTreeLinker.h"

bool FPersonalityRollCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	return true;
}

bool FPersonalityRollCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	const FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	const float Chance{ FMath::Lerp(Data.ChanceAtZero, Data.ChanceAtOne, Crowd.Personality.Get(Data.Trait)) };

	// FRand (0..1), not Rand (an integer up to RAND_MAX), which made the roll pass only when it returned 0.
	// From the agent's own stream, so a replay's Run from Here rolls the same again (FCrowdAgentFragment::Random)
	return Crowd.Random.FRand() < Chance;
}

void FPersonalityRollCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	// Read-write: drawing advances the agent's random stream
	Builder.AddReadWrite<FCrowdAgentFragment>();
}
