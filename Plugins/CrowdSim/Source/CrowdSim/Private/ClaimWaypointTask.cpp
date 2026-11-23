#include "ClaimWaypointTask.h"
#include "BaseWaypoint.h"
#include "ControllerIndexFragment.h"
#include "ControllerStorageFragment.h"
#include "CrowdAgentFragment.h"
#include "CrowdDestinationChoice.h"
#include "CrowdLaneSettings.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneSubsystem.h"
#include "MassCommonFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "NavigationSystem.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeExecutionContext.h"
#include "StateTreeLinker.h"
#include "WaypointHandlerSubsystem.h"

bool FClaimWaypointTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(StorageHandle);
	Linker.LinkExternalData(IndexHandle);
	Linker.LinkExternalData(WaypointsHandle);
	Linker.LinkExternalData(TransformHandle);
	Linker.LinkExternalData(AgentRadiusHandle);
	Linker.LinkExternalData(AgentHeightHandle);
	Linker.LinkExternalData(MovementParamsHandle);
	return true;
}

EStateTreeRunStatus FClaimWaypointTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	// Running, not Succeeded, while the agent has a waypoint: this task sits on the Step state, and finishing it would
	// complete Step (and its child states) before the agent has walked anywhere
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	if (Crowd.TargetWaypoint.IsValid()) return EStateTreeRunStatus::Running;

	const FControllerStorageFragment* Storage{ Context.GetExternalDataPtr(StorageHandle) };
	const FControllerIndexFragment* Index{ Context.GetExternalDataPtr(IndexHandle) };
	if (!Storage || !Index || !Storage->ControllerList.IsValidIndex(Index->Index)) return EStateTreeRunStatus::Failed;

	// The step's target doesn't exist (deleted, or not placed yet): fail, the state tree waits and looks again.
	// Only ABaseWaypoints register, so every target is one
	UWaypointHandlerSubsystem& Waypoints{ Context.GetExternalData(WaypointsHandle) };
	// Drawn from the agent's own stream, so a replay's Run from Here picks the same again (FCrowdAgentFragment::Random)
	const FControllerEntry& Entry{ Storage->ControllerList[Index->Index] };
	// A SET: the member that costs this agent least to get to (a few of the nearest, by its own path search), one of those that cost
	// about the same at random; anything else, or if none can be weighed, any member at random as before
	AActor* Chosen{};
	if (Entry.Mode == EControllerNameMode::SET) {
		const TArray<AActor*>* Members{ Waypoints.GetWaypointsOfSet(Entry.ActorClass, Entry.Name) };
		UWorld* World{ Context.GetWorld() };
		UNavigationSystemV1* NavSys{ World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr };
		if (Members && NavSys) {
			const FMassMovementParameters& Movement{ Context.GetExternalData(MovementParamsHandle) };
			const float Speed{ Crowd.Personality.GetWalkSpeed(Movement.DefaultDesiredSpeed, Movement.MaxSpeed) };
			Chosen = CrowdDestinationChoice::ChooseWaypoint(*World, *NavSys, *Members, Context.GetExternalData(TransformHandle).GetTransform().GetLocation(),
				Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(AgentHeightHandle).Height,
				static_cast<FMassStateTreeExecutionContext&>(Context).GetEntity(), FCrowdRoutePreference::FromAgent(Crowd, Speed, UCrowdLaneSettings::Get()),
				UCrowdLaneSettings::Get().RouteChoice, Crowd.Random);
		}
	}
	if (!Chosen) Chosen = Waypoints.ChooseRandomWaypoint(Entry, Crowd.Random);
	ABaseWaypoint* Waypoint{ Cast<ABaseWaypoint>(Chosen) };
	if (!Waypoint) return EStateTreeRunStatus::Failed;

	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	Crowd.TargetWaypoint = Waypoint;
	Crowd.bArrivedInCrowd = false;
	// Where it settled, not where it is mid-drag (UWaypointHandlerSubsystem updates the agents once it's let go), on the navmesh
	Crowd.Destination = Waypoints.GetWalkDestination(*Waypoint, Crowd.Random);
	Crowd.MarkDecisionPoint();
	Waypoints.AddAgentToWaypoint(Waypoint, MassContext.GetEntity());

	return EStateTreeRunStatus::Running;
}

void FClaimWaypointTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadWrite<FCrowdAgentFragment>();
	Builder.AddReadOnly<FControllerIndexFragment>();
	Builder.AddReadOnly<FControllerStorageFragment>();
	// Weighing the members of a SET plans paths against the zones' costs and the agent's own movement (as Walk To Destination does)
	// and reads the waypoint sets. Declarations are compiled into the StateTree asset: recompile and save ST_Crowd after changing them
	Builder.AddReadOnly<FTransformFragment>();
	Builder.AddReadOnly<FAgentRadiusFragment>();
	Builder.AddReadOnly<FAgentHeightFragment>();
	Builder.AddReadOnly<FMassMovementParameters>();
	Builder.AddReadOnly<UWaypointHandlerSubsystem>();
	Builder.AddReadWrite<UCrowdZoneSubsystem>();
}
