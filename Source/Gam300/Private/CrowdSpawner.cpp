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
#include "TimerManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

namespace {
	// EntityConfig for spawners that don't set one. Also hard-referenced by the spawner in Prototype1, so it is cooked.
	const TCHAR* const DefaultEntityConfigPath = TEXT("/Game/Mass/Config/DA_CrowdAgent.DA_CrowdAgent");

	// How far from the spawner the navmesh is searched for, in cm
	const FVector NavSearchExtent(500.f, 500.f, 500.f);

	// Marker disc size in cm. The engine's Cylinder mesh is 100 cm across and 100 cm tall, with its pivot at the centre.
	constexpr double MarkerDiameter = 100.0;
	constexpr double MarkerThickness = 4.0;
	constexpr double CylinderMeshSize = 100.0;

	const FLinearColor MarkerColor(1.f, 0.45f, 0.1f);
	constexpr float MarkerOpacity = 0.6f;
}

// Sets default values
ACrowdSpawner::ACrowdSpawner()
{
 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = false;

	// Loaded in the constructor so the assets are always included in packaged builds.
	// DA_CrowdAgent isn't: the constructor runs when this module starts, before the Mass plugins its traits come from,
	// and loading it then drops those traits (agents without visualization). It is loaded in BeginPlay instead.
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> TintMaterial(TEXT("/Game/CrowdCrush/M_ThroughputTint.M_ThroughputTint"));
	MarkerMaterial = TintMaterial.Object;

	// Movable so the gizmo can move the spawner while playing
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SceneRoot->SetMobility(EComponentMobility::Movable);
	SetRootComponent(SceneRoot);

	// Lies on the floor with its bottom at the spawner's pivot
	Marker = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Marker"));
	Marker->SetupAttachment(RootComponent);
	Marker->SetMobility(EComponentMobility::Movable);
	Marker->SetStaticMesh(CylinderMesh.Object);
	Marker->SetRelativeLocation(FVector(0.0, 0.0, 0.5 * MarkerThickness));
	Marker->SetRelativeScale3D(FVector(MarkerDiameter, MarkerDiameter, MarkerThickness) / CylinderMeshSize);
	Marker->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Marker->SetCollisionObjectType(ECC_WorldDynamic);
	Marker->SetCollisionResponseToAllChannels(ECR_Ignore);
	Marker->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	Marker->SetGenerateOverlapEvents(false);
	Marker->SetCanEverAffectNavigation(false);
	Marker->SetCastShadow(false);
	Marker->bReceivesDecals = false;
}

void ACrowdSpawner::OnConstruction(const FTransform& Transform) {
	Super::OnConstruction(Transform);

	if (MarkerMaterial) {
		UMaterialInstanceDynamic* MarkerMID = Marker->CreateDynamicMaterialInstance(0, MarkerMaterial);
		MarkerMID->SetVectorParameterValue(TEXT("Color"), MarkerColor);
		MarkerMID->SetScalarParameterValue(TEXT("Opacity"), MarkerOpacity);
	}
}

// Called when the game starts or when spawned
void ACrowdSpawner::BeginPlay() {
	Super::BeginPlay();

	// Spawners placed at runtime have no level settings: use the project's crowd agent
	if (!EntityConfig) {
		EntityConfig = LoadObject<UMassEntityConfigAsset>(nullptr, DefaultEntityConfigPath);
	}

	// Agents are placed on the navmesh, so wait if it isn't there yet (a Dynamic navmesh can rebuild on load)
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) };
	FNavLocation NavOrigin;
	const bool bNavReady{ NavSys && !NavSys->IsNavigationBuildInProgress()
		&& NavSys->ProjectPointToNavigation(GetActorLocation(), NavOrigin, NavSearchExtent) };

	if (NavSys && !bNavReady) {
		UE_LOG(LogTemp, Log, TEXT("CrowdSpawner: %s waiting for the navmesh to finish building"), *GetActorNameOrLabel());
		NavSys->OnNavigationGenerationFinishedDelegate.AddUniqueDynamic(this, &ACrowdSpawner::HandleNavigationGenerationFinished);
		return;
	}

	SpawnCrowd();
}

void ACrowdSpawner::EndPlay(const EEndPlayReason::Type EndPlayReason) {
	if (UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) }) {
		NavSys->OnNavigationGenerationFinishedDelegate.RemoveDynamic(this, &ACrowdSpawner::HandleNavigationGenerationFinished);
	}

	// Deleted while playing: take its agents with it. When the whole world ends Mass cleans them up itself.
	if (EndPlayReason == EEndPlayReason::Destroyed) {
		DestroyAgents(SpawnedAgents.Num());
	}

	Super::EndPlay(EndPlayReason);
}

void ACrowdSpawner::HandleNavigationGenerationFinished(ANavigationData* NavData) {
	if (UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) }) {
		NavSys->OnNavigationGenerationFinishedDelegate.RemoveDynamic(this, &ACrowdSpawner::HandleNavigationGenerationFinished);
	}
	SpawnCrowd();
}

void ACrowdSpawner::SpawnCrowd() {
	if (bSpawned) return;
	bSpawned = true;

	SpawnAgents(NumberOfAgents);
}

void ACrowdSpawner::SetNumberOfAgents(int32 NewCount) {
	NumberOfAgents = FMath::Max(NewCount, 0);

	// Not spawned yet (waiting for the navmesh): it spawns the new count when it's ready
	if (!bSpawned) return;

	const int32 Difference{ NumberOfAgents - SpawnedAgents.Num() };
	if (Difference > 0) {
		SpawnAgents(Difference);
	} else if (Difference < 0) {
		DestroyAgents(-Difference);
	}
}

void ACrowdSpawner::NotifyAgentDespawned(FMassEntityHandle Agent) {
	SpawnedAgents.RemoveSingleSwap(Agent);

	++PendingRespawns;
	if (bRespawnQueued) return;
	bRespawnQueued = true;
	GetWorld()->GetTimerManager().SetTimerForNextTick(this, &ACrowdSpawner::SpawnPending);
}

void ACrowdSpawner::SpawnPending() {
	bRespawnQueued = false;
	// SetNumberOfAgents may have lowered the count since
	const int32 Count{ FMath::Min(PendingRespawns, NumberOfAgents - SpawnedAgents.Num()) };
	PendingRespawns = 0;
	SpawnAgents(Count);
}

void ACrowdSpawner::Respawn() {
	DestroyAgents(SpawnedAgents.Num());
	bSpawned = true;
	SpawnAgents(NumberOfAgents);
}

bool ACrowdSpawner::IsOnNavmesh() const {
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) };
	FNavLocation NavOrigin;
	return NavSys && NavSys->ProjectPointToNavigation(GetActorLocation(), NavOrigin, NavSearchExtent);
}

void ACrowdSpawner::SpawnAgents(int32 Count) {
	UWorld* World{ GetWorld() };

	if (!World || Count <= 0) return;

	UMassSpawnerSubsystem* SpawnerSubsystem{ World->GetSubsystem<UMassSpawnerSubsystem>() };

	if (!SpawnerSubsystem) return;

	if (!EntityConfig) return;

	const FVector SpawnOrigin{ GetActorLocation() };
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };

	// Spawn only where agents can walk to from the spawner, so none start on a disconnected
	// navmesh island (e.g. ground enclosed inside a platform mesh). Off the navmesh agents can't walk, so none are spawned.
	FNavLocation NavOrigin;
	if (!NavSys || !NavSys->ProjectPointToNavigation(SpawnOrigin, NavOrigin, NavSearchExtent)) {
		UE_LOG(LogTemp, Warning, TEXT("CrowdSpawner: %s is not near the navmesh, no agents spawned"), *GetActorNameOrLabel());
		return;
	}

	const FMassEntityTemplate& EntityTemplate{ EntityConfig->GetOrCreateEntityTemplate(*World) };

	TArray<FMassEntityHandle> Entities;

	SpawnerSubsystem->SpawnEntities(EntityTemplate, Count, Entities);

	FMassEntityManager& EntityManager{ SpawnerSubsystem->GetEntityManagerChecked() };

	for (int32 i{}; i < Entities.Num(); ++i) {
		FMassEntityView EntityView{ FMassEntityView::TryMakeView(EntityManager, Entities[i]) };
		if (!EntityView.IsValid()) continue;

		FCrowdAgentFragment& Crowd{ EntityView.GetFragmentData<FCrowdAgentFragment>() };
		FTransformFragment& Transform{ EntityView.GetFragmentData<FTransformFragment>() };
		FMassMoveTargetFragment& MoveTarget{ EntityView.GetFragmentData<FMassMoveTargetFragment>() };

		Crowd.CrowdID = NextCrowdID++;
		Crowd.Spawner = this;

		// Stagger the first waypoint pick so agents don't all set off on the same frame.
		Crowd.IdleTimeLeft = FMath::FRandRange(0.f, 1.f);

		// Agents have to start on the navmesh or pathfinding fails
		FVector Location{ NavOrigin.Location };
		FNavLocation Projected;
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

	SpawnedAgents.Append(Entities);
}

void ACrowdSpawner::DestroyAgents(int32 Count) {
	Count = FMath::Min(Count, SpawnedAgents.Num());
	if (Count <= 0) return;

	UWorld* World{ GetWorld() };
	UMassSpawnerSubsystem* SpawnerSubsystem{ World ? World->GetSubsystem<UMassSpawnerSubsystem>() : nullptr };
	if (!SpawnerSubsystem) {
		SpawnedAgents.Reset();
		return;
	}

	// Mass can't destroy entities while its processors are running (asserts). Only ever called from the game
	// thread outside Mass's phases (layout editor, BeginPlay/EndPlay), so this is just a safety net.
	FMassEntityManager& EntityManager{ SpawnerSubsystem->GetEntityManagerChecked() };
	if (EntityManager.IsProcessing()) {
		UE_LOG(LogTemp, Warning, TEXT("CrowdSpawner: %s can't remove agents while Mass is processing"), *GetActorNameOrLabel());
		return;
	}

	// The newest agents go first
	TArray<FMassEntityHandle> ToDestroy;
	ToDestroy.Reserve(Count);
	for (int32 i{ SpawnedAgents.Num() - Count }; i < SpawnedAgents.Num(); ++i) {
		if (EntityManager.IsEntityValid(SpawnedAgents[i])) {
			ToDestroy.Add(SpawnedAgents[i]);
		}
	}
	SpawnedAgents.RemoveAt(SpawnedAgents.Num() - Count, Count);

	SpawnerSubsystem->DestroyEntities(ToDestroy);
}
