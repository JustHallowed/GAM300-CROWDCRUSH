#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeConditionBase.h"
#include "StateTreeExecutionContext.h"
#include "AtDestinationCondition.generated.h"

struct FCrowdAgentFragment;
struct FTransformFragment;
struct FAgentRadiusFragment;

USTRUCT()
struct FAtDestinationInstanceData {
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0"))
	float SameFloorHeight{ 100.f };
};

USTRUCT(meta = (DisplayName = "At Destination"))
struct CROWDSIM_API FAtDestinationCondition: public FMassStateTreeConditionBase {
	GENERATED_BODY()
	using FInstanceDataType = FAtDestinationInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
	TStateTreeExternalDataHandle<FTransformFragment> TransformHandle;
	TStateTreeExternalDataHandle<FAgentRadiusFragment> AgentRadiusHandle;
};
