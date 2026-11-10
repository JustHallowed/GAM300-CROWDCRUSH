#include "CrowdLanePreference.h"
#include "CrowdLaneTuning.h"
#include "CrowdPersonality.h"

FCrowdLanePreference FCrowdLanePreference::FromPersonality(const FCrowdPersonality& Personality, const FCrowdFlowTuning& Flow) {
	FCrowdLanePreference Preference{ Default() };
	if (Personality.Defiance > 0.f) {
		Preference.AgainstFlowDetour = (1.f - FMath::Min(Personality.Defiance, 1.f)) * Flow.MaxAgainstFlowDetour;
	}
	return Preference;
}
