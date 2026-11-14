// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "BaseWaypoint.h"
#include "Mass/EntityHandle.h"
#include "QueueWaypoint.generated.h"

UCLASS()
class CROWDSIM_API AQueueWaypoint : public ABaseWaypoint
{
	GENERATED_BODY()

public:
	AQueueWaypoint();

	virtual void Tick(float DeltaTime) override;

	FVector GetQueueLocation(FMassEntityHandle agent);

	TArray<FVector> QueuePosition;
	TQueue<FMassEntityHandle> AgentQueue;
protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};
