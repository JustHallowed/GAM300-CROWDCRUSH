#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeExecutionContext.h"
#include "ReleaseWaypointTask.generated.h"

class UWaypointHandlerSubsystem;
struct FCrowdAgentFragment;

USTRUCT()
struct FReleaseWaypointInstanceData {
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Release Waypoint"))
struct CROWDSIM_API FReleaseWaypointTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FReleaseWaypointInstanceData;

	FReleaseWaypointTask() { bShouldCallTick = false; }

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
	TStateTreeExternalDataHandle<UWaypointHandlerSubsystem> WaypointsHandle;
};
