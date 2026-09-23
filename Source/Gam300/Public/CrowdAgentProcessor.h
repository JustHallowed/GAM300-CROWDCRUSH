#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdAgentProcessor.generated.h"

UCLASS()
class GAM300_API UCrowdAgentProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdAgentProcessor();

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

private:
	FMassEntityQuery EntityQuery;
	
};
