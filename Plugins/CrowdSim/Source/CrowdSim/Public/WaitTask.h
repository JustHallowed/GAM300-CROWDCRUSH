#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeTaskBase.h"
#include "StateTreeExecutionContext.h"
#include "WaitTask.generated.h"

class UMassSignalSubsystem;

USTRUCT()
struct FWaitInstanceData {
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0"))
	float Duration{ 1.f };	// Duration in seconds

	UPROPERTY()
	float EndTime{ 0.f };	// World Time (seconds) when the wait is over, set on enter
};

USTRUCT(meta = (DisplayName = "Wait"))
struct CROWDSIM_API FWaitTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FWaitInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const override;

	TStateTreeExternalDataHandle<UMassSignalSubsystem> SignalSubsystemHandle;
};
