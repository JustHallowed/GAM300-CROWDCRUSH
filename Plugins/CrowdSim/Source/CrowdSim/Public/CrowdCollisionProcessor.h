#pragma once

#include "CoreMinimal.h"
#include "MassProcessor.h"
#include "MassEntityQuery.h"
#include "CrowdGroundFragment.h"
#include "CrowdCollisionProcessor.generated.h"

struct FTransformFragment;
struct FMassVelocityFragment;
class ARecastNavMesh;

// One agent in the collision solve
struct FCrowdBody {
	// Set by the caller (Location is also the result)

	// Where it is. The solve only moves it sideways; its height is left to UCrowdGroundProcessor
	FVector Location{ FVector::ZeroVector };
	// Where it was at the end of last frame (no agent through another or a wall there). The final check moves it from
	// here, never into another agent or across a wall. Location when it has no last frame (just spawned, or put somewhere)
	FVector Previous{ FVector::ZeroVector };
	// Body radius (cm): two agents stay at least the sum of theirs apart
	float Radius{};
	// The navmesh walls around it (FCrowdGroundFragment::Walls): no push takes it across one. Empty: no walls near it, or
	// it isn't on the navmesh yet, so it's free to move
	TConstArrayView<FCrowdWall> Walls;
	// Not pushed by the passes this frame, and counts as pinned: it started the frame outside its walls (the engine's
	// movement pressed it into one; the final check cuts its move at that wall), there's no navmesh under it, or its walls
	// don't cover where it could be pushed and couldn't be fetched this frame. The final check may still move it back
	// towards Previous
	bool bImmovable{ false };

	// Set by SolveCrowdCollisions (reset at its start)

	// A wall stopped it this frame: from then on the agents pushing it move instead
	bool bPinned{ false };
	// Where it started the frame
	FVector Start{ FVector::ZeroVector };
	// How far the passes pushed it (before the final check): what its velocity answers (RespondToCrowdPush). The final
	// check's cut is a safety net, not a push: it doesn't stop the agent's walking
	FVector Pushed{ FVector::ZeroVector };
	// How far (cm) it can be pushed from Start without reaching any of its walls, so those pushes skip the wall test
	double WallClearance{};
};

// UCrowdCollisionProcessor's settings. The tunable ones' UPROPERTYs take their defaults from here (MaxWalkPerFrame and
// NeighbourMargin aren't tunable; the processor raises MaxWalkPerFrame for a long frame), and the tests use these
struct FCrowdCollisionLimits {
	// Most passes per frame; it stops once no overlap is deeper than Tolerance
	int32 MaxIterations{ 24 };
	// cm of overlap that counts as touching
	float Tolerance{ 0.05f };
	// cm one push moves an agent at most
	float MaxPushPerIteration{ 15.f };
	// cm an agent is moved at most in a frame, so the walls fetched around it cover everywhere it can go
	float MaxTravelPerFrame{ 20.f };
	// cm apart vertically beyond which agents are on different floors (and wall edges another floor's)
	float MaxHeightDifference{ 100.f };
	// cm around an agent its walls are fetched
	float WallSearchRadius{ 250.f };
	// cm an agent can have walked since last frame (more: it was put there, so the final check starts from where it is).
	// UCrowdCollisionProcessor raises it for a long frame (a hitch), so the guarantee holds then too
	float MaxWalkPerFrame{ 30.f };
	// cm past touching that two agents count as a pair the passes push apart
	float NeighbourMargin{ 20.f };

	// cm past touching within which two agents can meet this frame (checked by the final check): each ends within
	// max(MaxWalkPerFrame, MaxTravelPerFrame) of where it started the frame, plus a little for wall backoffs
	double MeetMargin() const { return 2. * FMath::Max(MaxWalkPerFrame, MaxTravelPerFrame) + 1.; }
};

// Moves a point from From towards To without crossing any of Walls: stopped just before where it would, then slid along
// that wall for the rest of the way (a few times, for corners; not with bSlide false). Returns where it ends, and sets bOutHitWall
CROWDSIM_API FVector MoveInsideCrowdWalls(const FVector& From, const FVector& To, TConstArrayView<FCrowdWall> Walls, bool& bOutHitWall, bool bSlide = true);

// Each body's neighbours, every other body it can meet this frame (for the final check): Indices[Offsets[i]..Offsets[i+1])
struct FCrowdNeighbours {
	TArray<int32> Offsets;
	TArray<int32> Indices;

	TConstArrayView<int32> Of(int32 Body) const { return MakeArrayView(Indices.GetData() + Offsets[Body], Offsets[Body + 1] - Offsets[Body]); }
};

// Neighbours from index pairs (each pair once)
CROWDSIM_API FCrowdNeighbours MakeCrowdNeighbours(int32 NumBodies, TConstArrayView<TPair<int32, int32>> Pairs);

// Pushes overlapping Bodies apart without taking any of them across a wall or into another. Pairs are the index pairs
// that may touch (the passes), Neighbours every body each can meet this frame (the final check; at least the pairs). The
// rules are on UCrowdCollisionProcessor. Returns the deepest overlap left (cm)
CROWDSIM_API double SolveCrowdCollisions(TArray<FCrowdBody>& Bodies, TConstArrayView<TPair<int32, int32>> Pairs, const FCrowdNeighbours& Neighbours,
	const FCrowdCollisionLimits& Limits);

// How an agent's Velocity answers a push the passes gave it (Pushed: FCrowdBody::Pushed): the part heading back into the
// push is taken away, so it doesn't drive into what pushed it again next frame, and part of that is turned sideways, so
// it steps round what's in its way instead of stopping dead. Sideways to the side it already leans to; met head on, to
// its right (two agents meeting pass each other). Never faster than before. A push under 0.05 cm leaves it alone
CROWDSIM_API void RespondToCrowdPush(FVector& Velocity, const FVector& Pushed);

enum class ECrowdWallsState : uint8 {
	// Cover everywhere the agent can be pushed this frame, on the current navmesh
	Current,
	// From before the navmesh was last rebuilt, but still around the agent: usable until they're fetched again (a wall
	// that's new since is caught by UCrowdGroundProcessor)
	OutOfDate,
	// Never fetched, from another floor, or not around everywhere the agent can be pushed this frame: unusable
	Missing,
};

// The state of an agent's walls (FCrowdGroundFragment) before the solve. MaxHeightChange (cm): how far the agent may have
// climbed or dropped since they were fetched and still be on that floor. While the navmesh is being rebuilt
// (bNavmeshBuilding), walls from the last finished build count as current: they'd be out of date again at once
CROWDSIM_API ECrowdWallsState GetCrowdWallsState(const FCrowdGroundFragment& Ground, const FVector& Location, int32 NavGeneration,
	bool bNavmeshBuilding, const FCrowdCollisionLimits& Limits, float MaxHeightChange);

/**
 * Hard non-overlap rule for the crowd, inside the walls: after the engine has moved the agents, any two agents whose bodies
 * still overlap are pushed apart along the line between them, and no push takes an agent across a navmesh wall.
 *
 * Mass avoidance (Obstacle Avoidance trait in DA_CrowdAgent) is anticipatory and force based, which gives the natural
 * "steer around people" behaviour but is soft: in dense spots, such as a stream through a corridor, the forces are
 * overpowered and bodies pass through each other, and it only knows the walls of a walking agent's path corridor. This
 * step guarantees both, the way position-based crowd simulations do:
 * - Passes over the overlapping pairs, each pushed apart at once (Gauss-Seidel, the order alternating every pass, so a
 *   push travels down a whole queue in one pass), until no overlap is deeper than Tolerance or MaxIterations.
 * - Walls: each agent keeps the navmesh wall edges around it (FCrowdGroundFragment::Walls, fetched with
 *   ARecastNavMesh::FindEdges). A push that would cross one stops just before it and slides along it, and the agent is
 *   pinned for the rest of the frame: the agents pushing it take the whole push, so a crowd against a wall is pushed away
 *   from it instead of into it or into each other. No navmesh query during the solve; walls are fetched only for agents
 *   touching another, after walking most of WallSearchRadius, a navmesh rebuild or a floor change.
 * - The guarantee (final check): each agent's move this frame is the straight way from where it ended last frame
 *   (Previous) to where the passes put it, cut at the first wall. Two agents that weren't inside each other last frame may
 *   not end inside each other: where the passes left any such pair, both moves are halved (a few times), and agents still
 *   breaking it go back to where they were last frame, which always keeps it. So no agent that was apart from another
 *   ever ends inside it, and none crosses a wall. Agents already inside each other (spawned so) are pushed apart by the
 *   passes. The passes separate pairs a hair past touching, so where they converge the check changes nothing.
 * - Velocity: an agent pushed back loses the part of its velocity heading into the push, so a stream queues behind a jam
 *   instead of driving into it again every frame (and the solve keeps up with it).
 *
 * Only agents already inside each other (spawned so, or pulled out of a dropped wall together) can overlap; the passes
 * push them apart. Walls never give.
 *
 * The navmesh keeps an agent's centre 40 cm (the navmesh agent radius) from walls, so bodies up to that radius don't touch
 * them; a bigger personal space can reach into a wall.
 *
 * Neighbours come from the obstacle grid the avoidance processors already maintain (UMassNavigationSubsystem). Body size is
 * the agent's rolled personal space (FCrowdPersonality::PersonalSpace, from its personality profile), or the live
 * PersonalSpace setting (UCrowdSettingsSubsystem) for agents without one. Runs on the game thread for the navmesh queries;
 * UCrowdGroundProcessor runs after it (height, and agents the engine's movement took off the navmesh).
 */
UCLASS()
class CROWDSIM_API UCrowdCollisionProcessor : public UMassProcessor {
	GENERATED_BODY()

public:
	UCrowdCollisionProcessor();

	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
protected:
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	// Most push-apart passes per frame (it stops earlier once everyone is apart)
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "1", ClampMax = "32"))
	int32 MaxIterations = FCrowdCollisionLimits{}.MaxIterations;

	// Overlap (cm) small enough to count as touching
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "0.01"))
	float Tolerance = FCrowdCollisionLimits{}.Tolerance;

	// Largest distance (cm) one push moves an agent, so deep overlaps resolve smoothly
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "1.0"))
	float MaxPushPerIteration = FCrowdCollisionLimits{}.MaxPushPerIteration;

	// Largest distance (cm) an agent is pushed in a frame. Used at most half of WallSearchRadius (otherwise walls would be
	// fetched again every frame)
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "5.0"))
	float MaxTravelPerFrame = FCrowdCollisionLimits{}.MaxTravelPerFrame;

	// Agents further apart vertically than this (cm) are on different floors and don't push each other
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "10.0"))
	float MaxHeightDifference = FCrowdCollisionLimits{}.MaxHeightDifference;

	// How far around an agent (cm) its walls are fetched. Bigger lasts longer while walking; where the navmesh has more
	// edges than one fetch returns (64), a smaller circle is fetched instead
	UPROPERTY(EditDefaultsOnly, Category = "Crowd", meta = (ClampMin = "100.0"))
	float WallSearchRadius = FCrowdCollisionLimits{}.WallSearchRadius;

private:
	FCrowdCollisionLimits GetLimits() const;

	// Gives each body that can be pushed this frame its walls (fetching them when needed, within a budget), or marks it
	// immovable
	void PrepareBodyWalls(const ARecastNavMesh& Recast, const FCrowdCollisionLimits& Limits, int32 NavGeneration, bool bNavmeshBuilding, float StepSearchHeight);

	FMassEntityQuery EntityQuery;

	// The gather lists are reused every frame; the solve's scratch arrays aren't (yet)
	TArray<FCrowdBody> Bodies;
	TArray<FTransformFragment*> BodyTransforms;
	TArray<FMassVelocityFragment*> BodyVelocities;
	TArray<FCrowdGroundFragment*> BodyGrounds;
	TMap<FMassEntityHandle, int32> BodyIndex;
	TArray<TPair<int32, int32>> Pairs;
	// Pairs that can meet this frame (wider than Pairs): the final check's neighbours
	TArray<TPair<int32, int32>> MeetPairs;
};
