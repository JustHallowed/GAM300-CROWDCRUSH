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
	RegisterStationaryAgents();
	UpdateAllAgents();
	DeregisterFinishedAgents();
}

void UControllerLoopProcessor::RegisterStationaryAgents() {
}

void UControllerLoopProcessor::UpdateAllAgents() {
}

void UControllerLoopProcessor::DeregisterFinishedAgents() {
}
