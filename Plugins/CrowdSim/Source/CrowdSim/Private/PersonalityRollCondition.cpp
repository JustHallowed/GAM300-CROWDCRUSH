#include "PersonalityRollCondition.h"
#include "StateTreeLinker.h"

bool FPersonalityRollCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	return true;
}

bool FPersonalityRollCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	const FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	const float Chance{ FMath::Lerp(Data.ChanceAtZero, Data.ChanceAtOne, Crowd.Personality.Get(Data.Trait)) };

	return FMath::Rand() < Chance;
}