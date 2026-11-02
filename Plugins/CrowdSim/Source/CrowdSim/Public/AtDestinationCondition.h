#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeConditionBase.h"
#include "StateTreeExecutionContext.h"
#include "AtDestinationCondition.generated.h"

struct FCrowdAgentFragment;
struct FTransformFragment;

USTRUCT()
struct FAtDestinationInstanceData {
	GENERATED_BODY()
};

// True when the agent stands at the waypoint it claimed (FCrowdAgentFragment::IsAtDestination)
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
};
