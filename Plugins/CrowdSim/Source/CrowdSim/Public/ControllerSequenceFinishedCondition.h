#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeConditionBase.h"
#include "StateTreeExecutionContext.h"
#include "ControllerSequenceFinishedCondition.generated.h"

struct FControllerIndexFragment;
struct FControllerStorageFragment;
struct FControllerEntry;

// True when an agent at step Index of Steps has nothing left to do: at an End step (spawners end every list with one) or
// past the last step (a list without one). What the Controller Sequence Finished condition tests
CROWDSIM_API bool IsControllerSequenceFinished(const TArray<FControllerEntry>& Steps, int32 Index);

USTRUCT()
struct FControllerSequenceFinishedInstanceData {
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Controller Sequence Finished"))
struct CROWDSIM_API FControllerSequenceFinishedCondition: public FMassStateTreeConditionBase {
	GENERATED_BODY()
	using FInstanceDataType = FControllerSequenceFinishedInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;

	TStateTreeExternalDataHandle<FControllerIndexFragment, EStateTreeExternalDataRequirement::Optional> ControllerIndexHandle;
	TStateTreeExternalDataHandle<FControllerStorageFragment, EStateTreeExternalDataRequirement::Optional> ControllerStorageHandle;
};
