// Fill out your copyright notice in the Description page of Project Settings.


#include "TestAIController.h"

ATestAIController::ATestAIController()
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	// PrimaryComponentTick.bCanEverTick = true;

	// ...
}


// Called when the game starts
void ATestAIController::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogTemp, Warning, TEXT("Controller is created yippie!!"));

	// ...

}

EPathFollowingRequestResult::Type ATestAIController::MoveToLocation(const FVector& Dest,
	float AcceptanceRadius,
	bool bStopOnOverlap,
	bool bUsePathfinding,
	bool bProjectDestinationToNavigation,
	bool bCanStrafe,
	TSubclassOf< UNavigationQueryFilter > FilterClass,
	bool bAllowPartialPath
) {


	//UE_LOG(LogTemp, Warning, TEXT("Pawn guy wants to move!!"));

	return Super::MoveToLocation(Dest, AcceptanceRadius, bStopOnOverlap, bUsePathfinding, bProjectDestinationToNavigation, bCanStrafe, FilterClass, bAllowPartialPath);
}