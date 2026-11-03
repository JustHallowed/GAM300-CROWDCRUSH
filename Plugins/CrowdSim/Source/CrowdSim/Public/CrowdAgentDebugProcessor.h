#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdAgentDebugProcessor.generated.h"

/**
 * Agent debug view, console crowd.debug.agents (also View -> Agent debug in the layout editor). Not in Shipping.
 * 1 = a ring at every agent's feet in its personality's colour (UCrowdPersonalityProfile::DebugColor, grey for none),
 *     as big as its personal space.
 * 2 = also a label over agents near the camera: personality, current ST_Crowd state (Walk, Linger, Retry, ...) and speed.
 * Draws for one frame each time it runs, so nothing is drawn while the game is paused.
 */
UCLASS()
class CROWDSIM_API UCrowdAgentDebugProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdAgentDebugProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;

protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	// Labels only for agents this close to the camera (cm), and at most this many: text is expensive to draw
	UPROPERTY(EditDefaultsOnly, Category = "Debug", meta = (ClampMin = "100.0"))
	float LabelDistance = 2500.f;

	UPROPERTY(EditDefaultsOnly, Category = "Debug", meta = (ClampMin = "1"))
	int32 MaxLabels = 150;

private:
	FMassEntityQuery EntityQuery;
};
