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
};


UCLASS()
class GAM300_API ASpawnerWaypoint : public ABaseWaypoint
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

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "SpawnerConfig")
	float spawnWidth = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "SpawnerConfig")
	float spawnLength = 1.f;

	UPROPERTY(EditAnywhere, Category = "EntityConfig")
	TObjectPtr<UMassEntityConfigAsset> entityConfig;

	UPROPERTY(EditAnywhere, Category = "EntityConfig")
    TArray<FControllerEntry> controllers;



private:
	void SpawnAgent();	
	FString name;

	UPROPERTY()
	float internalTimer = 0.f;

	float currentSpawnDelay = 5.f;
	float oldSpawnDelay = 5.f;

};
