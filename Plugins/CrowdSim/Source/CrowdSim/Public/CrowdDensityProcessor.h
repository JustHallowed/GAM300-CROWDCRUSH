#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdDensityProcessor.generated.h"

/**
 * Counts where the crowd is, for smart pathing (UCrowdDensitySubsystem, FCrowdDensityField): every
 * FCrowdRouteChoiceTuning::DensitySampleSeconds the position of every crowd agent goes into a new field, which replaces the
 * last. Between samples it does nothing but look at the clock, so it costs one pass over the agents twice a second, not every
 * frame. On the game thread, after the engine's movement, in one pass over the chunks: counting in parallel (a field per chunk, merged
 * under a lock) was measured 2-3 times slower than this (1.7 ms for 10,000 agents), the merge costing more than the counting.
 */
UCLASS()
class CROWDSIM_API UCrowdDensityProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdDensityProcessor();

	// Crowd agents: their transform
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

private:
	FMassEntityQuery EntityQuery;

};
