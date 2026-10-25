// Fill out your copyright notice in the Description page of Project Settings.


#include "MassEntityView.h"
#include "MassSpawnerSubsystem.h"
#include "MassNavigationFragments.h"
#include "WaypointHandlerSubsystem.h"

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

			moveTarget.Center = waypoint->GetActorLocation();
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