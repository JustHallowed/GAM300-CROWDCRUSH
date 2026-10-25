// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "BaseControllerProcessor.h"
#include "ControllerQueueProcessor.generated.h"

/**
 * Processes entities carrying FControllerQueueFragment
 */
UCLASS()
class GAM300_API UControllerQueueProcessor : public UBaseControllerProcessor
{
	GENERATED_BODY()
public:
	UControllerQueueProcessor();
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& entityManager) override;

protected:
	virtual void Execute(FMassEntityManager& entityManager, FMassExecutionContext& context) override;

	virtual void RegisterStationaryAgents() override;
	virtual void UpdateAllAgents() override;
	virtual void DeregisterFinishedAgents() override;
};
