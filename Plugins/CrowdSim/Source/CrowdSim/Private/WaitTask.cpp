#include "WaitTask.h"
#include "MassSignalSubsystem.h"
#include "MassStateTreeExecutionContext.h"
#include "StateTreeLinker.h"

bool FWaitTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(SignalSubsystemHandle);
	return true;
}

EStateTreeRunStatus FWaitTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	Data.EndTime = Context.GetWorld()->GetTimeSeconds() + Data.Duration;

	Context.GetExternalData(SignalSubsystemHandle).DelaySignalEntity(UE::Mass::Signals::StateTreeActivate, MassContext.GetEntity(), Data.Duration);

	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FWaitTask::Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const {
	const FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	return Context.GetWorld()->GetTimeSeconds() >= Data.EndTime ? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Running;
}