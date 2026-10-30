// Fill out your copyright notice in the Description page of Project Settings.

#include "WaypointHandlerSubsystem.h"

#include "BaseWaypoint.h"
#include "SpawnerWaypoint.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntityView.h"
#include "MassNavigationFragments.h"
#include "CrowdAgentFragment.h"

void UWaypointHandlerSubsystem::Initialize(FSubsystemCollectionBase& ) {
	UE_LOG(LogCore, Display, TEXT("Waypoint Handler Initialized"))
}
void UWaypointHandlerSubsystem::Deinitialize() {

}

FString UWaypointHandlerSubsystem::RegisterWaypoint(const UClass* waypointClass, AActor* waypoint, const FString& name) {
	const FString typeKey{ GetTypeKey(waypointClass) };
	auto& map{ waypointStore.FindOrAdd(typeKey) };

	FString finalName{ name };
	if (finalName.IsEmpty() || map.Contains(finalName)) {
		if (!finalName.IsEmpty()) {
			UE_LOG(LogCore, Warning, TEXT("Waypoint name %s is taken, %s gets a new one"), *finalName, *waypoint->GetName());
		}
		// The first free number, not the count: after a deletion the count is a name still in use
		int32 number{};
		do {
			finalName = waypointClass->GetName() + TEXT("_") + FString::FromInt(number++);
		} while (map.Contains(finalName));
	}
	map.Add(finalName, waypoint);

	UE_LOG(LogCore, Display, TEXT("Added waypoint of type: %s, name: %s"), *typeKey, *finalName);
	return finalName;
}

void UWaypointHandlerSubsystem::DeregisterWaypoint(const UClass* waypointClass, AActor* waypoint, const FString& name) {
	TMap<FString, AActor*>* map{ waypointStore.Find(GetTypeKey(waypointClass)) };
	AActor** registered{ map ? map->Find(name) : nullptr };
	if (registered && *registered == waypoint) {
		map->Remove(name);
		UE_LOG(LogCore, Display, TEXT("Removed waypoint of type: %s, name: %s"), *GetTypeKey(waypointClass), *name);
	}
	agentStore.Remove(waypoint);
}

void UWaypointHandlerSubsystem::MovedWaypoint(ABaseWaypoint* waypoint) {
	movedWaypoints.AddUnique(waypoint);
}

void UWaypointHandlerSubsystem::UpdateAgentsOfMovedWaypoints(FMassEntityManager& entityManager) {
	UWorld* world{ GetWorld() };

	for (const TWeakObjectPtr<ABaseWaypoint>& moved : movedWaypoints) {
		ABaseWaypoint* waypoint{ moved.Get() };
		const TArray<FMassEntityHandle>* agentArray{ waypoint ? agentStore.Find(waypoint) : nullptr };
		if (!agentArray) continue;

		for (FMassEntityHandle handle : *agentArray) {

			FMassEntityView entityView{ FMassEntityView::TryMakeView(entityManager, handle) };
			if (!entityView.IsValid()) continue;

			FMassMoveTargetFragment* moveTarget{ entityView.GetFragmentDataPtr<FMassMoveTargetFragment>() };
			FCrowdAgentFragment* crowdFragment{ entityView.GetFragmentDataPtr<FCrowdAgentFragment>() };
			const FTransformFragment* transform{ entityView.GetFragmentDataPtr<FTransformFragment>() };
			if (!moveTarget || !crowdFragment || !transform) continue;

			crowdFragment->Destination = waypoint->GetSettledLocation();
			crowdFragment->bMovingToWaypoint = false;
			// An agent waiting because its target was unreachable tries again now: the new position may be reachable
			crowdFragment->PathRetryTimeLeft = 0.f;

			// Stand where it is: UControllerFloorProcessor then asks for a path to the new position (DistanceToGoal 0 like
			// any standing agent, so if this waypoint is deleted later the agent picks another target instead of standing forever)
			moveTarget->Center = transform->GetTransform().GetLocation();
			moveTarget->DistanceToGoal = 0.f;
			moveTarget->CreateNewAction(EMassMovementAction::Stand, *world);
		}
	}
	movedWaypoints.Reset();
}

void UWaypointHandlerSubsystem::AddAgentToWaypoint(AActor* waypoint, FMassEntityHandle agent) {
	agentStore.FindOrAdd(waypoint).Add(agent);
}

void UWaypointHandlerSubsystem::RemoveAgentFromWaypoint(AActor* waypoint, FMassEntityHandle agent) {
	auto* agentArray = agentStore.Find(waypoint);
	if (agentArray) agentArray->Remove(agent);
}

AActor* UWaypointHandlerSubsystem::ChooseRandomWaypoint(const FControllerEntry& controllerEntry) const {
	if (controllerEntry.Mode == EControllerNameMode::SET) {
		const TArray<AActor*>* waypointSet{ GetWaypointsOfSet(controllerEntry.ActorClass, controllerEntry.Name) };
		return waypointSet && !waypointSet->IsEmpty() ? (*waypointSet)[FMath::RandRange(0, waypointSet->Num() - 1)] : nullptr;
	}
	else {
		return GetWaypointByName(controllerEntry.ActorClass, controllerEntry.Name);
	}
}