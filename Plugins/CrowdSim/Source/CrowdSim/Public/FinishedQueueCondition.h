#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeConditionBase.h"
#include "StateTreeExecutionContext.h"
#include "FinishedQueueCondition.generated.h"

struct FCrowdAgentFragment;

USTRUCT()
struct FFinishedQueueInstanceData {
	GENERATED_BODY()
};

// True when the agent has been let through its queue (FCrowdAgentFragment::FinishedQueue, set by AQueueWaypoint)
USTRUCT(meta = (DisplayName = "Finished Queue"))
struct CROWDSIM_API FFinishedQueueCondition : public FMassStateTreeConditionBase {
	GENERATED_BODY()
	using FInstanceDataType = FFinishedQueueInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
};
