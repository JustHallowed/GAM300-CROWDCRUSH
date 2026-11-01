#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeTaskBase.h"
#include "StateTreeExecutionContext.h"
#include "MassCommonFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "CrowdAgentFragment.h"
#include "ChooseWaypointTask.generated.h"

USTRUCT()
struct FChooseWaypointInstanceData {
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = Output)
	FMassTargetLocation Destination;
};

USTRUCT(meta = (DisplayName = "Choose Waypoint"))
struct CROWDSIM_API FChooseWaypointTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FChooseWaypointInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
};
