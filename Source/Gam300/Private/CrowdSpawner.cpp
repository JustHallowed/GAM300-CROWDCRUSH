#include "CrowdSpawner.h"
#include "MassEntitySubsystem.h"
#include "MassEntityManager.h"
#include "MassEntityView.h"
#include "MassSpawnerSubsystem.h"
#include "CrowdAgentFragment.h"
#include "Mass/EntityFragments.h"
#include "MassRepresentationFragments.h"
#include "MassActorSubsystem.h"
#include "MassNavigationFragments.h"
#include "NavigationSystem.h"

// Sets default values
ACrowdSpawner::ACrowdSpawner() {
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = false;
}

// Called when the game starts or when spawned
void ACrowdSpawner::BeginPlay() {
	Super::BeginPlay();

	// Agents are placed on the navmesh, so wait if it isn't there yet (a Dynamic navmesh can rebuild on load)
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) };
	FNavLocation NavOrigin;
	const bool bNavReady{ NavSys && !NavSys->IsNavigationBuildInProgress()
		&& NavSys->ProjectPointToNavigation(GetActorLocation(), NavOrigin, FVector(500.f, 500.f, 500.f)) };

	if (NavSys && !bNavReady) {
		UE_LOG(LogTemp, Log, TEXT("CrowdSpawner: %s waiting for the navmesh to finish building"), *GetActorNameOrLabel());
		NavSys->OnNavigationGenerationFinishedDelegate.AddUniqueDynamic(this, &ACrowdSpawner::HandleNavigationGenerationFinished);
		return;
	}

	SpawnCrowd();
}

void ACrowdSpawner::HandleNavigationGenerationFinished(ANavigationData* NavData) {
	if (UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) }) {
		NavSys->OnNavigationGenerationFinishedDelegate.RemoveDynamic(this, &ACrowdSpawner::HandleNavigationGenerationFinished);
	}
	SpawnCrowd();
}

void ACrowdSpawner::SpawnCrowd() {
	if (bSpawned) return;
	SpawnAgents(NumberOfAgents);
	bSpawned = true;
}

void ACrowdSpawner::NotifyAgentDespawned() {
	++PendingRespawns;
	if (bRespawnQueued) return;
	bRespawnQueued = true;
	GetWorld()->GetTimerManager().SetTimerForNextTick(this, &ACrowdSpawner::SpawnPending);
}

void ACrowdSpawner::SpawnPending() {
	bRespawnQueued = false;
	const int32 Count{ PendingRespawns };
	PendingRespawns = 0;
	SpawnAgents(Count);
}

void ACrowdSpawner::SpawnAgents(int32 Count) {
	UWorld* World{ GetWorld() };
	if (!World || Count <= 0 || SpawnRadius < 0.f) return;	

	UMassSpawnerSubsystem* SpawnerSubsystem{ World->GetSubsystem<UMassSpawnerSubsystem>() };

	if (!SpawnerSubsystem) { UE_LOG(LogTemp, Error, TEXT("CrowdSpawner: Missing Mass SpawnerSubsystem")); return; }
	if (!EntityConfig) { UE_LOG(LogTemp, Error, TEXT("CrowdSpawner: Missing EntityConfig")); return; }

	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	
	const FVector SpawnOrigin{ GetActorLocation() };

	// Spawn only where agents can walk to from the spawner, so none start on a disconnected
	// navmesh island (e.g. ground enclosed inside a platform mesh)
	FNavLocation NavOrigin;
	const bool bHasNavOrigin{ NavSys && NavSys->ProjectPointToNavigation(SpawnOrigin, NavOrigin, FVector(500.f, 500.f, 500.f)) };
	if (!bHasNavOrigin) {
		UE_LOG(LogTemp, Warning, TEXT("CrowdSpawner: %s is not near the navmesh, agents may spawn off it"), *GetActorNameOrLabel());
	}

	const FMassEntityTemplate& EntityTemplate{ EntityConfig->GetOrCreateEntityTemplate(*World) };

	TArray<FMassEntityHandle> Entities;
	SpawnerSubsystem->SpawnEntities(EntityTemplate, Count, Entities);

	FMassEntityManager& EntityManager{ SpawnerSubsystem->GetEntityManagerChecked() };
	for (const FMassEntityHandle& Entity : Entities) {
		FMassEntityView EntityView{ FMassEntityView::TryMakeView(EntityManager, Entity) };
		if (!EntityView.IsValid()) continue;

		FCrowdAgentFragment& Crowd{ EntityView.GetFragmentData<FCrowdAgentFragment>() };
		FTransformFragment& Transform{ EntityView.GetFragmentData<FTransformFragment>() };
		FMassMoveTargetFragment& MoveTarget{ EntityView.GetFragmentData<FMassMoveTargetFragment>() };
		
		// Init per-agent data
		Crowd.CrowdID = NextCrowdID++;
		Crowd.Spawner = this;

		FNavLocation Projected;
		FVector Location{ NavOrigin.Location };

		if (NavSys->GetRandomReachablePointInRadius(NavOrigin.Location, SpawnRadius, Projected)) {
			Location = Projected.Location;
		}
		Transform.GetMutableTransform().SetLocation(Location);

		// Hold position (including height) until the first path is requested. The move target is
		// initialised before we move the agent, and height smoothing would otherwise pull it to Z=0.
		MoveTarget.Center = Location;
		MoveTarget.DistanceToGoal = 0.f;
		MoveTarget.CreateNewAction(EMassMovementAction::Stand, *World);
	}
}