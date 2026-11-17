#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "CrowdGroundFragment.generated.h"

// A navmesh wall edge, 2D (cm)
USTRUCT()
struct CROWDSIM_API FCrowdWall {
	GENERATED_BODY()

	UPROPERTY()
	FVector2D Start{ FVector2D::ZeroVector };

	UPROPERTY()
	FVector2D End{ FVector2D::ZeroVector };
};

// Where the agent is on the navmesh: written by UCrowdGroundProcessor (LastGround, ...) and UCrowdCollisionProcessor
// (the walls around it). Added by UCrowdAgentTrait
USTRUCT()
struct CROWDSIM_API FCrowdGroundFragment : public FMassFragment {
	GENERATED_BODY()

	// The agent's position on the navmesh last time it was on it. This frame's navmesh is searched at its height (the same
	// floor), and an agent pushed off the navmesh is brought back on the side it came from
	UPROPERTY()
	FVector LastGround{ FVector::ZeroVector };

	// Seconds the agent has been too far from any navmesh to be brought back (see UCrowdGroundProcessor::LostGroundTimeout)
	UPROPERTY()
	float LostTime{};

	// LastGround is known: false until the agent's first frame on the navmesh (just spawned, or no navmesh yet), and again
	// after it has been lost for LostGroundTimeout (its floor was moved or deleted), so it's looked for from scratch
	UPROPERTY()
	bool bHasGround{ false };

	// The navmesh LastGround was found on (UWaypointHandlerSubsystem::GetNavGeneration): an agent still standing exactly
	// there on the same navmesh keeps it without asking the navmesh again (CanKeepCrowdGround)
	UPROPERTY()
	int32 GroundNavGeneration{ INDEX_NONE };

	// The navmesh wall edges within WallsRadius of WallsOrigin, fetched on navmesh WallsNavGeneration
	// (UWaypointHandlerSubsystem::GetNavGeneration). UCrowdCollisionProcessor keeps the agent inside them without asking the
	// navmesh, and fetches them again when the agent nears the edge of that circle or changes floor. After a navmesh
	// rebuild they're out of date but still used until fetched again (see GetCrowdWallsState)
	UPROPERTY()
	TArray<FCrowdWall> Walls;

	UPROPERTY()
	FVector WallsOrigin{ FVector::ZeroVector };

	// cm. Smaller than UCrowdCollisionProcessor::WallSearchRadius where the navmesh around had too many edges for one fetch
	UPROPERTY()
	float WallsRadius{};

	// INDEX_NONE: never fetched
	UPROPERTY()
	int32 WallsNavGeneration{ INDEX_NONE };
};

// Walls is a TArray, so the fragment isn't trivially copyable; Mass constructs, moves and destroys it properly
template<>
struct TMassFragmentTraits<FCrowdGroundFragment> final {
	enum { AuthorAcceptsItsNotTriviallyCopyable = true };
};
