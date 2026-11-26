#include "WalkToDestinationTask.h"
#include "BaseControllerProcessor.h"
#include "BaseWaypoint.h"
#include "CrowdAgentFragment.h"
#include "CrowdLaneSettings.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneSubsystem.h"
#include "MassCommonFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "NavigationSystem.h"
#include "StateTreeLinker.h"
#include "WaypointHandlerSubsystem.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeExecutionContext.h"
#include "MassSignalSubsystem.h"

// Where walking agents are declared stuck (Verbose: log LogCrowdStuck Verbose): position and distance from the goal, to find jams
DEFINE_LOG_CATEGORY_STATIC(LogCrowdStuck, Log, All);

bool FWalkToDestinationTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(TransformHandle);
	Linker.LinkExternalData(AgentRadiusHandle);
	Linker.LinkExternalData(AgentHeightHandle);
	Linker.LinkExternalData(MoveTargetHandle);
	Linker.LinkExternalData(MovementParamsHandle);
	Linker.LinkExternalData(CachedPathHandle);
	Linker.LinkExternalData(ShortPathHandle);
	Linker.LinkExternalData(WaypointsHandle);
	Linker.LinkExternalData(SignalsHandle);
	return true;
}

void FWalkToDestinationTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadWrite<FCrowdAgentFragment>();	// bArrivedInCrowd
	Builder.AddReadOnly<FTransformFragment>();
	Builder.AddReadOnly<FAgentRadiusFragment>();
	Builder.AddReadOnly<FAgentHeightFragment>();
	Builder.AddReadOnly<FMassMovementParameters>();
	Builder.AddReadWrite<FMassMoveTargetFragment>();
	Builder.AddReadWrite<FMassNavMeshCachedPathFragment>();
	Builder.AddReadWrite<FMassNavMeshShortPathFragment>();
	Builder.AddReadWrite<UMassSignalSubsystem>();
	// Read for re-plans (GetNavVersion); route planning reads zones and writes lane claims (RequestPath). Both are
	// game-thread subsystems, so declaring them keeps ST_Crowd's processor on the game thread. Declarations are compiled
	// into the StateTree asset: recompile and save ST_Crowd after changing them
	Builder.AddReadOnly<UWaypointHandlerSubsystem>();
	Builder.AddReadWrite<UCrowdZoneSubsystem>();
}

bool FWalkToDestinationTask::IsAtDestination(FStateTreeExecutionContext& Context) const {
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	if (!Crowd.TargetWaypoint.IsValid()) return false;

	ABaseWaypoint* TargetWaypoint{ Cast<ABaseWaypoint>(Crowd.TargetWaypoint.Get()) };
	return TargetWaypoint && (Crowd.bArrivedInCrowd || TargetWaypoint->IsWithin(Context.GetExternalData(TransformHandle).GetTransform().GetLocation(), Crowd.Destination));
}

FCrowdRoutePreference FWalkToDestinationTask::MakeRoutePreference(FStateTreeExecutionContext& Context) const {
	return FCrowdRoutePreference::FromAgent(Context.GetExternalData(CrowdHandle), GetWalkSpeed(Context), UCrowdLaneSettings::Get());
}

bool FWalkToDestinationTask::RequestPath(FStateTreeExecutionContext& Context) const {
	UWorld* World{ Context.GetWorld() };
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	if (!World || !NavSys) return false;

	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	// Remember what this attempt was for even if it fails: Tick only tries again once one of them changes
	Data.PathDestination = Crowd.Destination;
	Data.PathNavVersion = Context.GetExternalData(WaypointsHandle).GetNavVersion();

	FMassMoveTargetFragment& MoveTarget{ Context.GetExternalData(MoveTargetHandle) };
	const float Speed{ GetWalkSpeed(Context) };

	// How it goes through lane zones, from its personality (Defiance: whether it goes against a zone's flow; Pace and
	// Patience: whether it walks on belts or stands)
	const FCrowdLanePreference LanePreference{ FCrowdLanePreference::FromPersonality(Crowd.Personality, UCrowdLaneSettings::Get().Flow,
		UCrowdLaneSettings::Get().Belts) };
	const FMassEntityHandle Entity{ static_cast<FMassStateTreeExecutionContext&>(Context).GetEntity() };

	// Smart pathing: its path is the one that costs it least (CrowdRoutePreference.h), found by its own path search
	const FCrowdRoutePreference RoutePreference{ MakeRoutePreference(Context) };

	return UBaseControllerProcessor::RequestPath(*World, *NavSys,
		Context.GetExternalData(TransformHandle).GetTransform().GetLocation(), Crowd.Destination,
		Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(AgentHeightHandle).Height, Speed,
		Context.GetExternalData(CachedPathHandle), Context.GetExternalData(ShortPathHandle), MoveTarget, LanePreference, Entity, true,
		&RoutePreference);
}

void FWalkToDestinationTask::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const {
	// Failed: it's still trying to get there (no Linger or Wander until it does); arrived: free to again
	if (Transition.CurrentRunStatus == EStateTreeRunStatus::Failed) Context.GetExternalData(CrowdHandle).bLastWalkFailed = true;
	else if (Transition.CurrentRunStatus == EStateTreeRunStatus::Succeeded) Context.GetExternalData(CrowdHandle).bLastWalkFailed = false;
	if (UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(Context.GetWorld()) }) {
		const FMassEntityHandle Entity{ static_cast<FMassStateTreeExecutionContext&>(Context).GetEntity() };
		// Handing over to Queue (left still running, queued at a gate on its route): its claims and its place in the queue
		// stay, the queue is part of its route (releasing them took it out of the queue, and Queue straight back to Walk,
		// every frame). Ended any other way, it lets them go
		const bool bToQueue{ Transition.CurrentRunStatus == EStateTreeRunStatus::Running && Zones->IsQueued(Entity) };
		if (!bToQueue) Zones->ReleaseLanes(Entity);
		// Arrived: it waits for no zone any more (failed, it still does: it's in Retry or on its way to its waiting spot)
		if (Transition.CurrentRunStatus == EStateTreeRunStatus::Succeeded) Zones->StopWaiting(Entity);
	}
}

EWalkProgress FWalkToDestinationTask::DecideProgress(float MovedSinceLastCheck, bool bWithinCrowdArrivalRadius, int32& InOutStuckChecks,
	int32 ChecksNeeded) {
	if (MovedSinceLastCheck >= MinProgress) {
		InOutStuckChecks = 0;
		return EWalkProgress::KeepWalking;
	}
	++InOutStuckChecks;
	// Near the waypoint at once: calling it arrived is harmless, and the agents behind it get the space sooner
	if (bWithinCrowdArrivalRadius) return EWalkProgress::ArrivedInCrowd;
	return InOutStuckChecks >= ChecksNeeded ? EWalkProgress::Stuck : EWalkProgress::KeepWalking;
}

void FWalkToDestinationTask::StartProgressCheck(FStateTreeExecutionContext& Context, bool bNewPath) const {
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	if (bNewPath) Data.StuckChecks = 0;
	Data.ProgressLocation = Context.GetExternalData(TransformHandle).GetTransform().GetLocation();
	Data.NextProgressCheckTime = Context.GetWorld()->GetTimeSeconds() + ProgressCheckInterval;

	// The tree only ticks when signalled: make sure it does when the check is due, even if nothing else happens
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	Context.GetExternalData(SignalsHandle).DelaySignalEntityDeferred(MassContext.GetMassEntityExecutionContext(),
		UE::Mass::Signals::StateTreeActivate, MassContext.GetEntity(), ProgressCheckInterval);
}

EStateTreeRunStatus FWalkToDestinationTask::ArriveInCrowd(FStateTreeExecutionContext& Context) const {
	Context.GetExternalData(CrowdHandle).bArrivedInCrowd = true;
	return EStateTreeRunStatus::Succeeded;
}

float FWalkToDestinationTask::GetWalkSpeed(FStateTreeExecutionContext& Context) const {
	// Its own speed, not its move target's: that is 0 while it stands on a belt, and a queue's step-up speed after Queue At
	// Gate, and RequestPath sets the path's speed from this
	const FMassMovementParameters& Movement{ Context.GetExternalData(MovementParamsHandle) };
	return Context.GetExternalData(CrowdHandle).Personality.GetWalkSpeed(Movement.DefaultDesiredSpeed, Movement.MaxSpeed);
}

EStateTreeRunStatus FWalkToDestinationTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	if (!Context.GetExternalData(CrowdHandle).TargetWaypoint.IsValid()) return EStateTreeRunStatus::Failed;
	if (IsAtDestination(Context)) return EStateTreeRunStatus::Succeeded;
	return PlanOrWait(Context);
}

EStateTreeRunStatus FWalkToDestinationTask::PlanOrWait(FStateTreeExecutionContext& Context) const {
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	const double Now{ Context.GetWorld()->GetTimeSeconds() };
	// Refused a moment ago: the rest of that pause first (signalled when it's over)
	if (Now < Crowd.NextRouteAttempt) {
		if (!Data.bWaitingToPlan) {
			Data.bWaitingToPlan = true;
			const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
			Context.GetExternalData(SignalsHandle).DelaySignalEntityDeferred(MassContext.GetMassEntityExecutionContext(),
				UE::Mass::Signals::StateTreeActivate, MassContext.GetEntity(), float(Crowd.NextRouteAttempt - Now));
		}
		return EStateTreeRunStatus::Running;
	}
	Data.bWaitingToPlan = false;
	if (!RequestPath(Context)) {
		// No route now (no path, a zone closed to it): still trying to get there, not before a pause
		Crowd.bLastWalkFailed = true;
		Crowd.NextRouteAttempt = Now + CrowdTuning::ByTrait(UCrowdLaneSettings::Get().Waiting.RouteRetryByPatience, Crowd.Personality.Patience);
		return EStateTreeRunStatus::Failed;
	}
	StartProgressCheck(Context, /*bNewPath*/ true);
	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FWalkToDestinationTask::Tick(FStateTreeExecutionContext& Context, const float) const {
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };

	// The waypoint was deleted: give up, the state tree claims the step's target again
	if (!Crowd.TargetWaypoint.IsValid()) return EStateTreeRunStatus::Failed;
	ABaseWaypoint* TargetWaypoint{ Cast<ABaseWaypoint>(Crowd.TargetWaypoint.Get()) };
	if (!TargetWaypoint) return EStateTreeRunStatus::Failed;

	// Waiting out a refused route's pause: plan once it's over
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	if (Data.bWaitingToPlan) {
		if (IsAtDestination(Context)) return EStateTreeRunStatus::Succeeded;
		return PlanOrWait(Context);
	}

	// The waypoint moved, the navmesh changed, or a zone on its route turned since the path was found: find a new one from
	// here
	UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(Context.GetWorld()) };
	const bool bZoneTurned{ Zones && Zones->TakeReplan(static_cast<FMassStateTreeExecutionContext&>(Context).GetEntity()) };
	if (bZoneTurned || !Crowd.Destination.Equals(Data.PathDestination, 1.f)
		|| Data.PathNavVersion != Context.GetExternalData(WaypointsHandle).GetNavVersion()) {
		if (IsAtDestination(Context)) return EStateTreeRunStatus::Succeeded;
		return PlanOrWait(Context);
	}

	// Barely moving (agents in the way, or pinned against a wall). Close to the waypoint it's as far as the crowd lets it
	// go: arrived. Further away and for a few checks in a row, fail: Retry waits, then it finds a new path. Queuing for a
	// full zone with a Max inside (a gantry taken) isn't stuck: it's waiting its turn
	const FMassEntityHandle Agent{ static_cast<FMassStateTreeExecutionContext&>(Context).GetEntity() };
	if (Context.GetWorld()->GetTimeSeconds() >= Data.NextProgressCheckTime) {
		// Waiting to get on an escalator: the belt keeps taking people, so it's given longer before it counts as stuck (a
		// real jam at the mouth still is, in the end)
		const bool bWaitingForBelt{ Zones && Zones->IsWaitingForBelt(Agent, Location) };
		if (!bWaitingForBelt && Zones && Zones->IsQueuedAtGate(Agent, Location, Crowd.Personality.Patience)) {
			// Waiting its turn: its stuck count starts afresh once it walks on
			Data.StuckChecks = 0;
			// Another gantry it gets through sooner, by more than its patience lets it ignore: it goes there (still walking up to
			// a full queue; once in one, Queue At Gate looks)
			if (Zones->ChooseOtherGate(Agent, Location, Crowd.Personality.Patience, GetWalkSpeed(Context), Crowd.Personality.GetBlockedZones())) return PlanOrWait(Context);
		}
		// (The look's own check is repeated inside; asking first is so the route preference isn't built for every walking agent every second)
		else if (!bWaitingForBelt && Zones && Zones->IsReconsiderLookDue(Agent, Context.GetWorld()->GetTimeSeconds())
			&& Zones->ShouldReconsiderRoute(Agent, Location, MakeRoutePreference(Context), Crowd.Personality.Patience, Context.GetWorld()->GetTimeSeconds())) {
			// The queue it is heading for has grown since it chose: another way may cost it less now
			return PlanOrWait(Context);
		}
		else {
			switch (DecideProgress(float(FVector::Dist2D(Location, Data.ProgressLocation)),
				Crowd.bArrivedInCrowd || TargetWaypoint->IsWithinCrowdArrival(Location, Crowd.Destination), Data.StuckChecks,
				bWaitingForBelt ? UCrowdLaneSettings::Get().Belts.BeltQueueStuckChecks : StuckChecksNeeded)) {
				case EWalkProgress::ArrivedInCrowd: return ArriveInCrowd(Context);
				case EWalkProgress::Stuck:
					// Its next routes avoid the jam it's in (a zone, its lane), so it doesn't plan straight back into it
					if (Zones) Zones->ReportStuck(Agent, Location);
					UE_LOG(LogCrowdStuck, Verbose, TEXT("Agent stuck at %s, %.0f cm from its goal %s"), *Location.ToCompactString(), FVector::Dist2D(Location, Crowd.Destination), *Crowd.Destination.ToCompactString());
					return EStateTreeRunStatus::Failed;
				case EWalkProgress::KeepWalking: break;
			}
		}
		StartProgressCheck(Context, /*bNewPath*/ false);
	}

	FMassNavMeshShortPathFragment& ShortPath{ Context.GetExternalData(ShortPathHandle) };
	if (!ShortPath.IsDone()) return EStateTreeRunStatus::Running;

	// Done with this stretch of a long path: request the next one
	if (ShortPath.bPartialResult) {
		UBaseControllerProcessor::ContinuePath(Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(CachedPathHandle), ShortPath);
		return EStateTreeRunStatus::Running;
	}

	// End of the path. Pushed off the spot by the crowd but close: arrived. Somewhere else (a partial path towards an
	// unreachable spot): fail so the state tree waits before trying again
	if (IsAtDestination(Context)) return EStateTreeRunStatus::Succeeded;
	if(TargetWaypoint->IsWithinCrowdArrival(Location, Crowd.Destination)) return ArriveInCrowd(Context);
	return EStateTreeRunStatus::Failed;
}
