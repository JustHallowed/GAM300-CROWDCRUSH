// Fill out your copyright notice in the Description page of Project Settings.


#include "TestLinkerComponent.h"
#include "GameFramework/Character.h"

// Sets default values for this component's properties
UTestLinkerComponent::UTestLinkerComponent()
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryComponentTick.bCanEverTick = false;

	// ...
}


// Called when the game starts
void UTestLinkerComponent::BeginPlay()
{
	Super::BeginPlay();

	auto actor = GetOwner();

	
	auto pawn = Cast<ACharacter>(actor);

	UE_LOG(LogTemp, Warning, TEXT("Pawn is nullptr: %s"), (pawn ? TEXT("false") : TEXT("false")));


	// link it to a ai controller...

	
}


// Called every frame
void UTestLinkerComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// ...
}

