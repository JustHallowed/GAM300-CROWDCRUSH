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

// True while the agent waits in the queue of a zone with a Max inside (a gantry taken; UCrowdZoneSubsystem::IsQueued):
// ST_Crowd's Walk goes to Queue on it. The zone agent processor signals the agent as it joins, so Walk's tree ticks and
// tests it at once
USTRUCT(meta = (DisplayName = "Queued At Gate"))
struct CROWDSIM_API FQueuedAtGateCondition : public FMassStateTreeConditionBase {
	GENERATED_BODY()
	using FInstanceDataType = FQueuedAtGateInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;
};
