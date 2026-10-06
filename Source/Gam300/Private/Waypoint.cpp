// Fill out your copyright notice in the Description page of Project Settings.


#include "Waypoint.h"
#include "WaypointHandlerSubsystem.h"

// Sets default values
AWaypoint::AWaypoint()
{
 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = false;

}

// Called when the game starts or when spawned
void AWaypoint::BeginPlay()
{
	Super::BeginPlay();
	UWorld* world = GetWorld();

	name = world->GetSubsystem<UWaypointHandlerSubsystem>()->RegisterWaypoint<AWaypoint>(GetActorLocation(), TEXT(""));
	
}



void AWaypoint::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);
	UWorld* world = GetWorld();

	world->GetSubsystem<UWaypointHandlerSubsystem>()->DeregisterWaypoint<AWaypoint>(name);

}

// Called every frame
void AWaypoint::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

}

