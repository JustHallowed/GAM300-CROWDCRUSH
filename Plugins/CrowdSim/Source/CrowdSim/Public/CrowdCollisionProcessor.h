#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdCollisionProcessor.generated.h"

/**
 * Hard non-overlap rule for the crowd: after the engine has moved the agents, any two agents whose bodies
 * still overlap are pushed apart along the line between them.
 *
 * Mass avoidance (Obstacle Avoidance trait in DA_CrowdAgent) is anticipatory and force based, which gives the
 * natural "steer around people" behaviour but is soft: in dense spots the forces can be overpowered and bodies
 * pass through each other. This step guarantees they don't, the same way position-based crowd simulations do.
 *
 * Neighbours come from the obstacle grid the avoidance processors already maintain (UMassNavigationSubsystem).
 * Body size is the agent's rolled personal space (FCrowdPersonality::PersonalSpace, from its personality profile), or
 * the live PersonalSpace setting (UCrowdSettingsSubsystem) for agents without one; two agents stay the sum of theirs apart.
 */
UCLASS()
class CROWDSIM_API UCrowdCollisionProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdCollisionProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	// Largest distance (cm) an agent is pushed in one frame, so deep overlaps resolve smoothly over a few frames
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "1.0"))
	float MaxPushPerFrame = 15.f;

	// Agents further apart vertically than this (cm) are on different floors and don't push each other
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "10.0"))
	float MaxHeightDifference = 100.f;

private:
	// Largest body radius (cm) any agent had last frame: how far to look for neighbours that can touch an agent. One frame
	// stale, so on the frame an agent bigger than any before appears, its overlaps may be found a frame late.
	// The real largest, not the most a profile allows (1 m), which would make every query several times bigger
	float LargestBodyRadius{ 0.f };

	FMassEntityQuery EntityQuery;
};
