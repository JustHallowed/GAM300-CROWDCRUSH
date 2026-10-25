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
	RegisterStationaryAgents();
	UpdateAllAgents();
	DeregisterFinishedAgents();
}

void UControllerQueueProcessor::RegisterStationaryAgents() {
}

void UControllerQueueProcessor::UpdateAllAgents() {
}

void UControllerQueueProcessor::DeregisterFinishedAgents() {
}
