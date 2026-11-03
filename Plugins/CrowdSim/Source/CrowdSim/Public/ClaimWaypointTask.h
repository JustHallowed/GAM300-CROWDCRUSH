#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeExecutionContext.h"
#include "ClaimWaypointTask.generated.h"

class UWaypointHandlerSubsystem;
struct FCrowdAgentFragment;
struct FControllerStorageFragment;
struct FControllerIndexFragment;


USTRUCT()
struct FClaimWaypointInstanceData {
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Claim Waypoint"))
struct CROWDSIM_API FClaimWaypointTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FClaimWaypointInstanceData;

	FClaimWaypointTask() { bShouldCallTick = false; }

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
	TStateTreeExternalDataHandle<FControllerStorageFragment, EStateTreeExternalDataRequirement::Optional> StorageHandle;
	TStateTreeExternalDataHandle<FControllerIndexFragment, EStateTreeExternalDataRequirement::Optional> IndexHandle;
	TStateTreeExternalDataHandle<UWaypointHandlerSubsystem> WaypointsHandle;
};
