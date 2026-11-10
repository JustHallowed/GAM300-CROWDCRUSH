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
#include "CrowdPersonalityProfile.h"

// Sets default values
ASpawnerWaypoint::ASpawnerWaypoint()
{
 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = true;
	// After Mass's processing phases: creating entities while Mass processes asserts (crashed the .exe). Same as ADensityHeatmap.
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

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
	// A layout sets the area before BeginPlay; the Blueprint only redraws on Tick, which doesn't run while paused
	UpdateSpawnAreaDisplay();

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

	// Paused by the user: no spawning, and the timer waits too
	if (bSpawningPaused)  return; 

	const UMassEntitySubsystem* entitySubsystem{ GetWorld()->GetSubsystem<UMassEntitySubsystem>() };
	const bool bMassProcessing{ entitySubsystem && entitySubsystem->GetEntityManager().IsProcessing() };

	if (internalTimer <= currentSpawnDelay || bMassProcessing) {
		// not yet, or Mass is mid-phase (spawning now would assert): the timer keeps running, so it spawns on a later frame
	}
	else {

		SpawnAgent();

		// The next delay: spawnDelay, give or take up to spawnDelayVariance (never below MinSpawnDelay, or it would spawn every frame)
		internalTimer = internalTimer - currentSpawnDelay;
		currentSpawnDelay = FMath::Max(spawnDelay + FMath::RandRange(-spawnDelayVariance, spawnDelayVariance), MinSpawnDelay);
	}

	// if the spawn delay variable has been changed (e.g. in the layout editor), the current wait changes by as much
	if (oldSpawnDelay != spawnDelay) {
		currentSpawnDelay = FMath::Max(currentSpawnDelay - oldSpawnDelay + spawnDelay, FMath::Max(internalTimer, MinSpawnDelay));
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

void ASpawnerWaypoint::RestartSpawning()
{
	DestroyAgents();

	// As for a newly placed spawner: wait for spawndelay before spawning new agents
	internalTimer = 0.f;
	currentSpawnDelay = FMath::Max(spawnDelay, MinSpawnDelay);	//Wait spawnDelay before next spawn, but never below MinSpawnDelay
	oldSpawnDelay = spawnDelay;
}

void ASpawnerWaypoint::UpdateSpawnAreaDisplay()
{
	// Found by name: the bare C++ class has no such function and draws no area
	UFunction* update{ FindFunction(TEXT("UpdatePlaneScale")) };
	if (update && update->NumParms == 0) {
		ProcessEvent(update, nullptr);
	}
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

		// Each agent rolls its own personality from this spawner's profile (neutral values if none is assigned)
		if (FCrowdAgentFragment * crowd{ entityView.GetFragmentDataPtr<FCrowdAgentFragment>() }) {
			crowd->Personality = personality ? personality->Roll() : FCrowdPersonality{};
			crowd->PersonalityProfile = personality;
		}

		// Randomly setting spawnpoint based on spawn area width and length
		FVector disp = { FMath::RandRange(-halflen,halflen), FMath::RandRange(-halfwid, halfwid), 0 };

		// Turned and scaled with the spawner, like the area the Blueprint draws
		const FVector spawnPoint{ GetActorTransform().TransformPosition(disp) };
		transform.GetMutableTransform().SetLocation(spawnPoint);

		// Be stationary on spawn (where it stands: standing agents steer back to Center while they wait for a path)
		moveTarget.Center = spawnPoint;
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
