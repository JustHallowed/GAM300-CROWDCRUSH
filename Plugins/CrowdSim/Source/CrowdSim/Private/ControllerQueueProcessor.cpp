// Fill out your copyright notice in the Description page of Project Settings.

#include "ControllerQueueProcessor.h"
#include "ControllerQueueFragment.h"

UControllerQueueProcessor::UControllerQueueProcessor() {
}

void UControllerQueueProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& entityManager) {
	Super::ConfigureQueries(entityManager);

	entityQuery.AddRequirement<FControllerQueueFragment>(EMassFragmentAccess::ReadWrite);
}

void UControllerQueueProcessor::Execute(FMassEntityManager& entityManager, FMassExecutionContext& context) {
	UWorld* world{ context.GetWorld() };
	UNavigationSystemV1* navSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(world) };
	if (!world || !navSys) return;


	RegisterStationaryAgents(entityManager, context, world, navSys);
	UpdateAllAgents(entityManager, context, world, navSys);
	DeregisterFinishedAgents(entityManager, context, world, navSys);
}

void UControllerQueueProcessor::RegisterStationaryAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {
}

void UControllerQueueProcessor::UpdateAllAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {
}

void UControllerQueueProcessor::DeregisterFinishedAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {
}
