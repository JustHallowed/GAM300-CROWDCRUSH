#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeTaskBase.h"
#include "StateTreeExecutionContext.h"
#include "CrowdAgentFragment.h"
#include "PickDurationTask.generated.h"

USTRUCT()
struct FPickDurationInstanceData {
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Parameter)
	ECrowdTrait Trait{ ECrowdTrait::PATIENCE };

	// Duration in seconds: 0 in trait returns Min, 1 in trait returns Max
	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0"))
	float MinDuration{ 2.f };
	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0"))
	float MaxDuration{ 15.f };

	// +/- fraction randomised on top, so 2 agents with same trait don't match exactly
	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0", ClampMax = "1"))
	float Jitter{ 0.3f };

	UPROPERTY(VisibleAnywhere, Category = Output)
	float Duration{ 0.f };
};

USTRUCT(meta = (DisplayName = "Pick Duration"))
struct CROWDSIM_API FPickDurationTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FPickDurationInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
};
