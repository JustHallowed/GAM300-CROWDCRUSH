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

	if (!EntityConfig) return;

	const FMassEntityTemplate& EntityTemplate{ EntityConfig->GetOrCreateEntityTemplate(*World) };

	TArray<FMassEntityHandle> Entities;

	SpawnerSubsystem->SpawnEntities(EntityTemplate, NumberOfAgents, Entities);

	FMassEntityManager& EntityManager{ SpawnerSubsystem->GetEntityManagerChecked() };

	const FVector SpawnOrigin{ GetActorLocation() };

	for (int32 i{}; i < Entities.Num(); ++i) {
		FMassEntityView EntityView{ FMassEntityView::TryMakeView(EntityManager, Entities[i]) };
		if (!EntityView.IsValid()) continue;

		FCrowdAgentFragment& Crowd{ EntityView.GetFragmentData<FCrowdAgentFragment>() };
		FTransformFragment& Transform{ EntityView.GetFragmentData<FTransformFragment>() };
		FMassMoveTargetFragment& MoveTarget{ EntityView.GetFragmentData<FMassMoveTargetFragment>() };

		Crowd.CrowdID = i;
		Crowd.SpawnOrigin = SpawnOrigin;
		Crowd.WanderRadius = WanderRadius;
		MoveTarget.Center = SpawnOrigin + FVector(FMath::FRandRange(-WanderRadius, WanderRadius), FMath::FRandRange(-WanderRadius, WanderRadius), 0.f);

		Transform.GetMutableTransform().SetLocation(
			SpawnOrigin + FVector(FMath::FRandRange(-WanderRadius, WanderRadius), FMath::FRandRange(-WanderRadius, WanderRadius), 0.f));

		MoveTarget.CreateNewAction(EMassMovementAction::Move, *World);
	}
}