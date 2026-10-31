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
#include "ControllerIndexFragment.h"
#include "CrowdAgentFragment.h"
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
		
		SpawnAgent();

		if (spawnDelayVariance) {
			internalTimer = internalTimer - currentSpawnDelay;
			currentSpawnDelay = spawnDelay + FMath::RandRange(-spawnDelayVariance, spawnDelayVariance);
		}
		else {
			internalTimer = internalTimer - currentSpawnDelay;
			currentSpawnDelay = spawnDelay;
		}
	}

	// if the spawn delay variable has been changed
	if (oldSpawnDelay != spawnDelay) {
		currentSpawnDelay = std::max(oldSpawnDelay - currentSpawnDelay + spawnDelay, internalTimer);
		oldSpawnDelay = spawnDelay;
	}


	internalTimer += DeltaTime;
}

void ASpawnerWaypoint::SpawnAgent()
{
	UWorld* world{ GetWorld() };

	UMassSpawnerSubsystem* spawnerSubsystem{ world->GetSubsystem<UMassSpawnerSubsystem>() };

	if (!spawnerSubsystem) return;

	if (!entityConfig) return;

	if (controllers.IsEmpty() || !controllers[0].Fragment.IsValid()) return;  // shouldnt be needed by right

	const FMassEntityTemplate& entityTemplate{ entityConfig->GetOrCreateEntityTemplate(*world) };

	TArray<FMassEntityHandle> entities;

	spawnerSubsystem->SpawnEntities(entityTemplate, batchCount, entities);

	FMassEntityManager& entityManager{ spawnerSubsystem->GetEntityManagerChecked() };

	// Add the first controller into the entity
	entityManager.BatchAddElementToEntities(entities, controllers[0].Fragment.GetScriptStruct());
	entityManager.BatchAddElementToEntities(entities, FControllerIndexFragment::StaticStruct());

	FControllerStorageFragment controllerStorage; controllerStorage.ControllerList = controllers;
	FConstSharedStruct shared{ entityManager.GetOrCreateConstSharedFragment(controllerStorage) };
	for (FMassEntityHandle handle : entities) {
		entityManager.AddConstSharedFragmentToEntity(handle, shared);
	}

	float halfwid = spawnWidth * 50.f;
	float halflen = spawnLength * 50.f;
	
	for (FMassEntityHandle handle : entities) {
		FMassEntityView entityView{ FMassEntityView::TryMakeView(entityManager, handle) };
		if (!entityView.IsValid()) continue;

		FTransformFragment& transform{ entityView.GetFragmentData<FTransformFragment>() };
		FMassMoveTargetFragment& moveTarget{ entityView.GetFragmentData<FMassMoveTargetFragment>() };

		// Randomly setting spawnpoint based on spawn radius
		FVector disp = { FMath::RandRange(-halflen,halflen), FMath::RandRange(-halfwid, halfwid), 0 };

		transform.GetMutableTransform().SetLocation(GetActorLocation() + disp);

		// Be stationary on spawn
		moveTarget.Center = GetActorLocation();
		moveTarget.DistanceToGoal = 0.f;
		moveTarget.CreateNewAction(EMassMovementAction::Stand, *world);
	}
}