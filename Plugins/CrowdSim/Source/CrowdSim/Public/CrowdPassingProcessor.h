#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "CrowdPassingProcessor.generated.h"

/**
 * Walking agents that meet head on each steer to their own left, so a pair passes instead of both dodging the same way and stopping
 * (Mass avoidance is symmetric: with nothing to tell two agents apart it has them mirror each other, and in a narrow space with
 * traffic both ways that is a jam that real people don't have: they settle into a stream each way). Adds a sideways force after Mass's
 * moving avoidance (UMassMovingAvoidanceProcessor), looking only ahead of each agent for ones coming at it; how much and how far is
 * Project Settings → Crowd Lanes → Passing (UCrowdLaneSettings::Passing), the maths in CrowdPassing. A defiant agent gives less way.
 * Headings are where agents mean to go (their move targets' way and desired speed), not their velocities: avoidance brakes a pair
 * head on to a stand-off, and on velocities passing then let go of them. Needs no state: it finds the neighbours in the obstacle grid
 * and reads their move targets, so a replay restoring agents changes nothing.
 * Only crowd agents (FCrowdAgentFragment) at high LOD pass; agents not walking, or meaning to walk under MinSpeed, neither pass nor are passed. It applies on lanes and
 * belts too, where lane keeping (UCrowdZoneAgentProcessor) holds the agent to its line regardless
 */
UCLASS()
class CROWDSIM_API UCrowdPassingProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdPassingProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery EntityQuery;
};
