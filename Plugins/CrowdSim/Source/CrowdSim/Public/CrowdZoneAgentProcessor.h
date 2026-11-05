#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdZoneAgentProcessor.generated.h"

/**
 * What lane zones do to the agents in them every frame (hybrid navigation, UCrowdZoneSubsystem):
 * - Escalators and travelators: an agent in a zone with a belt speed is carried along the zone's flow at that speed, on
 *   top of its own walking (GetBeltVelocity). It moves the agent rather than raising its walking speed, so the agent
 *   config's MaxSpeed (which caps steering) doesn't cap it, and an agent standing on the belt still moves.
 * - Alternating zones: the agents standing in each are counted (CountAgents), so a zone only switches once it's really
 *   empty, not just once nobody's route claims it any more (claims end by time; a slow or stuck agent outlasts them).
 *
 * Runs after the engine's movement and before UCrowdCollisionProcessor and UCrowdGroundProcessor, so agents carried into
 * each other are still pushed apart and kept on the navmesh (its height on an escalator's slope). Does nothing in a level
 * without belts or alternating zones.
 */
UCLASS()
class CROWDSIM_API UCrowdZoneAgentProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdZoneAgentProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

private:
	FMassEntityQuery EntityQuery;
};
