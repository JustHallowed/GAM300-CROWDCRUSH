#include "PersonalityRollCondition.h"
#include "StateTreeLinker.h"

bool FPersonalityRollCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	return true;
}

bool FPersonalityRollCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	// FRand (0..1), not Rand (an integer up to RAND_MAX), which made the roll pass only when it returned 0
	return Passes(Context.GetExternalData(CrowdHandle), Context.GetInstanceData(*this), FMath::FRand());
}

bool FPersonalityRollCondition::Passes(const FCrowdAgentFragment& Crowd, const FPersonalityRollInstanceData& Data, float Roll) {
	// Trying to get somewhere after a failed walk (a jam, a gantry closed to it): no stopping on the way (bNotAfterFailedWalk)
	if (Data.bNotAfterFailedWalk && Crowd.bLastWalkFailed) return false;
	return Roll < FMath::Lerp(Data.ChanceAtZero, Data.ChanceAtOne, Crowd.Personality.Get(Data.Trait));
}
