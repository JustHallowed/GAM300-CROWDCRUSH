#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeExecutionContext.h"
#include "AdvanceStepTask.generated.h"

struct FControllerIndexFragment;

USTRUCT()
struct FAdvanceStepInstanceData {
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Advance Step"))
struct CROWDSIM_API FAdvanceStepTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FAdvanceStepInstanceData;

	FAdvanceStepTask() { bShouldCallTick = false; }

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;

	TStateTreeExternalDataHandle<FControllerIndexFragment, EStateTreeExternalDataRequirement::Optional> IndexHandle;
};
