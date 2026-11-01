#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdGroundProcessor.generated.h"

/**
 * Keeps agents' feet on the navmesh directly under them.
 *
 * The engine's UMassNavigationSmoothHeightProcessor sets an agent's height from its move target, which lies on the
 * path. A navmesh path only stores its corners and is a straight 3D line between them, so where a ramp lines up with
 * the direction of travel the line runs from the top of the ramp through the air to a corner on the floor further on,
 * and agents float along it. This runs after that processor and replaces the height with the navmesh height at the
 * agent's own position.
 *
 * Uses the navmesh rather than a physics trace so an agent pushed against a placed wall can't pop up on top of it.
 */
UCLASS()
class CROWDSIM_API UCrowdGroundProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdGroundProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	// How far above and below its current height (cm) to look for the navmesh under an agent.
	// Less than a floor's height, so agents never snap to the floor above or below.
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "10.0"))
	float GroundSearchHeight = 250.f;

private:
	FMassEntityQuery EntityQuery;
};
