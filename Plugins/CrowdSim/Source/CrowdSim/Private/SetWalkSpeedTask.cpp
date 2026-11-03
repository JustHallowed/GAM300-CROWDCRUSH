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
	const float PersonalitySpeed{ Context.GetExternalData(CrowdHandle).Personality.WalkSpeed };
	const FMassMovementParameters& Movement{ Context.GetExternalData(MovementHandle) };

	// The speed rolled from the agent's personality profile, or the agent config's default without one.
	// (Was DefaultDesiredSpeed * Pace, which made every agent walk at about half speed.)
	const float Speed{ PersonalitySpeed > 0.f ? PersonalitySpeed : Movement.DefaultDesiredSpeed };
	Context.GetExternalData(MoveTargetHandle).DesiredSpeed.Set(FMath::Min(Speed, Movement.MaxSpeed));

	return EStateTreeRunStatus::Succeeded;
}