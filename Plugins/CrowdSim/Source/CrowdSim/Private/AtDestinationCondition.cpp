#include "AtDestinationCondition.h"
#include "CrowdAgentFragment.h"
#include "MassCommonFragments.h"
#include "MassStateTreeDependency.h"
#include "StateTreeLinker.h"

bool FAtDestinationCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(TransformHandle);
	return true;
}

void FAtDestinationCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadOnly<FCrowdAgentFragment>();
	Builder.AddReadOnly<FTransformFragment>();
}

bool FAtDestinationCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	return Context.GetExternalData(CrowdHandle).IsAtDestination(Context.GetExternalData(TransformHandle).GetTransform().GetLocation());
}
