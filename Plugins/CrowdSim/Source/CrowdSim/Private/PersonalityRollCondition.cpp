#include "PersonalityRollCondition.h"
#include "CrowdHurry.h"
#include "MassStateTreeDependency.h"
#include "StateTreeLinker.h"

bool FPersonalityRollCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	return true;
}

bool FPersonalityRollCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	// FRand (0..1), not Rand (an integer up to RAND_MAX), which made the roll pass only when it returned 0.
	// From the agent's own stream, so a replay's Run from Here rolls the same again (FCrowdAgentFragment::Random)
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	return Passes(Crowd, Context.GetInstanceData(*this), Crowd.Random.FRand());
}

bool FPersonalityRollCondition::Passes(const FCrowdAgentFragment& Crowd, const FPersonalityRollInstanceData& Data, float Roll) {
	// Trying to get somewhere after a failed walk (a jam, a gantry closed to it): no stopping on the way (bNotAfterFailedWalk)
	if (Data.bNotAfterFailedWalk && Crowd.bLastWalkFailed) return false;
	// In a hurry: no stopping on the way. The roll between steps is this moment's own (after a Release the seed is the next step's), not the walk just made's
	if (Data.bNotWhenHurried && CrowdHurry::IsHurried(Crowd)) return false;
	return Roll < FMath::Lerp(Data.ChanceAtZero, Data.ChanceAtOne, Crowd.Personality.Get(Data.Trait));
}

void FPersonalityRollCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	// Read-write: drawing advances the agent's random stream
	Builder.AddReadWrite<FCrowdAgentFragment>();
}
