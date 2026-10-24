#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Mass/EntityHandle.h"
#include "MassEntityConfigAsset.h"
#include "CrowdSpawner.generated.h"

class ANavigationData;
class UMaterialInterface;
class UStaticMeshComponent;

/**
 * Spawns NumberOfAgents Mass agents at random navmesh points reachable from the spawner, within WanderRadius.
 * Place it in the level, or at runtime from the layout editor (Crowd Spawner type). It keeps track of its agents, so
 * the count can be changed while playing (SetNumberOfAgents), the crowd spawned again around where it is now (Respawn),
 * and deleting the spawner removes its agents.
 */
UCLASS()
class GAM300_API ACrowdSpawner : public AActor {
	GENERATED_BODY()

public:
	// Sets default values for this actor's properties
	ACrowdSpawner();

	UPROPERTY(EditAnywhere, Category = "Crowd", meta = (ClampMin = "0"))
	int32 NumberOfAgents = 50;

	// Agents spawn within this distance of the spawner, in cm
	UPROPERTY(EditAnywhere, Category = "Crowd", meta = (ClampMin = "0"))
	float WanderRadius = 500.f;

	// If not set, DA_CrowdAgent is loaded in BeginPlay, so spawners placed at runtime have an agent to spawn
	UPROPERTY(EditAnywhere, Category = "Crowd")
	//FMassEntityConfig EntityConfig;
	TObjectPtr<UMassEntityConfigAsset> EntityConfig;

	/** Adds or removes agents so this spawner has NewCount. Before the first spawn it only sets NumberOfAgents. */
	void SetNumberOfAgents(int32 NewCount);

	/** Removes this spawner's agents and spawns NumberOfAgents again around where it is now, within WanderRadius. */
	void Respawn();

	/** Agents this spawner has spawned that are still alive. */
	int32 GetAgentCount() const { return SpawnedAgents.Num(); }

	/** True if the spawner is close enough to the navmesh to spawn agents. */
	bool IsOnNavmesh() const;

	virtual void OnConstruction(const FTransform& Transform) override;

protected:
	// Called when the game starts or when spawned
	virtual void BeginPlay() override;

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	void SpawnCrowd();

	/** Spawns Count more agents around the spawner. Spawns none if the spawner isn't near the navmesh. */
	void SpawnAgents(int32 Count);

	/** Destroys the last Count agents this spawner spawned. */
	void DestroyAgents(int32 Count);

	// With a Dynamic navmesh the navmesh may still be building when play starts: spawn once it's ready
	UFUNCTION()
	void HandleNavigationGenerationFinished(ANavigationData* NavData);

	// Flat disc showing where the spawner is (in the game too), so it can be seen and clicked in the layout editor.
	// Blocks only Visibility traces: agents walk through it and the navmesh ignores it.
	UPROPERTY(VisibleAnywhere, Category = "Crowd")
	TObjectPtr<UStaticMeshComponent> Marker;

	// Hard reference so the material is always packaged with the game
	UPROPERTY()
	TObjectPtr<UMaterialInterface> MarkerMaterial;

	TArray<FMassEntityHandle> SpawnedAgents;

	int32 NextCrowdID = 0;

	bool bSpawned = false;
};
