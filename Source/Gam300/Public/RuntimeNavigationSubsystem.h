// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "RuntimeNavigationSubsystem.generated.h"

class ANavMeshBoundsVolume;
class ARecastNavMesh;

UCLASS()
class GAM300_API URuntimeNavigationSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableWhenPaused() const override { return true; } // Objects placed during a pause still get walkable floor

	/** True if this map had no navigation and this subsystem created it. */
	bool IsManagingNavigation() const { return bManaging; }

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** Creates the navmesh and bounds box if the map has neither. Done on the first tick, once the level's actors are in. */
	void SetUpIfMissing();

	/** Grows the bounds box to cover every layout object. It never shrinks, so moving things around doesn't rebuild everything. */
	void FitBoundsToLayout();

	/** Applies the agent size once the engine has registered the navmesh, then builds it. */
	void FinishNavMeshSetup();

	bool bCheckedLevel = false;
	bool bManaging = false;
	bool bNavMeshReady = false;
	float TimeUntilFit = 0.f;

	/** Area currently covered by the bounds box */
	FBox CoveredArea{ ForceInit };

	UPROPERTY(Transient)
	TObjectPtr<ANavMeshBoundsVolume> BoundsVolume;

	UPROPERTY(Transient)
	TObjectPtr<ARecastNavMesh> NavMesh;
};
