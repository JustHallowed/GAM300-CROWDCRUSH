#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeExecutionContext.h"
#include "ClaimQueueWaypointTask.generated.h"

class UWaypointHandlerSubsystem;
struct FCrowdAgentFragment;
struct FControllerStorageFragment;
struct FControllerIndexFragment;

USTRUCT()
struct FClaimQueueWaypointInstanceData {
	GENERATED_BODY()
};

// Like FClaimWaypointTask, but only for AQueueWaypoint targets: the agent also joins the waypoint's queue
USTRUCT(meta = (DisplayName = "Claim Queue Waypoint"))
struct CROWDSIM_API FClaimQueueWaypointTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FClaimQueueWaypointInstanceData;

	FClaimQueueWaypointTask() { bShouldCallTick = false; }

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
	TStateTreeExternalDataHandle<FControllerStorageFragment, EStateTreeExternalDataRequirement::Optional> StorageHandle;
	TStateTreeExternalDataHandle<FControllerIndexFragment, EStateTreeExternalDataRequirement::Optional> IndexHandle;
	TStateTreeExternalDataHandle<UWaypointHandlerSubsystem> WaypointsHandle;
};
