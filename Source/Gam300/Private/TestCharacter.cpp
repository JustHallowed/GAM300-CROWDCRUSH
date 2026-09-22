// Fill out your copyright notice in the Description page of Project Settings.


#include "TestCharacter.h"
#include "TestAIController.h"

// Sets default values
ATestCharacter::ATestCharacter()
{
 	// Set this character to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = true;

	AIControllerClass = ATestAIController::StaticClass();
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
}

// Called when the game starts or when spawned
void ATestCharacter::BeginPlay()
{
	Super::BeginPlay();
	SpawnDefaultController();
}

// Called every frame
void ATestCharacter::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	//ATestAIController* controller = Cast<ATestAIController>(GetController());
	//if (controller) {
	//	controller->MoveToLocation(this->GetActorLocation(), 1.f);
	//}
	//else {
	//	UE_LOG(LogTemp, Warning, TEXT("fuck"));
	//}
}

// Called to bind functionality to input
void ATestCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	// Super::SetupPlayerInputComponent(PlayerInputComponent);

}

