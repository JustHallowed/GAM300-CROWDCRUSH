// Fill out your copyright notice in the Description page of Project Settings.


#include "Waypoint.h"

// Sets default values
AWaypoint::AWaypoint()
{
	// Ticks: ABaseWaypoint turns it on to notice when the waypoint is moved
}

// Called when the game starts or when spawned (registers in UWaypointHandlerSubsystem, see ABaseWaypoint)
void AWaypoint::BeginPlay()
{
	Super::BeginPlay();

}



void AWaypoint::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);

}

// Called every frame
void AWaypoint::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

}
