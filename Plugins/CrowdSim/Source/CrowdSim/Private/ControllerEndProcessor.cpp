// Fill out your copyright notice in the Description page of Project Settings.

#include "ControllerEndProcessor.h"
#include "ControllerEndFragment.h"

UControllerEndProcessor::UControllerEndProcessor() {
}

void UControllerEndProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& entityManager) {
	Super::ConfigureQueries(entityManager);

	entityQuery.AddRequirement<FControllerEndFragment>(EMassFragmentAccess::ReadWrite);
}

void UControllerEndProcessor::Execute(FMassEntityManager& entityManager, FMassExecutionContext& context) {
	UWorld* world{ context.GetWorld() };
	UNavigationSystemV1* navSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(world) };
	if (!world || !navSys) return;


	RegisterStationaryAgents(entityManager, context, world, navSys);
	UpdateAllAgents(entityManager, context, world, navSys);
	DeregisterFinishedAgents(entityManager, context, world, navSys);
}

void UControllerEndProcessor::RegisterStationaryAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {
	/* intentionally empty */
}

void UControllerEndProcessor::UpdateAllAgents(FMassEntityManager& entityManager, FMassExecutionContext& context, UWorld*, UNavigationSystemV1*) {
	entityQuery.ForEachEntityChunk(context, [](FMassExecutionContext& context) {
		context.Defer().DestroyEntities(context.GetEntities());
		});
}

void UControllerEndProcessor::DeregisterFinishedAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) {
	/* intentionally empty */
}

