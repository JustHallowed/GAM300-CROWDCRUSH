#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeTaskBase.h"
#include "StateTreeExecutionContext.h"
#include "CrowdAgentFragment.h"
#include "LoadPersonalityTask.generated.h"

USTRUCT()
struct FLoadPersonalityInstanceData {
	GENERATED_BODY()

	// Wander Radius in cm: 0 in Curiousity returns Min, 1 in Curiousity returns Max
	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0"))
	float MinWanderRadius{ 500.f };
	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0"))
	float MaxWanderRadius{ 3000.f };

	UPROPERTY(VisibleAnywhere, Category = Output)
	float WanderRadius{ 1000.f };
};

USTRUCT(meta = (DisplayName = "Load Personality"))
struct CROWDSIM_API FLoadPersonalityTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FLoadPersonalityInstanceData;

	FLoadPersonalityTask() { bShouldCallTick = false; }
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
};
