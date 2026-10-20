// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BaseWaypoint.generated.h"

// This class is only for filter purposes. It does not and will not do anything. Please use the other derived waypoint classes instead.
UCLASS(Abstract)
class GAM300_API ABaseWaypoint : public AActor
{
	GENERATED_BODY()
	
public:	
	// Sets default values for this actor's properties
	ABaseWaypoint();

protected:
	// Called when the game starts or when spawned
	virtual void BeginPlay() override;

public:	
	using callbackFunction = void(*)(void);


	// Called every frame
	virtual void Tick(float DeltaTime) override;

	
	void AddCallbackOnMove(callbackFunction);
	void RemoveCallbackOnMove(callbackFunction);

private:

	void OnMove();
	TArray<callbackFunction> callbackStore;
	
	// friend class imgui (to call the on move)

};
