#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdNavmeshQueries.h"
#include "CrowdGroundProcessor.generated.h"

struct FCrowdGroundFragment;

// Search sizes for keeping an agent on the navmesh (UCrowdGroundProcessor's settings), in cm and s. Its UPROPERTYs take
// their defaults from here, and the tests use these
struct FCrowdGroundLimits {
	float GroundSearchHeight{ 250.f };
	float StepSearchHeight{ 45.f };
	float MaxPullBack{ 150.f };
	float LostGroundTimeout{ 0.5f };
};

// The navmesh queries UCrowdGroundProcessor needs, so the decision can be tested without a navmesh
struct FCrowdGroundQueries {
	FCrowdProjectToNavmesh Project;
	// Walks the navmesh in a straight line; true and the hit point when it leaves it first (UNavigationSystemV1::NavigationRaycast)
	TFunctionRef<bool(const FVector& From, const FVector& To, FVector& OutHit)> Raycast;
};

// Where an agent goes this frame
struct FCrowdGroundStep {
	// False: leave the agent where the engine put it (it has no navmesh to stand on yet)
	bool bMove{ false };
	FVector Location{ FVector::ZeroVector };
	// Set when it was brought back onto the navmesh: the 2D direction it had gone out in, for RemoveOutwardVelocity
	FVector Out{ FVector::ZeroVector };
};

// Decides where an agent at Location goes to stay on the navmesh, and updates Ground. The rules are on UCrowdGroundProcessor
CROWDSIM_API FCrowdGroundStep StepCrowdGround(FCrowdGroundFragment& Ground, const FVector& Location, float DeltaTime,
	const FCrowdGroundLimits& Limits, const FCrowdGroundQueries& Queries);

// Whether an agent at Location keeps its ground without a navmesh query: it was found on the navmesh this frame's
// NavGeneration is (INDEX_NONE: unknown, never kept), and nothing has moved the agent across since (standing, queued,
// lingering: only its height may have been pulled off it by the engine's height smoothing; the processor puts it back on
// LastGround)
CROWDSIM_API bool CanKeepCrowdGround(const FCrowdGroundFragment& Ground, const FVector& Location, int32 NavGeneration);

// After StepCrowdGround: records the navmesh its ground was just found on (NavGeneration), or none if it was held off the
// navmesh or has no ground, so CanKeepCrowdGround lets it keep that ground only while it stays put on that navmesh
CROWDSIM_API void RecordCrowdGroundGeneration(FCrowdGroundFragment& Ground, int32 NavGeneration);

// Drops the part of Velocity heading along Out (a 2D unit vector or zero); the part heading back in is kept
CROWDSIM_API void RemoveOutwardVelocity(FVector& Velocity, const FVector& Out);

/**
 * Keeps agents on the navmesh: their feet on it, and their bodies inside it.
 *
 * Height: the engine's UMassNavigationSmoothHeightProcessor sets an agent's height from its move target, which lies on
 * the path. A navmesh path only stores its corners and is a straight 3D line between them, so where a ramp lines up with
 * the direction of travel the line runs from the top of the ramp through the air to a corner on the floor further on,
 * and agents float along it. This replaces the height with the navmesh height at the agent's own position, searched within
 * StepSearchHeight of last frame's, so it doesn't find the top of an obstacle taller than that.
 *
 * Sideways: nothing else stops an agent leaving the navmesh. Mass avoidance only knows the walls of a walking agent's
 * path corridor, as a soft force, and the engine's movement follows it; in a dense crowd agents were pushed into walls
 * (UCrowdCollisionProcessor keeps its own pushes inside the navmesh walls). An agent that ends a frame off
 * the navmesh is moved back to the nearest point on it (sliding along the wall), unless that point is past an obstacle
 * (pushed through more than half a thin barrier): then to where it left the navmesh. It also loses the part of its
 * velocity heading out. The navmesh keeps an agent's centre 40 cm (its agent radius) from walls, so bodies up to that
 * radius don't touch them; a bigger personal space can reach into a wall.
 *
 * Runs after Movement, the engine's height smoothing and the non-overlap push. Uses the navmesh rather than physics traces
 * so an agent pushed against a placed wall can't pop up on top of it.
 */
UCLASS()
class CROWDSIM_API UCrowdGroundProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdGroundProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;

	// Its settings (UCrowdCollisionProcessor searches the navmesh with the same StepSearchHeight)
	FCrowdGroundLimits GetLimits() const { return { GroundSearchHeight, StepSearchHeight, MaxPullBack, LostGroundTimeout }; }
protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	// How far above and below its current height (cm) to look for the navmesh under an agent with no known ground.
	// Less than a floor's height, so agents never snap to the floor above or below.
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "10.0"))
	float GroundSearchHeight = FCrowdGroundLimits{}.GroundSearchHeight;

	// How far above and below last frame's ground (cm) this frame's can be: the navmesh step height (35) and a margin.
	// The top of an obstacle taller than this isn't found
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "10.0"))
	float StepSearchHeight = FCrowdGroundLimits{}.StepSearchHeight;

	// How far sideways (cm) to look for the navmesh nearest an agent that is off it. A frame's push leaves it a few cm out;
	// more covers an agent a newly placed wall was dropped on. Further in, it stays where it is
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "10.0"))
	float MaxPullBack = FCrowdGroundLimits{}.MaxPullBack;

	// Seconds an agent can be too far from any navmesh before its ground is looked for from scratch (GroundSearchHeight),
	// e.g. its floor was moved up or down, or deleted. Longer than a navmesh tile rebuild
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "0.0"))
	float LostGroundTimeout = FCrowdGroundLimits{}.LostGroundTimeout;

private:
	FMassEntityQuery EntityQuery;
};
