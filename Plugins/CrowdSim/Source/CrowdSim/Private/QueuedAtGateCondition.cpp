#include "QueuedAtGateCondition.h"
#include "CrowdQueueOwner.h"
#include "CrowdZoneSubsystem.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeExecutionContext.h"

bool FQueuedAtGateCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	// Whoever keeps the queue it stands in (a gantry's, a lift's, ...)
	const UCrowdQueueDirectory* Queues{ UWorld::GetSubsystem<UCrowdQueueDirectory>(Context.GetWorld()) };
	return Queues && Queues->IsQueued(MassContext.GetEntity());
}

void FQueuedAtGateCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	// The queue owners are game-thread world subsystems (the zones, the lifts), read here through the directory: declaring the zone subsystem keeps the tree on
	// the game thread, as it has since this condition was made (the directory is not declared, or ST_Crowd's saved dependency list would change)
	Builder.AddReadOnly<UCrowdZoneSubsystem>();
}
