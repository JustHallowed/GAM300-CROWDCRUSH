#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeExecutionContext.h"
#include "ClaimWaypointTask.generated.h"

class UWaypointHandlerSubsystem;
struct FCrowdAgentFragment;
struct FControllerStorageFragment;
struct FControllerIndexFragment;
struct FTransformFragment;
struct FAgentRadiusFragment;
struct FAgentHeightFragment;
struct FMassMovementParameters;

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
	// To weigh the members of a SET by what getting to each costs (CrowdDestinationChoice)
	TStateTreeExternalDataHandle<FTransformFragment> TransformHandle;
	TStateTreeExternalDataHandle<FAgentRadiusFragment> AgentRadiusHandle;
	TStateTreeExternalDataHandle<FAgentHeightFragment> AgentHeightHandle;
	TStateTreeExternalDataHandle<FMassMovementParameters> MovementParamsHandle;
};
