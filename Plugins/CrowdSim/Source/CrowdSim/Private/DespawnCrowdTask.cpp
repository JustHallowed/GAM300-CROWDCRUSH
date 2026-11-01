#include "DespawnCrowdTask.h"
#include "CrowdSpawner.h"
#include "MassCommandBuffer.h"
#include "MassStateTreeExecutionContext.h"
#include "StateTreeLinker.h"
#include "MassEntityManager.h"
#include "MassSignalSubsystem.h"

namespace {
	void ScheduleNextTick(UWorld* World, FMassEntityHandle Entity, float DelaySeconds = 0.05f) {
		if (UMassSignalSubsystem* SignalSubsystem = World ? World->GetSubsystem<UMassSignalSubsystem>() : nullptr) {
			SignalSubsystem->DelaySignalEntity(UE::Mass::Signals::NewStateTreeTaskRequired, Entity, DelaySeconds);
		}
	}
}

bool FDespawnCrowdTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(TransformHandle);
	Linker.LinkExternalData(MoveTargetHandle);
	Linker.LinkExternalData(ShortPathHandle);
	return true;
}

EStateTreeRunStatus FDespawnCrowdTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	Data.Elapsed = 0.f;
	Data.StartScale = Context.GetExternalData(TransformHandle).GetTransform().GetScale3D();

	// Hold still while fading
	FMassMoveTargetFragment& MoveTarget{ Context.GetExternalData(MoveTargetHandle) };
	FMassNavMeshShortPathFragment& ShortPath{ Context.GetExternalData(ShortPathHandle) };
	MoveTarget.CreateNewAction(EMassMovementAction::Stand, *Context.GetWorld());
	//UE::MassNavigation::ActivateActionStand(Context.GetOwner(), MassContext.GetEntity(), 0.f, MoveTarget, ShortPath);
	
	ScheduleNextTick(Context.GetWorld(), MassContext.GetEntity());

	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FDespawnCrowdTask::Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const {
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };

	Data.Elapsed += DeltaTime;
	const float Alpha{ FMath::Clamp((Data.Elapsed - Data.DelayBeforeFade) / Data.FadeDuration, 0.f, 1.f) };
	// Fade as shrink: works with any representation
	Context.GetExternalData(TransformHandle).GetMutableTransform().SetScale3D(Data.StartScale * (1.f - Alpha));

	if (Alpha < 1.f) {
		ScheduleNextTick(Context.GetWorld(), MassContext.GetEntity());
		return EStateTreeRunStatus::Running;
	}

	if (ACrowdSpawner * Spawner{ Context.GetExternalData(CrowdHandle).Spawner.Get() }) {
		Spawner->NotifyAgentDespawned(MassContext.GetEntity());
	}

	FMassEntityManager& EntityManager = MassContext.GetEntityManager();
	EntityManager.Defer().DestroyEntity(MassContext.GetEntity());
	return EStateTreeRunStatus::Succeeded;	// entity is gone at the next flush
}