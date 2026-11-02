// Despawn crowd when they reach their destination
#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeExecutionContext.h"
#include "DespawnCrowdTask.generated.h"

USTRUCT()
struct FDespawnCrowdInstanceData {
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Despawn Crowd"))
struct CROWDSIM_API FDespawnCrowdTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FDespawnCrowdInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
