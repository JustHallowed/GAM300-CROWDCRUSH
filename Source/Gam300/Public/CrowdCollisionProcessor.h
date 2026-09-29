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
 */
UCLASS()
class GAM300_API UCrowdCollisionProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdCollisionProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	// Body radius as a fraction of the agent (avoidance) radius. 0.7 of the default 40 cm is a 28 cm body,
	// about shoulder width, which allows up to roughly 4 people/m2 when packed.
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "0.1", ClampMax = "1.0"))
	float BodyRadiusScale = 0.7f;

	// Largest distance (cm) an agent is pushed in one frame, so deep overlaps resolve smoothly over a few frames
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "1.0"))
	float MaxPushPerFrame = 15.f;

	// Agents further apart vertically than this (cm) are on different floors and don't push each other
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "10.0"))
	float MaxHeightDifference = 100.f;

private:
	FMassEntityQuery EntityQuery;
};
