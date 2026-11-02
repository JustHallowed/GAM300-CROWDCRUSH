#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeConditionBase.h"
#include "StateTreeExecutionContext.h"
#include "DestinationChangedCondition.generated.h"

struct FCrowdAgentFragment;

USTRUCT()
struct FDestinationChangedInstanceData {
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Input)
	FVector WalkingTo{ FVector::ZeroVector };

	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0"))
	float Tolerance{ 10.f };	// how much the waypoint needs to move before agent replans (in cm)
};

USTRUCT(meta = (DisplayName = "Destination Changed"))
struct CROWDSIM_API FDestinationChangedCondition: public FMassStateTreeConditionBase {
	GENERATED_BODY()
	using FInstanceDataType = FDestinationChangedInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
};
