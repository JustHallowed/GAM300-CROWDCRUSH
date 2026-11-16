// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "BaseWaypoint.h"
#include "Mass/EntityHandle.h"
#include "Containers/Deque.h"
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
	TDeque<FMassEntityHandle> AgentQueue;

	UPROPERTY(EditAnywhere, Category = "Waypoint Config")
	float QueueDistance{ 0.5f };

	UPROPERTY(EditAnywhere, Category = "Waypoint Config")
	float QueueSpeed{ 5.f };

	UPROPERTY()
	float QueueCooldown{ 0.f };

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};
