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
	const float Pace{ Context.GetExternalData(CrowdHandle).Personality.Pace };
	const FMassMovementParameters& Movement{ Context.GetExternalData(MovementHandle) };
	
	const float Speed{ Movement.DefaultDesiredSpeed * Pace };
	Context.GetExternalData(MoveTargetHandle).DesiredSpeed.Set(FMath::Min(Speed, Movement.MaxSpeed));

	return EStateTreeRunStatus::Succeeded;
}