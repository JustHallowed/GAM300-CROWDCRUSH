#pragma once

#include "CoreMinimal.h"
#include "CrowdDwell.h"

/**
 * What the world says of a place an agent could stop in (CrowdDwell judges it): shared by the behaviours that stop an agent (Dwell, hesitating at a choice
 * point), so they all keep to the same rules about where. Reads the queue directory, the density and the navmesh through the world: game thread.
 */
namespace CrowdDwellFacts {
	// The cheap facts of Place: its distance from Origin, how clear it is of what is kept clear, how crowded. bIsOwnPlace: Place is where the agent stands
	// (Origin), so the agent's own share of the crowd there is taken off (it is counted in the density field itself)
	CROWDSIM_API CrowdDwell::FSpotFacts Gather(UWorld& World, const FVector& Place, const FVector& Origin, bool bIsOwnPlace);

	// The wall's distance from Place, added to Facts (the dearer part: asked only for a place worth judging); left as NoneNear where none is within reach
	CROWDSIM_API void AddWall(UWorld& World, const FVector& Place, CrowdDwell::FSpotFacts& Facts);
}
