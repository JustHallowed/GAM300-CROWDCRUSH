#include "DespawnCrowdTask.h"
#include "MassExecutionContext.h"
#include "MassStateTreeExecutionContext.h"

EStateTreeRunStatus FDespawnCrowdTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	// Into the running processor's command buffer, flushed when it's done. Running: the entity is gone before the tree ticks again
	MassContext.GetMassEntityExecutionContext().Defer().DestroyEntity(MassContext.GetEntity());
	return EStateTreeRunStatus::Running;
}
