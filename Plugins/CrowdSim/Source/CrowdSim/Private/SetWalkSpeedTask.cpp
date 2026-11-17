#include "SetWalkSpeedTask.h"
#include "CrowdAgentFragment.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "StateTreeLinker.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

bool FSetWalkSpeedTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(MoveTargetHandle);
	Linker.LinkExternalData(MovementHandle);
	return true;
}

EStateTreeRunStatus FSetWalkSpeedTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	TRACE_CPUPROFILER_EVENT_SCOPE(Set_WalkSpeed_Enter);
	const FMassMovementParameters& Movement{ Context.GetExternalData(MovementHandle) };

	// The speed rolled from the agent's personality profile, or the agent config's default without one.
	// (Was DefaultDesiredSpeed * Pace, which made every agent walk at about half speed.)
	Context.GetExternalData(MoveTargetHandle).DesiredSpeed.Set(
		Context.GetExternalData(CrowdHandle).Personality.GetWalkSpeed(Movement.DefaultDesiredSpeed, Movement.MaxSpeed));

	return EStateTreeRunStatus::Succeeded;
}