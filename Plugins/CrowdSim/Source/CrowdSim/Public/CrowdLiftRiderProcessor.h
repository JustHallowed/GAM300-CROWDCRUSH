#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdLiftRiderProcessor.generated.h"

/**
 * Moves the agents a lift has aboard (those with FCrowdLiftRiderTag): UCrowdLiftSubsystem keeps who rides and what each is doing, this applies it to
 * the agent: walks it into the cabin, carries it with the cabin, walks it out, and gives it back (ground forgotten, so the ground processor finds
 * the floor it came out on) when it is out.
 *
 * It also tags and untags: the subsystem lists the agents that boarded and those released, and the changes go through Mass's deferred commands
 * here, so nothing in the subsystem needs the entity manager and callers inside a StateTree need no care. With no rider the query matches nothing, so
 * a frame costs a look at two empty lists (it opts out of the pruning that would stop it running at all, as it is what adds the first rider's tag).
 *
 * After the ground and collision processors (which skip riders) so nothing moves a rider after it.
 */
UCLASS()
class CROWDSIM_API UCrowdLiftRiderProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdLiftRiderProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual bool ShouldAllowQueryBasedPruning(const bool bRuntimeMode = true) const override { return false; }

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

private:
	FMassEntityQuery EntityQuery;
};
