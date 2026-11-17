#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdZoneTypes.h"
#include "CrowdZoneAgentProcessor.generated.h"

/**
 * What lane zones do to the agents in them every frame (hybrid navigation, UCrowdZoneSubsystem):
 * - Escalators and travelators: an agent in a zone with a belt speed is carried at that speed along the lane it's on (in a
 *   two-way zone, its side), on top of its own walking: against it, it's slowed by as much (GetBeltVelocity). Its move
 *   target is carried with it. It moves the agent rather than raising its walking speed, so the agent config's MaxSpeed
 *   (which caps steering) doesn't cap it, and an agent standing on the belt still moves.
 * - Alternating zones: the agents going through each are counted and those that came out of it end their claims there
 *   (CountAgents), so a zone only switches once it's really empty, not just once nobody's route claims it any more.
 * - Zones with a Max inside (a gantry: 1): everyone in each is counted (CountAgents), and an agent near the mouth of a full
 *   one that its route goes into (or near its queue) joins its queue and keeps its place by asking every frame
 *   (AskToWalkOn, FCrowdZoneGate); it's never let past its place towards the mouth. Its StateTree does the queuing (Queue
 *   At Gate: walking to its place, stepping up): agents that joined, whose place moved or that were let in are signalled.
 *
 * Runs after the engine's movement and before UCrowdCollisionProcessor and UCrowdGroundProcessor, so agents carried into
 * each other are still pushed apart and kept on the navmesh (its height on an escalator's slope). Does nothing in a level
 * without belts, alternating zones or zones with a Max inside.
 */
UCLASS()
class CROWDSIM_API UCrowdZoneAgentProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	// Game thread (it uses the zone subsystem), after the engine's movement, before collision and ground
	UCrowdZoneAgentProcessor();

	// Crowd agents: their transform (moved by belts), velocity (moving or standing), move target and short path (carried
	// along a belt with them)
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;

protected:
	// Carries agents on belts and hands the zone subsystem who is where (CountAgents); nothing in a level without belts or
	// alternating zones
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

private:
	FMassEntityQuery EntityQuery;

	// Who is where this frame, for CountAgents, and the agents to wake for their queues: kept between frames so they aren't
	// allocated again every frame
	TArray<FCrowdZoneAgentSample> Samples;
	// Whether a zone had a belt last frame: the frame after the last belt goes (deleted, or its speed set to 0), agents left
	// standing on it get their walking speed back
	bool bHadBelts{ false };
	TArray<FMassEntityHandle> ToWake;
};
