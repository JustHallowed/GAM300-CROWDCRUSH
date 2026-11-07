// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "BaseWaypoint.h"
#include "GameFramework/Actor.h"
#include "StructUtils/InstancedStruct.h"
#include "MassEntityTypes.h"
#include "MassEntityConfigAsset.h"
#include "ControllerBaseFragment.h"
#include "SpawnerWaypoint.generated.h"

class UStaticMeshComponent;
class UCrowdPersonalityProfile;

UENUM()
enum class EControllerNameMode : uint8
{
    SET,
    NAME
};

USTRUCT()
struct FControllerEntry
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Controller", meta = (ExcludeBaseStruct))
    TInstancedStruct<FControllerBaseFragment> Fragment;

	UPROPERTY(EditAnywhere, Category = "Controller")
	TSubclassOf<ABaseWaypoint> ActorClass;

    UPROPERTY(EditAnywhere, Category = "Controller")
    EControllerNameMode Mode = EControllerNameMode::SET;

    UPROPERTY(EditAnywhere, Category = "Controller")
    FString Name;

    /** True if this step is of that kind, e.g. IsStep<FControllerFloorFragment>() for a walk to a waypoint. */
    template <typename StepType>
    bool IsStep() const { return Fragment.GetScriptStruct() == StepType::StaticStruct(); }

	//True if a waypoint is set
	bool HasTarget() const { return !Name.IsEmpty() && ActorClass != nullptr; }
};


UCLASS()
class CROWDSIM_API ASpawnerWaypoint : public ABaseWaypoint
{
	GENERATED_BODY()
	
public:	
	// Sets default values for this actor's properties
	ASpawnerWaypoint();

protected:
	// Called when the game starts or when spawned
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

public:	
	// Called every frame
	virtual void Tick(float DeltaTime) override;

	UPROPERTY(EditAnywhere, Category = "SpawnerConfig")
	int32 batchCount = 1;
	
	UPROPERTY(EditAnywhere, Category = "SpawnerConfig")
	float spawnDelay = 5.f;

	UPROPERTY(EditAnywhere, Category = "SpawnerConfig")
	float spawnDelayVariance = 0.f;

	// Paused: no new batches (agents already out keep walking). Its timer stops too, so it carries on where it was
	UPROPERTY(EditAnywhere, Category = "SpawnerConfig")
	bool bSpawningPaused = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "SpawnerConfig")
	float spawnWidth = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "SpawnerConfig")
	float spawnLength = 1.f;

	UPROPERTY(EditAnywhere, Category = "EntityConfig")
	TObjectPtr<UMassEntityConfigAsset> entityConfig;

	UPROPERTY(EditAnywhere, Category = "EntityConfig")
	TObjectPtr<UCrowdPersonalityProfile> personality;

	/** The steps every agent goes through in order. Copied into each batch when it spawns: edits apply to agents spawned after them. */
	UPROPERTY(EditAnywhere, Category = "EntityConfig")
    TArray<FControllerEntry> controllers;

	/** Adds a Floor step (walk to a waypoint, none picked yet) before the final End step if there is one, so agents still despawn at the end. */
	void AddWalkStep();

	/** Its agents still in the world (ones that reached an End step are gone). */
	int32 GetAgentCount() const;

	/** Removes its agents and starts its timer again, as for a newly placed spawner (UCrowdSimulationSubsystem::Restart). Its settings, steps and bSpawningPaused stay. */
	void RestartSpawning();

	/** Redraws the spawn area now (spawnerwaypointbp's UpdatePlaneScale, found by name). Call after changing spawnWidth/spawnLength: the Blueprint's Tick, which normally does it, doesn't run while paused. */
	void UpdateSpawnAreaDisplay();

	virtual void OnConstruction(const FTransform& Transform) override;


private:
	void SpawnAgent();

	/** Removes its agents, e.g. when the spawner is deleted in the layout editor or a layout is loaded. */
	void DestroyAgents();

	UPROPERTY()
	float internalTimer = 0.f;

	// Wait before the next batch (spawnDelay give or take spawnDelayVariance), and spawnDelay when it was last read
	float currentSpawnDelay = 5.f;
	float oldSpawnDelay = 5.f;

	// Shortest wait between batches, in seconds, however big spawnDelayVariance is
	static constexpr float MinSpawnDelay = 0.1f;

	/** Agents it spawned; some may have despawned since (invalid handles are dropped on the next spawn) */
	TArray<FMassEntityHandle> spawnedAgents;

	/** A disc on the floor, so the spawner can be seen and clicked in the layout editor (see CrowdSpawnerMarker) */
	UPROPERTY(VisibleAnywhere, Category = "SpawnerConfig")
	TObjectPtr<UStaticMeshComponent> marker;

	//Return true if walk step has no waypoint set yet, if agent is spwan it will wait forever, so spawnagent waits until every walk has one
	bool HasWalkWithoutTarget() const;
};
