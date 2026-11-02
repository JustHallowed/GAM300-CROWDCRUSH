#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeConditionBase.h"
#include "StateTreeExecutionContext.h"
#include "ControllerFloorFragment.h"
#include "CurrentStepIsCondition.generated.h"

struct FControllerIndexFragment;
struct FControllerStorageFragment;

USTRUCT()
struct FCurrentStepIsInstanceData {
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Parameter, meta = (BaseStruct = "/Script/CrowdSim.ControllerBaseFragment"))
	TObjectPtr<UScriptStruct> StepType{ FControllerFloorFragment::StaticStruct() };
};

USTRUCT(meta = (DisplayName = "Current Step Is"))
struct CROWDSIM_API FCurrentStepIsCondition: public FMassStateTreeConditionBase {
	GENERATED_BODY()
	using FInstanceDataType = FCurrentStepIsInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;

	TStateTreeExternalDataHandle<FControllerIndexFragment, EStateTreeExternalDataRequirement::Optional> ControllerIndexHandle;
	TStateTreeExternalDataHandle<FControllerStorageFragment, EStateTreeExternalDataRequirement::Optional> ControllerStorageHandle;
};
