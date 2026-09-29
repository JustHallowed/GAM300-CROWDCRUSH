#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "ThroughputTriggerProcessor.generated.h"

/**
 * Passes every Mass agent's position to every AThroughputTrigger in the world, after movement, and lets the
 * triggers count crossings and fire their events.
 */
UCLASS()
class GAM300_API UThroughputTriggerProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UThroughputTriggerProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

private:
	FMassEntityQuery EntityQuery;
};
