// Fill out your copyright notice in the Description page of Project Settings.

#include "ControllerLoopProcessor.h"
#include "ControllerLoopFragment.h"

UControllerLoopProcessor::UControllerLoopProcessor() {
}

void UControllerLoopProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& entityManager) {
	Super::ConfigureQueries(entityManager);

	entityQuery.AddRequirement<FControllerLoopFragment>(EMassFragmentAccess::ReadWrite);
}

void UControllerLoopProcessor::Execute(FMassEntityManager& entityManager, FMassExecutionContext& context) {
	UWorld* world{ context.GetWorld() };
	UNavigationSystemV1* navSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(world) };
	if (!world || !navSys) return;


	RegisterStationaryAgents(entityManager, context, world, navSys);
	UpdateAllAgents(entityManager, context, world, navSys);
	DeregisterFinishedAgents(entityManager, context, world, navSys);
}

void UControllerLoopProcessor::RegisterStationaryAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {
	/*Intentionally empty*/
}

void UControllerLoopProcessor::UpdateAllAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {
}

void UControllerLoopProcessor::DeregisterFinishedAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {
	/*Intentionally empty*/
}
