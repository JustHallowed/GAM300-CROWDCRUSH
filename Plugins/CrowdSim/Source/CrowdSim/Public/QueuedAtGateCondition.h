#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeConditionBase.h"
#include "StateTreeExecutionContext.h"
#include "QueuedAtGateCondition.generated.h"

USTRUCT()
struct FQueuedAtGateInstanceData {
	GENERATED_BODY()
};

// True while the agent stands in a queue of any owner (ICrowdQueueOwner, through UCrowdQueueDirectory: a zone with a Max inside, a gantry taken; a lift's stop):
// ST_Crowd's Walk goes to Queue on it. The owner signals the agent as it joins (the zone agent processor, the lift subsystem), so Walk's tree ticks and tests it
// at once
USTRUCT(meta = (DisplayName = "Queued At Gate"))
struct CROWDSIM_API FQueuedAtGateCondition : public FMassStateTreeConditionBase {
	GENERATED_BODY()
	using FInstanceDataType = FQueuedAtGateInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;
};
