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

	// ...

}


// Called every frame
void ATestAIController::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// ...

	// getting highest component
	auto usc = GetOwner()->GetRootComponent();
	usc->AddWorldOffset({ 1.f,1.f,0.f });

}