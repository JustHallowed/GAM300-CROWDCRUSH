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
	RegisterStationaryAgents();
	UpdateAllAgents();
	DeregisterFinishedAgents();
}

void UControllerEndProcessor::RegisterStationaryAgents() {
}

void UControllerEndProcessor::UpdateAllAgents() {
}

void UControllerEndProcessor::DeregisterFinishedAgents() {
}
