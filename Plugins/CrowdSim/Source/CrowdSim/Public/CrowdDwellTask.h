#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeExecutionContext.h"
#include "CrowdDwell.h"
#include "CrowdDwellTask.generated.h"

class UMassSignalSubsystem;
struct FCrowdAgentFragment;
struct FTransformFragment;
struct FAgentRadiusFragment;
struct FAgentHeightFragment;
struct FMassMoveTargetFragment;
struct FMassMovementParameters;
struct FMassNavMeshCachedPathFragment;
struct FMassNavMeshShortPathFragment;

USTRUCT()
struct FCrowdDwellInstanceData {
	GENERATED_BODY()

	// Where it stands or walks to
	UPROPERTY()
	FVector Spot{ FVector::ZeroVector };

	// Walking to Spot (not standing)
	UPROPERTY()
	bool bWalking{ false };

	// A walk that isn't over by this time (world seconds) is given up: it stands where it is
	UPROPERTY()
	double WalkDeadline{ 0. };

	// It leaves at this time (world seconds); below 0 while it is still walking to its place
	UPROPERTY()
	double StayUntil{ -1. };

	// When it next looks at where it stands (world seconds)
	UPROPERTY()
	double NextLook{ 0. };
};

/**
 * Stopping between steps: ST_Crowd's Dwell state (it replaces Linger and Wander). The agent weighs where it stands and a few places round it
 * (CrowdDwell): somewhere clear of the places people queue, pass and get on and off (ICrowdQueueOwner::GetKeepClearDistance), by a wall, not crowded, not far to
 * walk. Where it stands is fine and nothing is better: it pauses there. A better place is near: it steps aside. One further off it likes: it goes and stands
 * there. Then it stays a while (its Patience) and the state succeeds. While it stays it looks at the place now and then, and goes on if the crowd grew past what
 * it puts up with or the place turned out to be somewhere to keep clear. Everything is judged from the agent's traits and FCrowdDwellTuning (Project Settings ->
 * Crowd Lanes -> Dwell); its choices draw from its own random stream (FCrowdAgentFragment::Random), as a replay needs. Needs no bindings.
 */
USTRUCT(meta = (DisplayName = "Dwell"))
struct CROWDSIM_API FCrowdDwellTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FCrowdDwellInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
	TStateTreeExternalDataHandle<FTransformFragment> TransformHandle;
	TStateTreeExternalDataHandle<FAgentRadiusFragment> AgentRadiusHandle;
	TStateTreeExternalDataHandle<FAgentHeightFragment> AgentHeightHandle;
	TStateTreeExternalDataHandle<FMassMoveTargetFragment> MoveTargetHandle;
	TStateTreeExternalDataHandle<FMassMovementParameters> MovementParamsHandle;
	TStateTreeExternalDataHandle<FMassNavMeshCachedPathFragment> CachedPathHandle;
	TStateTreeExternalDataHandle<FMassNavMeshShortPathFragment> ShortPathHandle;
	TStateTreeExternalDataHandle<UMassSignalSubsystem> SignalsHandle;

private:
	// What it makes of Place as somewhere to stand, without the wall (the cheap part): how clear it is of what is kept clear and how crowded. bIsOwnPlace: Place
	// is where the agent stands, so the agent's own share of the crowd there is taken off
	static CrowdDwell::FSpotFacts GatherFacts(UWorld& World, const FVector& Place, const FVector& Origin, bool bIsOwnPlace);

	// The wall's distance from Place (the dearer part: asked only for a place worth judging)
	static void AddWall(UWorld& World, const FVector& Place, CrowdDwell::FSpotFacts& Facts);

	// What it makes of the facts: its traits through the tuning
	static CrowdDwell::FWeights MakeWeights(const FCrowdAgentFragment& Crowd);

	// It stays where it stands for its time: StayUntil, and its StateTree wakes when that is over
	void BeginStay(FStateTreeExecutionContext& Context, FInstanceDataType& Data, double Now) const;

	// Stands it where it is, walks it to Data.Spot
	void Stand(FStateTreeExecutionContext& Context) const;
	void WalkToSpot(FStateTreeExecutionContext& Context, FInstanceDataType& Data, float Speed) const;
	float GetWalkSpeed(FStateTreeExecutionContext& Context) const;
	void WakeIn(FStateTreeExecutionContext& Context, float Seconds) const;
};
