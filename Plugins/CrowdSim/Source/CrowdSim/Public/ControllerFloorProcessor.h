// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "BaseControllerProcessor.h"
#include "ControllerFloorProcessor.generated.h"

/**
 * Processes entities carrying FControllerFloorFragment
 */
UCLASS()
class CROWDSIM_API UControllerFloorProcessor : public UBaseControllerProcessor
{
	GENERATED_BODY()
public:
	UControllerFloorProcessor();
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& entityManager) override;

protected:
	virtual void Execute(FMassEntityManager& entityManager, FMassExecutionContext& context) override;

	//virtual void RegisterStationaryAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) override;
	//virtual void UpdateAllAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) override;
	//virtual void DeregisterFinishedAgents(FMassEntityManager&, FMassExecutionContext&, UWorld*, UNavigationSystemV1*) override;
};
