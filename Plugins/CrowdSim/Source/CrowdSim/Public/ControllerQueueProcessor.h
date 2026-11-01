// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "BaseControllerProcessor.h"
#include "ControllerQueueProcessor.generated.h"

/**
 * Processes entities carrying FControllerQueueFragment
 */
UCLASS()
class CROWDSIM_API UControllerQueueProcessor : public UBaseControllerProcessor
{
	GENERATED_BODY()
public:
	UControllerQueueProcessor();
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& entityManager) override;

protected:
	virtual void Execute(FMassEntityManager& entityManager, FMassExecutionContext& context) override;

	virtual void RegisterStationaryAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) override;
	virtual void UpdateAllAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) override;
	virtual void DeregisterFinishedAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) override;
};
