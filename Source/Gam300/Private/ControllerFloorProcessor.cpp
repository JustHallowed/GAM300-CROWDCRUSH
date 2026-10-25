// Fill out your copyright notice in the Description page of Project Settings.

#include "ControllerFloorProcessor.h"
#include "ControllerFloorFragment.h"

UControllerFloorProcessor::UControllerFloorProcessor() {
}

void UControllerFloorProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& entityManager) {
	Super::ConfigureQueries(entityManager);

	entityQuery.AddRequirement<FControllerFloorFragment>(EMassFragmentAccess::ReadWrite);
}

void UControllerFloorProcessor::Execute(FMassEntityManager& entityManager, FMassExecutionContext& context) {
	RegisterStationaryAgents();
	UpdateAllAgents();
	DeregisterFinishedAgents();
}

void UControllerFloorProcessor::RegisterStationaryAgents() {
}

void UControllerFloorProcessor::UpdateAllAgents() {
}

void UControllerFloorProcessor::DeregisterFinishedAgents() {
}
