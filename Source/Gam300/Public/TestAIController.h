// Fill out your copyright notice in the Description page of Project Settings.

#pragma once
#include "CoreMinimal.h"
#include "AIController.h"
#include "TestAIController.generated.h"

/**
 * 
 */
UCLASS()
class GAM300_API ATestAIController : public AAIController
{
	GENERATED_BODY()
public:
	// Sets default values for this component's properties
	ATestAIController();

protected:
	// Called when the game starts
	virtual void BeginPlay() override;

public:

	EPathFollowingRequestResult::Type MoveToLocation(const FVector& Dest,
		float AcceptanceRadius = -1.f,
		bool bStopOnOverlap = true,
		bool bUsePathfinding = true,
		bool bProjectDestinationToNavigation = false,
		bool bCanStrafe = true,
		TSubclassOf< UNavigationQueryFilter > FilterClass = {},
		bool bAllowPartialPath = true
	);

	virtual void Tick(float DeltaTime) override;

private:

	size_t currTarget{};
	float idleTime{};
	float currIdleMax{};

	static bool initialized;
	static TArray<FVector> waypointList;
};
