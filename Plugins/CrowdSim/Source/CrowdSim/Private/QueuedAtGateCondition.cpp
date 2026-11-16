#include "QueuedAtGateCondition.h"
#include "CrowdZoneSubsystem.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeExecutionContext.h"

bool FQueuedAtGateCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	const UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(Context.GetWorld()) };
	if (!Zones) return false;
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	return Zones->IsQueued(MassContext.GetEntity());
}

void FQueuedAtGateCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadOnly<UCrowdZoneSubsystem>();
}
