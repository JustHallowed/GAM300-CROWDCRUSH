#include "QueuedAtGateCondition.h"
#include "CrowdLiftSubsystem.h"
#include "CrowdZoneSubsystem.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeExecutionContext.h"

bool FQueuedAtGateCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	const UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(Context.GetWorld()) };
	if (Zones && Zones->IsQueued(MassContext.GetEntity())) return true;
	// A lift's queue is the same queue, for another thing (the lift subsystem is a game-thread world subsystem, read here as the zones' is)
	const UCrowdLiftSubsystem* Lifts{ UWorld::GetSubsystem<UCrowdLiftSubsystem>(Context.GetWorld()) };
	return Lifts && Lifts->IsQueuedForLift(MassContext.GetEntity());
}

void FQueuedAtGateCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadOnly<UCrowdZoneSubsystem>();
}
