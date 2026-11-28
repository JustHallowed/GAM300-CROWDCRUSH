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

	// Never passes while the agent is trying to get somewhere after a failed walk (FCrowdAgentFragment::bLastWalkFailed):
	// for stops on the way such as Linger and Wander (Wander has no stuck check: a jammed agent that wandered stayed stuck)
	UPROPERTY(EditAnywhere, Category = Parameter)
	bool bNotAfterFailedWalk{ true };

	// Never passes while the agent is in a hurry (CrowdHurry): a hurried agent does not stop to dwell
	UPROPERTY(EditAnywhere, Category = Parameter)
	bool bNotWhenHurried{ true };
};

USTRUCT(meta = (DisplayName = "Personality Roll"))
struct CROWDSIM_API FPersonalityRollCondition: public FMassStateTreeConditionBase {
	GENERATED_BODY()
	using FInstanceDataType = FPersonalityRollInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;

	// Whether the roll passes for this agent, Roll a random number in [0, 1): with a chance by its trait, never after a
	// failed walk if bNotAfterFailedWalk
	static bool Passes(const FCrowdAgentFragment& Crowd, const FPersonalityRollInstanceData& Data, float Roll);

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
};
