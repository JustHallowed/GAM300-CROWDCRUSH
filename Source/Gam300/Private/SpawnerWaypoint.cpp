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
#include "Components/StaticMeshComponent.h"
#include "ControllerEndFragment.h"
#include "ControllerFloorFragment.h"
#include "CrowdSpawnerMarker.h"

// Sets default values
ASpawnerWaypoint::ASpawnerWaypoint()
{
 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = true;

	// Movable so the gizmo can move the spawner while playing
	USceneComponent* root{ CreateDefaultSubobject<USceneComponent>(TEXT("Root")) };
	root->SetMobility(EComponentMobility::Movable);
	SetRootComponent(root);

	marker = CrowdSpawnerMarker::CreateMarker(*this, root);
}

void ASpawnerWaypoint::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	CrowdSpawnerMarker::ApplyTint(*marker);
}

// Called when the game starts or when spawned (registers in UWaypointHandlerSubsystem, see ABaseWaypoint)
void ASpawnerWaypoint::BeginPlay()
{
	Super::BeginPlay();

	CrowdSpawnerMarker::ApplyTint(*marker);

	// Spawners placed at runtime have no level settings: use the project's crowd agent
	if (!entityConfig) {
		entityConfig = LoadObject<UMassEntityConfigAsset>(nullptr, CrowdSpawnerMarker::DefaultEntityConfigPath);
	}
}

void ASpawnerWaypoint::AddWalkStep()
{
	FControllerEntry step;
	step.Fragment.InitializeAs<FControllerFloorFragment>();
	step.Mode = EControllerNameMode::NAME;

	const bool bEndsWithEnd{ !controllers.IsEmpty() && controllers.Last().IsStep<FControllerEndFragment>() };
	controllers.Insert(MoveTemp(step), bEndsWithEnd ? controllers.Num() - 1 : controllers.Num());
}



void ASpawnerWaypoint::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Deleted while playing: take its agents with it. When the whole world ends Mass cleans them up itself.
	if (EndPlayReason == EEndPlayReason::Destroyed) {
		DestroyAgents();
	}

	Super::EndPlay(EndPlayReason);
}

// Called every frame
void ASpawnerWaypoint::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// spawnDelay is read every time, so a change in the layout editor applies from the next batch.
	// spawnDelayVariance isn't applied yet TO DO.
	if (internalTimer > spawnDelay) {
		// maybe give it offset
		SpawnAgent();
		internalTimer -= spawnDelay;
	}
/*added fron junbo new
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
*/
	// if the spawn delay variable has been changed
	if (oldSpawnDelay != spawnDelay) {
		currentSpawnDelay = std::max(oldSpawnDelay - currentSpawnDelay + spawnDelay, internalTimer);
		oldSpawnDelay = spawnDelay;
	}


	internalTimer += DeltaTime;
}

int32 ASpawnerWaypoint::GetAgentCount() const
{
	const UMassEntitySubsystem* entitySubsystem{ GetWorld() ? GetWorld()->GetSubsystem<UMassEntitySubsystem>() : nullptr };
	if (!entitySubsystem) return 0;

	const FMassEntityManager& entityManager{ entitySubsystem->GetEntityManager() };
	int32 count{};
	for (const FMassEntityHandle handle : spawnedAgents) {
		count += entityManager.IsEntityValid(handle);
	}
	return count;
}

void ASpawnerWaypoint::DestroyAgents()
{
	UWorld* world{ GetWorld() };
	UMassSpawnerSubsystem* spawnerSubsystem{ world ? world->GetSubsystem<UMassSpawnerSubsystem>() : nullptr };
	if (!spawnerSubsystem) return;

	// Mass can't destroy entities while its processors are running (asserts). 
	// Only called from the game thread outside Mass's phases (layout editor, EndPlay), so this is just a safety net.
	FMassEntityManager& entityManager{ spawnerSubsystem->GetEntityManagerChecked() };
	if (entityManager.IsProcessing()) {
		UE_LOG(LogTemp, Warning, TEXT("SpawnerWaypoint: %s can't remove its agents while Mass is processing"), *GetActorNameOrLabel());
		return;
	}

	spawnedAgents.RemoveAll([&entityManager](const FMassEntityHandle handle) { return !entityManager.IsEntityValid(handle); });
	spawnerSubsystem->DestroyEntities(spawnedAgents);
	spawnedAgents.Reset();
}

void ASpawnerWaypoint::SpawnAgent()
{
	UWorld* world{ GetWorld() };

	UMassSpawnerSubsystem* spawnerSubsystem{ world->GetSubsystem<UMassSpawnerSubsystem>() };

	if (!spawnerSubsystem) return;

	if (!entityConfig) return;

	if (controllers.IsEmpty() || !controllers[0].Fragment.IsValid()) return;  // shouldnt be needed by right

	if (HasWalkWithoutTarget()) return;  // don't spawn agents as they will get stuck as no "destination" is set for them to walk to

	const FMassEntityTemplate& entityTemplate{ entityConfig->GetOrCreateEntityTemplate(*world) };

	TArray<FMassEntityHandle> entities;

	spawnerSubsystem->SpawnEntities(entityTemplate, batchCount, entities);

	FMassEntityManager& entityManager{ spawnerSubsystem->GetEntityManagerChecked() };

	// Agents that reached an End step are gone their handles aren't kept
	spawnedAgents.RemoveAll([&entityManager](const FMassEntityHandle handle) { return !entityManager.IsEntityValid(handle); });
	spawnedAgents.Append(entities);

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

bool ASpawnerWaypoint::HasWalkWithoutTarget() const
{
	for (const FControllerEntry& entry : controllers) {
		if (entry.IsStep<FControllerFloorFragment>() && !entry.HasTarget()) {
			return true;
		}
	}
	return false;
}
