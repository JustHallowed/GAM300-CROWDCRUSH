#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MassEntityConfigAsset.h"
#include "CrowdSpawner.generated.h"

class ANavigationData;

UCLASS()
class GAM300_API ACrowdSpawner : public AActor {
	GENERATED_BODY()
	
public:	
	// Sets default values for this actor's properties
	ACrowdSpawner();

protected:
	// Called when the game starts or when spawned
	virtual void BeginPlay() override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Crowd")
	TObjectPtr<USceneComponent> SceneRoot;

public:	
	UPROPERTY(EditAnywhere, Category = "Crowd")
	int32 NumberOfAgents = 1000;

	UPROPERTY(EditAnywhere, Category = "Crowd")
	float Spawn	Radius = 2000.f;

	UPROPERTY(EditAnywhere, Category = "Crowd")
	//FMassEntityConfig EntityConfig;
	TObjectPtr<UMassEntityConfigAsset> EntityConfig;

private:
	void SpawnCrowd();

	// With a Dynamic navmesh the navmesh may still be building when play starts: spawn once it's ready
	UFUNCTION()
	void HandleNavigationGenerationFinished(ANavigationData* NavData);

	bool bSpawned = false;
};
