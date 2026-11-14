// Fill out your copyright notice in the Description page of Project Settings.

#include "QueueWaypoint.h"

AQueueWaypoint::AQueueWaypoint()
{
	PrimaryActorTick.bCanEverTick = true;
}

// Registers in UWaypointHandlerSubsystem through ABaseWaypoint
void AQueueWaypoint::BeginPlay()
{
	Super::BeginPlay();
}

void AQueueWaypoint::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);
}

void AQueueWaypoint::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
}

FVector AQueueWaypoint::GetQueueLocation(FMassEntityHandle agent) {
	return {};
}
