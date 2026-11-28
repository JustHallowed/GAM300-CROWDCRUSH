#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "CrowdYieldProcessor.generated.h"

/**
 * Agents that need room (a wheelchair user, optionally someone in a great hurry: FCrowdYieldTuning) ask the agents walking ahead of them in their way to step
 * aside, and those agents do, gently, to the side of the asker's line they are already on, as readily as their own Patience goes (CrowdYield). Adds a
 * sideways force to each asked agent after passing (UCrowdPassingProcessor) and Mass's moving avoidance, so it only nudges where avoidance and passing leave
 * the asker's way blocked. One pass over the agents reading each one's disabled flag (and the hurried hash when NeedHurried > 0); only agents that need room query the grid. Several askers' pushes on one agent add up, uncapped (rare: only disabled agents ask by default). Needs no state: it reads
 * velocities and the agents' flags from the obstacle grid, so a replay restoring agents changes nothing. Agents under the minimum speed (standing, queuing)
 * neither ask nor are asked, so a queue is not pushed about; lift riders are left where the lift puts them. Project Settings -> Crowd Lanes -> Yield
 */
UCLASS()
class CROWDSIM_API UCrowdYieldProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdYieldProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery EntityQuery;
};
