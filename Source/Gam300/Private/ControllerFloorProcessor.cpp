// Fill out your copyright notice in the Description page of Project Settings.

#include "ControllerFloorProcessor.h"
#include "WaypointHandlerSubsystem.h"
#include "ControllerStorageFragment.h"
#include "ControllerIndexFragment.h"
#include "ControllerFloorFragment.h"

UControllerFloorProcessor::UControllerFloorProcessor() {
}

void UControllerFloorProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& entityManager) {
	Super::ConfigureQueries(entityManager);

	entityQuery.AddRequirement<FControllerFloorFragment>(EMassFragmentAccess::ReadWrite);
}

void UControllerFloorProcessor::Execute(FMassEntityManager& entityManager, FMassExecutionContext& context) {
	UWorld* world{ context.GetWorld() };
	UNavigationSystemV1* navSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(world) };
	if (!world || !navSys) return;


	RegisterStationaryAgents(entityManager, context, world, navSys);
	UpdateAllAgents(entityManager, context, world, navSys);
	DeregisterFinishedAgents(entityManager, context, world, navSys);
}

void UControllerFloorProcessor::RegisterStationaryAgents(FMassEntityManager& entityManager, FMassExecutionContext& context, UWorld* world, UNavigationSystemV1* navSys) {

	UWaypointHandlerSubsystem* waypoint = GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>();
	entityQuery.ForEachEntityChunk(context, [&](FMassExecutionContext& context) {

		auto moveTargets{ context.GetMutableFragmentView<FMassMoveTargetFragment>() };
		auto controllerIndex{ context.GetMutableFragmentView<FControllerIndexFragment>() };
		auto controllerStorage{ context.GetConstSharedFragment<FControllerStorageFragment>() };
		auto entityHandles{ context.GetEntities() };
		int32 numEntities{ context.GetNumEntities() };

		for (int32 i{}; i < numEntities; ++i) {
			FMassMoveTargetFragment& moveFrag = moveTargets[i];

			if (moveFrag.GetCurrentAction() == EMassMovementAction::Stand) {
				if (moveFrag.DistanceToGoal == 0.f) {
					AActor* destination = waypoint->ChooseRandomWaypoint(controllerStorage.ControllerList[controllerIndex[i].Index]);
					waypoint->AddAgentToWaypoint(destination, entityHandles[i]);
				}
			} 
		}
		});
}

void UControllerFloorProcessor::UpdateAllAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {
}

void UControllerFloorProcessor::DeregisterFinishedAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {
}
