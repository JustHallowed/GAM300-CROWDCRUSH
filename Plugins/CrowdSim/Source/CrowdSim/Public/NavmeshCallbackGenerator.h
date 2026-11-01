// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NavigationData.h"
#include "NavmeshCallbackGenerator.generated.h"

UCLASS()
class CROWDSIM_API ANavmeshCallbackGenerator : public AActor
{
	GENERATED_BODY()
	
public:	
	// Sets default values for this actor's properties
	ANavmeshCallbackGenerator();

protected:
	// Called when the game starts or when spawned
	virtual void BeginPlay() override;

public:	

	UFUNCTION()
	void NavmeshGenerationCallback(ANavigationData* navData);
};
