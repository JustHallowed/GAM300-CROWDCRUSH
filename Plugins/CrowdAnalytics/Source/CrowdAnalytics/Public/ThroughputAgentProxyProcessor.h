#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "ThroughputAgentProxyProcessor.generated.h"

class AThroughputAgentProxyPool;

/**
 * Gives every Mass agent near an AThroughputTrigger a proxy sphere at its feet that follows it, so the plane gets
 * real overlap events, and takes the sphere back when the agent moves away. Runs after movement, then lets the
 * planes count the crossings their overlaps found.
 */
UCLASS()
class CROWDANALYTICS_API UThroughputAgentProxyProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UThroughputAgentProxyProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	// Agents within this distance in cm of a plane get a sphere. Must be more than an agent's step plus its radius.
	UPROPERTY(EditDefaultsOnly, Category = "Throughput", meta = (ClampMin = "50"))
	float ProxyRange = 150.f;

private:
	FMassEntityQuery EntityQuery;
	TWeakObjectPtr<AThroughputAgentProxyPool> Pool;
};
