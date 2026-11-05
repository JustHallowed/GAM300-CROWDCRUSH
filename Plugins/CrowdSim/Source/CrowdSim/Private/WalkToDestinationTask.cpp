#include "WalkToDestinationTask.h"
#include "BaseControllerProcessor.h"
#include "BaseWaypoint.h"
#include "CrowdAgentFragment.h"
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

bool FWalkToDestinationTask::RequestPath(FStateTreeExecutionContext& Context) const {
	UWorld* World{ Context.GetWorld() };
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	if (!World || !NavSys) return false;

	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	// Remember what this attempt was for even if it fails: Tick only tries again once one of them changes
	Data.PathDestination = Crowd.Destination;
	Data.PathNavVersion = Context.GetExternalData(WaypointsHandle).GetNavVersion();

	// The speed Set Walk Speed put on the move target (the movement default if nothing did)
	FMassMoveTargetFragment& MoveTarget{ Context.GetExternalData(MoveTargetHandle) };
	const FMassMovementParameters& Movement{ Context.GetExternalData(MovementParamsHandle) };
	const float Speed{ MoveTarget.DesiredSpeed.Get() > 0.f ? MoveTarget.DesiredSpeed.Get() : Movement.DefaultDesiredSpeed };

	// How it picks a corridor lane: the same for everyone for now (phase 4 of hybrid navigation sets it from Crowd.Personality)
	const FCrowdLanePreference LanePreference;
	const FMassEntityHandle Entity{ static_cast<FMassStateTreeExecutionContext&>(Context).GetEntity() };

	return UBaseControllerProcessor::RequestPath(*World, *NavSys,
		Context.GetExternalData(TransformHandle).GetTransform().GetLocation(), Crowd.Destination,
		Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(AgentHeightHandle).Height, Speed,
		Context.GetExternalData(CachedPathHandle), Context.GetExternalData(ShortPathHandle), MoveTarget, LanePreference, Entity);
}

void FWalkToDestinationTask::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const {
	if (UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(Context.GetWorld()) }) {
		Zones->ReleaseLanes(static_cast<FMassStateTreeExecutionContext&>(Context).GetEntity());
	}
}

EWalkProgress FWalkToDestinationTask::DecideProgress(float MovedSinceLastCheck, bool bWithinCrowdArrivalRadius, int32& InOutStuckChecks) {
	if (MovedSinceLastCheck >= MinProgress) {
		InOutStuckChecks = 0;
		return EWalkProgress::KeepWalking;
	}
	++InOutStuckChecks;
	// Near the waypoint at once: calling it arrived is harmless, and the agents behind it get the space sooner
	if (bWithinCrowdArrivalRadius) return EWalkProgress::ArrivedInCrowd;
	return InOutStuckChecks >= StuckChecksNeeded ? EWalkProgress::Stuck : EWalkProgress::KeepWalking;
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

EStateTreeRunStatus FWalkToDestinationTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	if (!Context.GetExternalData(CrowdHandle).TargetWaypoint.IsValid()) return EStateTreeRunStatus::Failed;
	if (IsAtDestination(Context)) return EStateTreeRunStatus::Succeeded;
	if (!RequestPath(Context)) return EStateTreeRunStatus::Failed;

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

	// The waypoint moved or the navmesh changed since the path was found: find a new one from here
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	if (!Crowd.Destination.Equals(Data.PathDestination, 1.f)
		|| Data.PathNavVersion != Context.GetExternalData(WaypointsHandle).GetNavVersion()) {
		if (IsAtDestination(Context)) return EStateTreeRunStatus::Succeeded;
		if (!RequestPath(Context)) return EStateTreeRunStatus::Failed;
		StartProgressCheck(Context, /*bNewPath*/ true);
		return EStateTreeRunStatus::Running;
	}

	// Barely moving (agents in the way, or pinned against a wall). Close to the waypoint it's as far as the crowd lets it
	// go: arrived. Further away and for a few checks in a row, fail: Retry waits, then it finds a new path
	if (Context.GetWorld()->GetTimeSeconds() >= Data.NextProgressCheckTime) {
		switch (DecideProgress(float(FVector::Dist2D(Location, Data.ProgressLocation)),
			Crowd.bArrivedInCrowd || TargetWaypoint->IsWithinCrowdArrival(Location, Crowd.Destination), Data.StuckChecks)) {
			case EWalkProgress::ArrivedInCrowd: return ArriveInCrowd(Context);
			case EWalkProgress::Stuck: return EStateTreeRunStatus::Failed;
			case EWalkProgress::KeepWalking: break;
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
