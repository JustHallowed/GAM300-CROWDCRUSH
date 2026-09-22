// Fill out your copyright notice in the Description page of Project Settings.


#include "TestMoveComp.h"

// Sets default values for this component's properties
UTestMoveComp::UTestMoveComp()
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryComponentTick.bCanEverTick = true;

	// ...
}


// Called when the game starts
void UTestMoveComp::BeginPlay()
{
	Super::BeginPlay();

	// ...
	
}


// Called every frame
void UTestMoveComp::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// ...

	// getting highest component
	auto usc = GetOwner()->GetRootComponent();
	usc->AddWorldOffset({ 10.f,10.f,0.f });

}

