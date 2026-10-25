#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MassEntityConfigAsset.h"
#include "CrowdSpawner.generated.h"

class AWaypoint;
class ANavigationData;

UCLASS()
class GAM300_API ACrowdSpawner : public AActor {
	GENERATED_BODY()
	
public:	
	// Sets default values for this actor's properties
	ACrowdSpawner();

	void NotifyAgentDespawned();
protected:
	// Called when the game starts or when spawned
	virtual void BeginPlay() override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Crowd")
	TObjectPtr<USceneComponent> SceneRoot;

public:	
	UPROPERTY(EditAnywhere, Category = "Crowd")
	int32 NumberOfAgents = 1000;

	UPROPERTY(EditAnywhere, Category = "Crowd")
	float SpawnRadius = 2000.f;

	UPROPERTY(EditAnywhere, Category = "Crowd")
	TObjectPtr<UMassEntityConfigAsset> EntityConfig;


	UPROPERTY(EditAnywhere, Category = "Crowd")
	TArray<TObjectPtr<AWaypoint>> Waypoints;
private:
	void SpawnCrowd();

	void SpawnAgents(int32 Count);

	void SpawnPending();

	// With a Dynamic navmesh the navmesh may still be building when play starts: spawn once it's ready
	UFUNCTION()
	void HandleNavigationGenerationFinished(ANavigationData* NavData);

private:
	bool bSpawned = false, bRespawnQueued = false;
	int32 PendingRespawns = 0, NextCrowdID = 0;
};
