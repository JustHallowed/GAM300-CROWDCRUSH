// Fill out your copyright notice in the Description page of Project Settings.

#include "NavRefinementBlocker.h"
#include "Components/BoxComponent.h"
#include "NavModifierComponent.h"
#include "NavAreas/NavArea_Null.h"

ANavRefinementBlocker::ANavRefinementBlocker()
{
	PrimaryActorTick.bCanEverTick = false;

	// The shape the modifier blocks. No collision: it must not be a wall for agents or export geometry to the navmesh itself
	volume = CreateDefaultSubobject<UBoxComponent>(TEXT("Volume"));
	volume->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	volume->SetMobility(EComponentMobility::Movable);
	volume->SetHiddenInGame(true);
	volume->SetCanEverAffectNavigation(true);
	SetRootComponent(volume);

	// VERIFY: if the modifier doesn't pick up the box, drop it and use the box as a dynamic obstacle instead:
	//   volume->bDynamicObstacle = true;  volume->AreaClass = UNavArea_Null::StaticClass();
	modifier = CreateDefaultSubobject<UNavModifierComponent>(TEXT("Modifier"));
	modifier->SetAreaClass(UNavArea_Null::StaticClass());
}

void ANavRefinementBlocker::SetExtent(const FVector& halfExtent)
{
	volume->SetBoxExtent(halfExtent, /*bUpdateOverlaps*/ false);
}

FBox ANavRefinementBlocker::GetBlockedBox() const
{
	return volume->Bounds.GetBox();
}
