// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "BaseWaypoint.h"
#include "GameFramework/Actor.h"
#include "StructUtils/InstancedStruct.h"
#include "MassEntityTypes.h"
#include "MassEntityConfigAsset.h"
#include "ControllerBaseFragment.h"
#include "CrowdPersonalityMix.h"
#include "SpawnerWaypoint.generated.h"

class UStaticMeshComponent;
class UCrowdPersonalityProfile;
struct FMassEntityManager;
struct FMassEntityView;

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


/**
 * A step by type paths and names, as layout files and replay files store it, so saved files depend neither on struct
 * layouts nor on the order of EControllerNameMode. Files saved before the plugin migration name /Script/Gam300.* types:
 * ToEntry follows [CoreRedirects].
 */
struct CROWDSIM_API FControllerEntryPaths
{
	FString StepType;	// Step struct, e.g. "/Script/CrowdSim.ControllerFloorFragment"; empty if the entry has none
	FString TargetClass;	// Class the target registered under, e.g. "/Script/CrowdSim.Waypoint"; empty for steps without a target
	FString Mode;	// EControllerNameMode by name: "NAME" or "SET"
	FString Name;	// The target waypoint or set

	static FControllerEntryPaths FromEntry(const FControllerEntry& Entry);

	/** The step, or false if StepType isn't a step type any more (renamed, or a hand-edited file): such steps are left out. Logged. */
	bool ToEntry(FControllerEntry& OutEntry) const;

	/** A class saved by path, with [CoreRedirects] applied (LoadClass only follows package redirects). Null if it isn't one any more. */
	static UClass* LoadRedirectedClass(const FString& Path);

	bool operator==(const FControllerEntryPaths& Other) const = default;
};

/**
 * Where a spawner's batch timer is (seconds since the last batch, and the wait before the next) and its random stream
 * (ASpawnerWaypoint's spawn randomness), for the crowd replay.
 */
struct FSpawnTimerState
{
	float InternalTimer = 0.f;
	float CurrentSpawnDelay = 0.f;
	int32 RandomSeed = 0;	// FRandomStream::GetCurrentSeed
	bool bHasRandomSeed = true;	// False: leave the stream as it is (a replay recorded before the seed was)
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

	// What the layout editor and the layout agent let users set: bigger batches or shorter delays can swamp the game
	static constexpr int32 MaxBatchCount = 100;
	static constexpr float MinEditableSpawnDelay = 0.5f;	// s
	static constexpr float MaxEditableSpawnDelay = 120.f;	// s
	static constexpr float MaxSpawnAreaSize = 50.f;	// m, length or width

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

	/**
	 * A mixed crowd: when any entry has a weight, each agent of a batch gets one of these profiles at random, by the weights (percent: a share is a weight over their
	 * sum), and `personality` is not used. Empty (or every weight 0): every agent is `personality`'s. Drawn from spawnRandom, so a replay spawns the same mix again
	 */
	UPROPERTY(EditAnywhere, Category = "EntityConfig")
	TArray<FPersonalityMixEntry> personalityMix;

	/** The profile for the next agent: from the mix by one draw of Random when it has weight, else `personality` (and then nothing is drawn) */
	UCrowdPersonalityProfile* PickPersonality(FRandomStream& Random) const;

	/** The steps every agent goes through in order. Copied into each batch when it spawns: edits apply to agents spawned after them. */
	UPROPERTY(EditAnywhere, Category = "EntityConfig")
    TArray<FControllerEntry> controllers;

	/** Adds a Floor step (walk to a waypoint, none picked yet) before the final End step if there is one, so agents still despawn at the end. */
	void AddWalkStep();

	/** Its agents still in the world (ones that reached an End step are gone). */
	int32 GetAgentCount() const;

	/** Removes its agents and starts its timer again, as for a newly placed spawner (UCrowdSimulationSubsystem::Restart). Its settings, steps and bSpawningPaused stay. */
	void RestartSpawning();

	/**
	 * Gives newly spawned agents a step list as SpawnAgent does: the first step's fragment, the step index and the shared
	 * list. The crowd replay uses it for the agents it brings back, so both stay the same. Steps must not be empty.
	 */
	static void InitAgentSteps(FMassEntityManager& entityManager, TConstArrayView<FMassEntityHandle> agents, const TArray<FControllerEntry>& steps);

	/** Puts a newly spawned agent at transform, standing there until its StateTree sends it on (SpawnAgent, the crowd replay). */
	static void PlaceAgent(FMassEntityView& agent, const FTransform& transform, const UWorld& world);

	/** Agents it spawned (some may have despawned since: check IsEntityValid). */
	TConstArrayView<FMassEntityHandle> GetSpawnedAgents() const { return spawnedAgents; }

	/** Counts these agents as its own, e.g. ones the crowd replay brought back: RestartSpawning and deleting it remove them too. */
	void AdoptAgents(TConstArrayView<FMassEntityHandle> agents);

	/** Its batch timer and random stream, read and put back by the crowd replay so a resumed spawner carries on where it was. */
	FSpawnTimerState GetSpawnTimerState() const { return { internalTimer, currentSpawnDelay, spawnRandom.GetCurrentSeed() }; }
	void SetSpawnTimerState(const FSpawnTimerState& state);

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

	// Every random choice it makes draws from here: the delay variance, spawn points, personalities and each agent's own
	// seed (FCrowdAgentFragment::Random). Seeded afresh in BeginPlay and RestartSpawning; the replay restores it
	FRandomStream spawnRandom;

	/** Agents it spawned; some may have despawned since (invalid handles are dropped on the next spawn) */
	TArray<FMassEntityHandle> spawnedAgents;

	/** A disc on the floor, so the spawner can be seen and clicked in the layout editor (see CrowdSpawnerMarker) */
	UPROPERTY(VisibleAnywhere, Category = "SpawnerConfig")
	TObjectPtr<UStaticMeshComponent> marker;

	//Return true if walk step has no waypoint set yet, if agent is spwan it will wait forever, so spawnagent waits until every walk has one
	bool HasWalkWithoutTarget() const;
};
