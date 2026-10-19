// Fill out your copyright notice in the Description page of Project Settings.


#include "SpawnerWaypoint.h"
#include "MassEntitySubsystem.h"
#include "MassEntityManager.h"
#include "MassEntityView.h"
#include "MassSpawnerSubsystem.h"
#include "MassRepresentationFragments.h"
#include "MassActorSubsystem.h"
#include "MassNavigationFragments.h"
#include "NavigationSystem.h"
#include "ControllerStorageFragment.h"
#include "WaypointHandlerSubsystem.h"

// Sets default values
ASpawnerWaypoint::ASpawnerWaypoint()
{
 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = true;
	USceneComponent* root{ CreateDefaultSubobject<USceneComponent>(TEXT("Root")) };
	SetRootComponent(root);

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
	UWorld* world{ GetWorld() };

	UMassSpawnerSubsystem* spawnerSubsystem{ world->GetSubsystem<UMassSpawnerSubsystem>() };

	if (!spawnerSubsystem) return;

	if (!entityConfig) return;

	const FMassEntityTemplate& entityTemplate{ entityConfig->GetOrCreateEntityTemplate(*world) };

	TArray<FMassEntityHandle> entities;

	spawnerSubsystem->SpawnEntities(entityTemplate, batchCount, entities);

	FMassEntityManager& entityManager{ spawnerSubsystem->GetEntityManagerChecked() };
	entityManager.AddElementToEntities(entities, FControllerStorageFragment::StaticStruct());

	UNavigationSystemV1* navSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(world) };

	for (int32 i{}; i < entities.Num(); ++i) {
		FMassEntityView entityView{ FMassEntityView::TryMakeView(entityManager, entities[i]) };
		if (!entityView.IsValid()) continue;

		FTransformFragment& transform{ entityView.GetFragmentData<FTransformFragment>() };
		transform.GetMutableTransform().SetLocation(GetActorLocation());
	}
}