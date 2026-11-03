#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "MassNavigationFragments.h"
#include "StateTreeExecutionContext.h"
#include "GetDestinationTask.generated.h"

struct FCrowdAgentFragment;

USTRUCT()
struct FGetDestinationInstanceData {
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = Output)
	FMassTargetLocation Destination;

	UPROPERTY(VisibleAnywhere, Category = Output)
	FVector Position{ FVector::ZeroVector };
};

USTRUCT(meta = (DisplayName = "Get Destination"))
struct CROWDSIM_API FGetDestinationTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FGetDestinationInstanceData;

	FGetDestinationTask() { bShouldCallTick = false; }
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
};
