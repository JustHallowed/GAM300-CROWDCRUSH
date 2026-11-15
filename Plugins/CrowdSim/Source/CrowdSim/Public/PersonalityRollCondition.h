#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeConditionBase.h"
#include "StateTreeExecutionContext.h"
#include "CrowdAgentFragment.h"
#include "PersonalityRollCondition.generated.h"

USTRUCT()
struct FPersonalityRollInstanceData {
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Parameter)
	ECrowdTrait Trait{ ECrowdTrait::CURIOSITY };

	// Chance of passing
	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0", ClampMax = "1"))
	float ChanceAtZero{ 0.f };
	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0", ClampMax = "1"))
	float ChanceAtOne{ 0.5f};
};

USTRUCT(meta = (DisplayName = "Personality Roll"))
struct CROWDSIM_API FPersonalityRollCondition: public FMassStateTreeConditionBase {
	GENERATED_BODY()
	using FInstanceDataType = FPersonalityRollInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
};
