// Despawn crowd when they reach their destination
#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "MassCommonFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "CrowdAgentFragment.h"
#include "DespawnCrowdTask.generated.h"

USTRUCT()
struct FDespawnCrowdInstanceData {
	GENERATED_BODY()

	FVector StartScale = FVector::OneVector;

	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0"))
	float DelayBeforeFade = 0.2f;

	UPROPERTY(EditAnywhere, Category = Parameter, meta = (ClampMin = "0.01"))
	float FadeDuration = 2.f;

	float Elapsed = 0.f;
};

USTRUCT(meta = (DisplayName = "Despawn Crowd"))
struct CROWDSIM_API FDespawnCrowdTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FDespawnCrowdInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
	TStateTreeExternalDataHandle<FTransformFragment> TransformHandle;
	TStateTreeExternalDataHandle<FMassMoveTargetFragment> MoveTargetHandle;
	TStateTreeExternalDataHandle<FMassNavMeshShortPathFragment> ShortPathHandle;
};
