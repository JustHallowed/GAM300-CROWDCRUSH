#pragma once

#include "CoreMinimal.h"

struct FCrowdPersonality;
struct FMassEntityView;
class UWorld;

namespace CrowdAvoidance {
	// How far the avoidance body of an agent with this much personal space is from the default one, as a share of the default's radius:
	// the personal space over the Crowd & Ambient Settings one, kept within these (a stranger far from the norm doesn't take the corridor)
	constexpr float MinBodyScale{ 0.75f };
	constexpr float MaxBodyScale{ 2.f };

	/**
	 * Gives Agent the avoidance body its personal space asks for. Mass avoidance (DA_CrowdAgent's Obstacle Avoidance) steers every
	 * agent clear of the others' collider circles; with the circle's radius (FMassAvoidanceColliderFragment, added by
	 * UCrowdAgentTrait) following the agent's personal space, everyone gives an agent that wants room a wider berth, and two such
	 * agents keep further from each other. The agent's own side of its avoidance uses the shared agent radius (FAgentRadiusFragment:
	 * also the navmesh agent, so not changed), so it avoids a neighbour by that neighbour's body.
	 * Call after the agent's personality is set (spawning, a replay's Run from Here); needs the agent to have the fragment
	 */
	CROWDSIM_API void ApplyPersonalSpace(FMassEntityView& Agent, const FCrowdPersonality& Personality, const UWorld& World);
}
