#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeExecutionContext.h"
#include "SetWalkSpeedTask.generated.h"

struct FCrowdAgentFragment;
struct FMassMoveTargetFragment;
struct FMassMovementParameters;

USTRUCT()
struct FSetWalkSpeedInstanceData {
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Set Walk Speed"))
struct CROWDSIM_API FSetWalkSpeedTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FSetWalkSpeedInstanceData;

	FSetWalkSpeedTask() { bShouldCallTick = false; }

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
	TStateTreeExternalDataHandle<FMassMoveTargetFragment> MoveTargetHandle;
	TStateTreeExternalDataHandle<FMassMovementParameters> MovementHandle;
};
