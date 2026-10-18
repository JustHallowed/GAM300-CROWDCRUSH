// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MassEntityConfigAsset.h"
#include "SpawnerWaypoint.generated.h"

UCLASS()
class GAM300_API ASpawnerWaypoint : public AActor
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

	UPROPERTY(EditAnywhere, Category = "SpawnerConfig")
	float spawnRadius = 1.f;

	UPROPERTY(EditAnywhere, Category = "EntityConfig")
	TObjectPtr<UMassEntityConfigAsset> EntityConfig;

private:
	void SpawnAgent();
	FString name;
	float internalTimer = 0.f;
	float currentSpawnDelay = spawnDelay;

};
