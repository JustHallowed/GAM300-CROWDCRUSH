#pragma once
#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "MassStateTreeTypes.h"
#include "StateTreeExecutionContext.h"
#include "QueueAtGateTask.generated.h"

class UMassSignalSubsystem;
struct FCrowdAgentFragment;
struct FCrowdGateTuning;
struct FTransformFragment;
struct FAgentRadiusFragment;
struct FAgentHeightFragment;
struct FMassMoveTargetFragment;
struct FMassMovementParameters;
struct FMassNavMeshCachedPathFragment;
struct FMassNavMeshShortPathFragment;

class UCrowdZoneSubsystem;

USTRUCT()
struct FQueueAtGateInstanceData {
	GENERATED_BODY()

	// Where it walks to or stands now: its place in the queue as it last stepped up to it
	UPROPERTY()
	FVector Spot{ FVector::ZeroVector };

	// It noticed its place move far enough ahead and steps up at this time (world seconds); below 0 while it doesn't
	UPROPERTY()
	double StepUpAt{ -1. };

	// How many times it has stepped up (its reaction time is drawn afresh each time)
	UPROPERTY()
	int32 StepUps{ 0 };

	// When it next looks whether its queue is jammed or another gantry is quicker (world seconds)
	UPROPERTY()
	double NextLook{ 0. };

	// Walking to Spot (not standing at it)
	UPROPERTY()
	bool bWalking{ false };
};

// What a queued agent does about its place in the queue (FQueueAtGateTask::DecideStep)
enum class ECrowdQueueStep : uint8 {
	// Its place hasn't moved far enough ahead to bother: it stands where it is
	Stay,
	// Its place is now behind it (someone cut in ahead): it gives way at once
	StepBack,
	// Its place moved far enough ahead: it notices, and steps up after its reaction time
	Notice,
	// Noticed, still reacting
	Reacting,
	// Reacted: it steps up to its place
	StepUp,
};

/**
 * Queuing at a zone with a Max inside (a gantry) or at a lift's stop (the same queue, FCrowdQueue; the walk task joins it at the lobby), ST_Crowd's Queue
 * state, entered from Walk once the agent has joined a queue
 * (Queued At Gate; the zone agent processor signals it as it joins). The queue's order and places are the zone's
 * (FCrowdZoneGate); how this agent queues is this task, from its personality:
 * - it walks to its place (Mass's own movement, a navmesh path: steering, slowing as it arrives, avoidance), at its walking
 *   speed from further off than StepUpWalkDistance, at its step-up speed (StepUpSpeedByPace) nearer, and stands there
 * - when its place moves on (the queue moved up; it's signalled), it only steps up once its place is further ahead than its
 *   StepUpDistanceByPatience (the impatient close small gaps), after its reaction time (ReactionByPace, different each time);
 *   when its place falls behind (someone cut in ahead), it gives way at once
 * - every QueueLookSeconds it looks whether its queue is jammed for its Patience (Failed: it avoids the zone a while and
 *   leaves the queue, Retry) or another gantry of the bank gets it through sooner (UCrowdZoneSubsystem::ChooseOtherGate;
 *   Succeeded: Walk plans again, round this one). Walk does the same for an agent still walking up to a full queue
 * Succeeds once it's let in (Walk takes it in along its route) or is in no queue. Ticks only when signalled. Walk keeps its
 * lane claims and queue place when it hands over to this (FWalkToDestinationTask::ExitState): the queue is part of its route
 */
USTRUCT(meta = (DisplayName = "Queue At Gate"))
struct CROWDSIM_API FQueueAtGateTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FQueueAtGateInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const override;
	// Not let in (its queue jammed, or the tree left Queue another way): it gives up its place and its route's claims. Let
	// in or switching gantry (Succeeded), Walk's new route keeps or replaces them
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
	TStateTreeExternalDataHandle<FTransformFragment> TransformHandle;
	TStateTreeExternalDataHandle<FAgentRadiusFragment> AgentRadiusHandle;
	TStateTreeExternalDataHandle<FAgentHeightFragment> AgentHeightHandle;
	TStateTreeExternalDataHandle<FMassMoveTargetFragment> MoveTargetHandle;
	TStateTreeExternalDataHandle<FMassMovementParameters> MovementParamsHandle;
	TStateTreeExternalDataHandle<FMassNavMeshCachedPathFragment> CachedPathHandle;
	TStateTreeExternalDataHandle<FMassNavMeshShortPathFragment> ShortPathHandle;
	TStateTreeExternalDataHandle<UMassSignalSubsystem> SignalsHandle;

	// What it does about its place: Ahead is how far (cm, along the way in) its place is ahead of where it stands now,
	// StepUpDistance how far it must be before it bothers, StepUpAt when it steps up (below 0: not reacting). Pure, for the
	// tests
	static ECrowdQueueStep DecideStep(double Ahead, double StepUpDistance, double StepUpAt, double Now);

	// Its reaction time (s) before its StepUps-th step up: by Pace, varied by its own random numbers
	static double ReactionSeconds(const FCrowdGateTuning& Tuning, float Pace, uint32 Seed, int32 StepUps);

	// How fast it walks to a spot Distance away (cm/s): its walking speed from further off than StepUpWalkDistance, its
	// step-up share of it nearer (by Pace)
	static float SpeedTo(const FCrowdGateTuning& Tuning, float Pace, float WalkSpeed, double Distance);

private:
	// Where Agent's queue place is (a gantry's, else a lift's) and the way in from it; false if it is in no queue
	static bool GetPlace(FStateTreeExecutionContext& Context, const UCrowdZoneSubsystem& Zones, FMassEntityHandle Agent, double Z, FVector& OutPlace, FVector& OutInward);

	// Walks it to Data.Spot (a plain navmesh path), or stands it there if it's there already
	void WalkToSpot(FStateTreeExecutionContext& Context, FInstanceDataType& Data) const;

	// Stands it where it is
	void Stand(FStateTreeExecutionContext& Context, FInstanceDataType& Data) const;

	// Its walking speed: its personality's, or the movement default
	float GetWalkSpeed(FStateTreeExecutionContext& Context) const;

	// Wakes its StateTree after Seconds
	void WakeIn(FStateTreeExecutionContext& Context, float Seconds) const;
};
