#pragma once

#include "CoreMinimal.h"
#include "CrowdLaneTuning.h"
#include "CrowdPersonality.h"

struct FCrowdAgentFragment;

/**
 * Running late, with no world and no Mass: whether an agent is in a hurry on its current walk, and how that changes it. A hurried agent is briefer and less
 * patient for as long as it lasts (its personality is shifted: everything that reads Pace and Patience then follows, so it takes the quicker route, walks up an
 * escalator rather than stands on it, cuts into a queue more readily, steps up to a gap sooner, gives up a jammed queue earlier), walks faster, and does not stop to
 * dwell or look around. Who is hurried is a hash of the agent's decision seed (which changes with each step it takes) and its own inclination, Pace and
 * impatience: no state is kept and no random number is drawn, so a replay hurries the same agents at the same steps.
 */
namespace CrowdHurry {
	// Whether the agent is in a hurry on its current step (its DecisionSeed). Never when hurrying is off
	CROWDSIM_API bool IsHurried(const FCrowdHurryTuning& Tuning, const FCrowdPersonality& Personality, int32 DecisionSeed);

	// The personality it walks with now: Personality as it is, or, hurried, briefer (Pace towards 1 by PaceShareToOne) and less patient (Patience down by PatienceLossShare)
	CROWDSIM_API FCrowdPersonality Effective(const FCrowdHurryTuning& Tuning, const FCrowdPersonality& Personality, int32 DecisionSeed);

	// How many times faster a hurried agent walks than it otherwise would, by its Pace (1 or more)
	CROWDSIM_API float SpeedFactor(const FCrowdHurryTuning& Tuning, float Pace);

	// The same, for an agent as the world has it, with the project's tuning: the one place that says whether an agent is hurried and how it walks then. Everything
	// that reads Pace or Patience to decide how an agent walks, queues or chooses a route reads them from TraitsOf, not from FCrowdAgentFragment::Personality (its
	// baseline: how it is, not how it is on this step). The exceptions are deliberate: what a hurried agent never does (Dwell, Hesitate)
	CROWDSIM_API bool IsHurried(const FCrowdAgentFragment& Crowd);
	CROWDSIM_API FCrowdPersonality TraitsOf(const FCrowdAgentFragment& Crowd);
}
