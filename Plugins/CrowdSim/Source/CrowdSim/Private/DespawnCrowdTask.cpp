#include "DespawnCrowdTask.h"
#include "MassEntityManager.h"
#include "MassStateTreeExecutionContext.h"

EStateTreeRunStatus FDespawnCrowdTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	MassContext.GetEntityManager().Defer().DestroyEntity(MassContext.GetEntity());
	return EStateTreeRunStatus::Running;
}