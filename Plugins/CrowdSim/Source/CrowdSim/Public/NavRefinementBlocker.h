// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NavRefinementBlocker.generated.h"

class UBoxComponent;
class UNavModifierComponent;

/**
 * A box that makes the navmesh inside it non-walkable (Null area). Spawned by UNavRefinementSubsystem over slopes steeper
 * than its cap, and around obstacles to keep agents further from them than the navmesh was generated with. Size it with
 * SetExtent before FinishSpawning, so the navmesh only rebuilds once.
 */
UCLASS()
class CROWDSIM_API ANavRefinementBlocker : public AActor
{
	GENERATED_BODY()

public:
	ANavRefinementBlocker();

	/** Half size of the box, in cm. Its centre and rotation are the actor's. */
	void SetExtent(const FVector& halfExtent);

	/** The area it blocks, in world space (an axis-aligned box around it if it is rotated). */
	FBox GetBlockedBox() const;

private:
	UPROPERTY()
	TObjectPtr<UBoxComponent> volume;

	UPROPERTY()
	TObjectPtr<UNavModifierComponent> modifier;
};
