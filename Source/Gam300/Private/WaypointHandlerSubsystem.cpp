// Fill out your copyright notice in the Description page of Project Settings.

#include "WaypointHandlerSubsystem.h"

#include "SpawnerWaypoint.h"
#include "MassEntityView.h"
#include "MassSpawnerSubsystem.h"
#include "MassNavigationFragments.h"
#include "CrowdAgentFragment.h"

void UWaypointHandlerSubsystem::Initialize(FSubsystemCollectionBase& ) {
	UE_LOG(LogCore, Display, TEXT("Waypoint Handler Initialized"))
}
void UWaypointHandlerSubsystem::Deinitialize() {

}

void UWaypointHandlerSubsystem::MovedWaypoint(AActor* waypoint) {
	auto* agentArray = agentStore.Find(waypoint);
	if (agentArray) {
		UWorld* world{ GetWorld() };
		UMassSpawnerSubsystem* spawnerSubsystem{ world->GetSubsystem<UMassSpawnerSubsystem>() };
		FMassEntityManager& entityManager{ spawnerSubsystem->GetEntityManagerChecked() };

		for (FMassEntityHandle handle : *agentArray) {

			FMassEntityView entityView{ FMassEntityView::TryMakeView(entityManager, handle) };
			if (!entityView.IsValid()) continue;

			FMassMoveTargetFragment& moveTarget{ entityView.GetFragmentData<FMassMoveTargetFragment>() };
			FCrowdAgentFragment& crowdFragment{ entityView.GetFragmentData<FCrowdAgentFragment>() };

			crowdFragment.Destination = waypoint->GetActorLocation();
			moveTarget.DistanceToGoal = -1.f;
			moveTarget.CreateNewAction(EMassMovementAction::Stand, *world);
		}
	}
}

void UWaypointHandlerSubsystem::AddAgentToWaypoint(AActor* waypoint, FMassEntityHandle agent) {
	agentStore.FindOrAdd(waypoint).Add(agent);
}

void UWaypointHandlerSubsystem::RemoveAgentFromWaypoint(AActor* waypoint, FMassEntityHandle agent) {
	auto* agentArray = agentStore.Find(waypoint);
	if (agentArray) agentArray->Remove(agent);
}

AActor* UWaypointHandlerSubsystem::ChooseRandomWaypoint(const FControllerEntry& controllerEntry) {
	if (controllerEntry.Mode == EControllerNameMode::SET) {
		auto& waypointSet = GetWaypointsOfSet(controllerEntry.ActorClass, controllerEntry.Name);
		return waypointSet[FMath::RandRange(0, waypointSet.Num() - 1)];
	}
	else {
		return GetWaypointByName(controllerEntry.ActorClass, controllerEntry.Name);
	}
}