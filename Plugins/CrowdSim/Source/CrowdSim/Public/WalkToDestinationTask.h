#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeExecutionContext.h"
#include "CrowdChoicePoint.h"
#include "WalkToDestinationTask.generated.h"

namespace CrowdLift { struct FLeg; }
class UWaypointHandlerSubsystem;
class UMassSignalSubsystem;
struct FCrowdAgentFragment;
struct FCrowdRoutePreference;
struct FTransformFragment;
struct FAgentRadiusFragment;
struct FAgentHeightFragment;
struct FMassMoveTargetFragment;
struct FMassMovementParameters;
struct FMassNavMeshCachedPathFragment;
struct FMassNavMeshShortPathFragment;

USTRUCT()
struct FWalkToDestinationInstanceData {
	GENERATED_BODY()

	// Where the current path goes and the navmesh version it was found on: a change to either asks for a new path
	UPROPERTY()
	FVector PathDestination{ FVector::ZeroVector };

	UPROPERTY()
	int32 PathNavVersion{ INDEX_NONE };

	// Stuck detection: where the agent was at the last progress check, and when the next one is due (world seconds)
	UPROPERTY()
	FVector ProgressLocation{ FVector::ZeroVector };

	UPROPERTY()
	double NextProgressCheckTime{ 0. };

	// Progress checks in a row that found it had barely moved (see FWalkToDestinationTask::DecideProgress)
	UPROPERTY()
	int32 StuckChecks{ 0 };

	// Entered before its refused route's pause was over (FCrowdAgentFragment::NextRouteAttempt): it waits that out first
	UPROPERTY()
	bool bWaitingToPlan{ false };

	// Its path ends at a lift's lobby (the route goes by a lift: Crowd Lanes -> Lift): the lift, the stops it rides between and the lobby. At the end
	// of the path it asks the lift to board
	UPROPERTY()
	bool bLiftLeg{ false };

	UPROPERTY()
	int32 LegLiftId{ INDEX_NONE };

	UPROPERTY()
	int32 LegFromStop{ INDEX_NONE };

	UPROPERTY()
	int32 LegToStop{ INDEX_NONE };

	UPROPERTY()
	FVector LegLobby{ FVector::ZeroVector };

	// The cabin was called as the agent came near (once per path)
	UPROPERTY()
	bool bLiftCalled{ false };

	// It boarded a lift: it only waits to be let go (the lift moves it), then plans again from where it is let out
	UPROPERTY()
	bool bOnLift{ false };

	// The choice points it has looked at on this walk (hesitating at each is rolled once, whatever came of it); a short list, the oldest forgotten
	UPROPERTY()
	TArray<FCrowdChoicePoint> RolledChoicePoints;

	// It stops until this time (world seconds; below 0: not stopped) to look at a choice point, then plans again
	UPROPERTY()
	double HesitateUntil{ -1. };
};

// What a progress check decides about a walking agent
enum class EWalkProgress : uint8 { KeepWalking, ArrivedInCrowd, Stuck };

/**
 * Walks the agent to FCrowdAgentFragment::Destination (set by Claim Waypoint) along the navmesh, at the speed already
 * on its move target (Set Walk Speed). Replaces NavMesh Path Follow in ST_Crowd's Walk state:
 * - asks for a new path when the destination moves (a waypoint dragged, UWaypointHandlerSubsystem::MovedWaypoint)
 *   or the navmesh is rebuilt (a wall placed or moved, UWaypointHandlerSubsystem::GetNavVersion)
 * - Succeeds only when the agent is at the destination (FCrowdAgentFragment::IsAtDestination, the same test as At Destination);
 *   Fails when there's no path, the target is gone, or the path ended somewhere else (e.g. a partial path to an unreachable
 *   spot), so the state tree can wait (Retry) before trying again instead of asking for the same failing path every frame.
 * - Stuck detection: every ProgressCheckInterval it checks the agent got somewhere. Barely moving for StuckChecksNeeded
 *   checks in a row near the waypoint (the crowd there in the way) counts as arrived; further away it fails, so Retry
 *   pauses and a new path is found. Several checks, so slow dense flow (a queue at a gate) isn't taken for stuck.
 * - A refused route (no path, a zone closed to it) is planned again only after a pause (FCrowdWaitTuning::
 *   RouteRetryByPatience): entered sooner than that, however the StateTree got back here, it waits the rest out first. So
 *   a refused agent plans at most once a pause, even if a state meant to make it wait doesn't (a per-frame loop of failing
 *   routes was the worst cost in a profile, 2026-11-17).
 * - A route that goes by a lift (Crowd Lanes -> Lift) is walked in legs: the path ends at the lift's lobby, where the agent asks to board
 *   (UCrowdLiftSubsystem::AskToBoard); queued, it hands over to Queue At Gate (the same Queue state as a gantry's), and let in it boards (back here,
 *   EnterState); aboard it only waits (the lift moves it, UCrowdLiftRiderProcessor; no stuck check, no steering) until it is let go at its stop (or put
 *   back at its lobby if the cabin left), then plans again from there. The ride's state is the lift subsystem's, by agent, so it survives the Queue state
 * Ticks only when the agent's StateTree is signalled (path done, waypoint moved, navmesh rebuilt, progress check due).
 */
USTRUCT(meta = (DisplayName = "Walk To Destination"))
struct CROWDSIM_API FWalkToDestinationTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()
	using FInstanceDataType = FWalkToDestinationInstanceData;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const override;
	// Its route's corridor lanes stop counting it (hybrid navigation's lane claims, UCrowdZoneSubsystem)
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
	TStateTreeExternalDataHandle<FTransformFragment> TransformHandle;
	TStateTreeExternalDataHandle<FAgentRadiusFragment> AgentRadiusHandle;
	TStateTreeExternalDataHandle<FAgentHeightFragment> AgentHeightHandle;
	TStateTreeExternalDataHandle<FMassMoveTargetFragment> MoveTargetHandle;
	TStateTreeExternalDataHandle<FMassMovementParameters> MovementParamsHandle;
	TStateTreeExternalDataHandle<FMassNavMeshCachedPathFragment> CachedPathHandle;
	TStateTreeExternalDataHandle<FMassNavMeshShortPathFragment> ShortPathHandle;
	TStateTreeExternalDataHandle<UWaypointHandlerSubsystem> WaypointsHandle;
	TStateTreeExternalDataHandle<UMassSignalSubsystem> SignalsHandle;

	// Seconds between progress checks while walking
	static constexpr float ProgressCheckInterval{ 1.f };
	// Less than this (cm) since the last check is barely moving: 0.3 m/s, the slowest walking speed a profile allows
	// (UCrowdPersonalityProfile::WalkSpeed's ClampMin), so only a blocked agent stays under it
	static constexpr float MinProgress{ 30.f };
	// Checks in a row barely moving before it counts as stuck
	static constexpr int32 StuckChecksNeeded{ 3 };

	// What a progress check decides: keep walking while it's moving (or hasn't been barely moving for long enough),
	// otherwise arrived if within FCrowdAgentFragment::CrowdArrivalRadius of its destination, else stuck.
	// InOutStuckChecks counts the checks in a row it barely moved. Pure, for the tests
	// ChecksNeeded: how many such checks make it stuck (more while waiting to get on an escalator)
	static EWalkProgress DecideProgress(float MovedSinceLastCheck, bool bWithinCrowdArrivalRadius, int32& InOutStuckChecks,
		int32 ChecksNeeded = StuckChecksNeeded);

private:
	bool IsAtDestination(FStateTreeExecutionContext& Context) const;

	// The agent's walking speed: what Set Walk Speed put on its move target, or the movement default if nothing did
	float GetWalkSpeed(FStateTreeExecutionContext& Context) const;

	// Asks for a path from where the agent stands to its destination and starts it walking. False if there's none
	bool RequestPath(FStateTreeExecutionContext& Context) const;

	// How the agent weighs the cost of a route (smart pathing)
	FCrowdRoutePreference MakeRoutePreference(FStateTreeExecutionContext& Context) const;

	// RequestPath, unless its last refusal's pause isn't over (then it waits for it: Running, bWaitingToPlan). A refusal
	// starts a new pause. Running (walking or waiting), or Failed
	EStateTreeRunStatus PlanOrWait(FStateTreeExecutionContext& Context) const;

	// Remembers where the agent is and schedules the next progress check. bNewPath: also forget earlier stuck checks
	void StartProgressCheck(FStateTreeExecutionContext& Context, bool bNewPath) const;

	// On its way to a lift's lobby and near it: the cabin is called, so it is there when the agent is (once per path)
	void PreCallLift(FStateTreeExecutionContext& Context) const;

	// At a choice point (a lane-only zone its route heads into, or its lift's lobby) just outside where people queue, an unsure agent stops to look: rolled once
	// for each choice point (CrowdHesitate), never in a place Dwell would not stand in. True if it stopped (it plans again once its pause is over)
	bool TryHesitate(FStateTreeExecutionContext& Context, FInstanceDataType& Data, const FVector& Location) const;

	// Wakes its StateTree after Seconds (it only ticks when signalled)
	void WakeIn(FStateTreeExecutionContext& Context, float Seconds) const;

	// The agent has a ride (UCrowdLiftSubsystem::GetLegStep): boards, waits to board or rides. False if it has none: it walks its route. OutStatus: what
	// the task returns
	bool FollowLift(FStateTreeExecutionContext& Context, EStateTreeRunStatus& OutStatus) const;

	// The agent stands at the lobby of Leg (the path ended there, or it was put back): asks to board (boards at once if let in; queued otherwise, the
	// Queue state takes it); Failed, after a pause as for a refused route, if there is no such lift
	EStateTreeRunStatus AskAtLobby(FStateTreeExecutionContext& Context, const CrowdLift::FLeg& Leg) const;

	// It stands where it is (aboard a lift: the lift moves it)
	void Stand(FStateTreeExecutionContext& Context) const;

	// Calls the agent arrived though it isn't within ArrivalRadius (FCrowdAgentFragment::bArrivedInCrowd)
	EStateTreeRunStatus ArriveInCrowd(FStateTreeExecutionContext& Context) const;
};
