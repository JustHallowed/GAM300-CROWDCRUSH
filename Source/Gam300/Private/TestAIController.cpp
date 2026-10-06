// Fill out your copyright notice in the Description page of Project Settings.


#include "TestAIController.h"
#include "Kismet/GameplayStatics.h"
#include "Math/UnrealMathUtility.h"
#include "Waypoint.h"

bool			ATestAIController::initialized;
TArray<FVector>	ATestAIController::waypointList;

ATestAIController::ATestAIController()
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryActorTick.bCanEverTick = true;

	// ...
}


// Called when the game starts
void ATestAIController::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogTemp, Warning, TEXT("Controller is created yippie!!"));

	// ...

	if (!initialized) {
		TArray<AActor*> FoundActors;
		UGameplayStatics::GetAllActorsOfClass(GetWorld(), AWaypoint::StaticClass(), FoundActors);

		for (AActor* Actor : FoundActors)
		{
			AWaypoint* SpecificActor = Cast<AWaypoint>(Actor);
			if (SpecificActor)
			{
				waypointList.Add(SpecificActor->GetActorLocation());
			}
		}
	}

	currTarget = FMath::RandRange(0, waypointList.Num() - 1);
	MoveToLocation(waypointList[currTarget], 1.f);

}

void ATestAIController::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);

	auto CurrStatus = GetMoveStatus();

	// If moving, continue
	if (CurrStatus == EPathFollowingStatus::Type(3)) {

	}
	else {
		if (currIdleMax == 0.f) {
			currIdleMax = FMath::FRandRange(2.f, 5.f);

			// UE_LOG(LogTemp, Warning, TEXT("Entered Idle mode"));
		}
		if (idleTime >= currIdleMax) {

			size_t newTarget{};

			do {
				newTarget = FMath::RandRange(0, waypointList.Num() - 1);
			} while (newTarget == currTarget);

			currTarget = newTarget;
			MoveToLocation(waypointList[currTarget], 1.f);

			idleTime = 0.f;
			currIdleMax = 0.f;
		}
		else {
			idleTime += DeltaTime;
		}
	}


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