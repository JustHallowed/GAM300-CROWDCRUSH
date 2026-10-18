// Fill out your copyright notice in the Description page of Project Settings.


#include "SpawnerWaypoint.h"
#include "WaypointHandlerSubsystem.h"

// Sets default values
ASpawnerWaypoint::ASpawnerWaypoint()
{
 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = true;

}

// Called when the game starts or when spawned
void ASpawnerWaypoint::BeginPlay()
{
	Super::BeginPlay();
	UWorld* world = GetWorld();

	name = world->GetSubsystem<UWaypointHandlerSubsystem>()->RegisterWaypoint<ASpawnerWaypoint>(this, TEXT(""));

}



void ASpawnerWaypoint::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);
	UWorld* world = GetWorld();

	world->GetSubsystem<UWaypointHandlerSubsystem>()->DeregisterWaypoint<ASpawnerWaypoint>(name);

}

// Called every frame
void ASpawnerWaypoint::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (internalTimer <= currentSpawnDelay) {
		// do nothing
	}
	else {
		// maybe give it offset
		SpawnAgent();

		if (spawnDelayVariance) {
			internalTimer = internalTimer - currentSpawnDelay; // + randomly generated value from spawnDelayVariance
		}
		else {
			internalTimer = internalTimer - currentSpawnDelay;
		}
	}


	internalTimer += DeltaTime;
}

void ASpawnerWaypoint::SpawnAgent()
{

}