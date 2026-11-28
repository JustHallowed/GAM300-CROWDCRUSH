#include "CrowdLanePreference.h"
#include "CrowdLaneTuning.h"
#include "CrowdPersonality.h"

FCrowdLanePreference FCrowdLanePreference::FromPersonality(const FCrowdPersonality& Personality, const FCrowdFlowTuning& Flow,
	const FCrowdBeltTuning& Belts) {
	FCrowdLanePreference Preference{ Default() };
	Preference.bWalksOnBelts = Belts.WalksOnBelts(Personality.Pace, Personality.Patience);
	Preference.BlockedZones = Personality.GetBlockedZones();
	if (Personality.Defiance > 0.f) {
		Preference.AgainstFlowDetour = (1.f - FMath::Min(Personality.Defiance, 1.f)) * Flow.MaxAgainstFlowDetour;
	}
	return Preference;
}
