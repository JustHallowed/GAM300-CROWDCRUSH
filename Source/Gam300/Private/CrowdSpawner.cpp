#include "CrowdSpawner.h"
#include "MassEntitySubsystem.h"
#include "MassEntityManager.h"
#include "MassEntityView.h"
#include "MassSpawnerSubsystem.h"
#include "CrowdAgentFragment.h"

// Sets default values
ACrowdSpawner::ACrowdSpawner()
{
 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = false;
}

// Called when the game starts or when spawned
void ACrowdSpawner::BeginPlay() {
	Super::BeginPlay();

	SpawnCrowd();
}

void ACrowdSpawner::SpawnCrowd() {
	UWorld* World{ GetWorld() };

	if (!World) return;

	UMassSpawnerSubsystem* SpawnerSubsystem{ World->GetSubsystem<UMassSpawnerSubsystem>() };

	if (!SpawnerSubsystem) return;

	const FMassEntityTemplate& EntityTemplate{
		EntityConfig.GetOrCreateEntityTemplate(*World)
	};

	TArray<FMassEntityHandle> Entities;

	SpawnerSubsystem->SpawnEntities(EntityTemplate, NumberOfAgents, Entities);

	FMassEntityManager& EntityManager{ SpawnerSubsystem->GetEntityManagerChecked() };

	for (int32 i{}; i < NumberOfAgents; ++i) {
		FMassEntityView EntityView(EntityManager, Entities[i]);
		FCrowdAgentFragment& Crowd{ EntityView.GetFragmentData<FCrowdAgentFragment>() };

		Crowd.CrowdID = i;
		Crowd.Destination = Destination;
	}

}