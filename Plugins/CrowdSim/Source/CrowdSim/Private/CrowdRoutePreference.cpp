#include "CrowdRoutePreference.h"
#include "CrowdAgentFragment.h"
#include "CrowdLanePreference.h"
#include "CrowdHurry.h"
#include "CrowdLaneSettings.h"
#include "CrowdLaneTuning.h"
#include "CrowdPersonality.h"

FCrowdRoutePreference FCrowdRoutePreference::FromPersonality(const FCrowdPersonality& Personality, float WalkSpeedCmPerSecond, int32 Seed, bool bInMayWalkOnBelts,
	const FCrowdRouteChoiceTuning& Tuning) {
	const float Hurry{ float(CrowdTuning::Hurry(Personality.Pace, Personality.Patience)) };
	FCrowdRoutePreference Preference;
	Preference.WalkSpeedCmPerSecond = FMath::Max(WalkSpeedCmPerSecond, 1.f);
	Preference.Seed = Seed;
	Preference.Defiance = FMath::Clamp(Personality.Defiance, 0.f, 1.f);
	Preference.bDisabled = Personality.bDisabled;
	Preference.BlockedZones = Personality.GetBlockedZones();
	Preference.bMayWalkOnBelts = bInMayWalkOnBelts;
	// Never below 0: the ranges are user-editable, and a negative weight would make a queue or a climb a reward
	const auto Weight = [](const FFloatInterval& Range, float Trait) { return float(FMath::Max(CrowdTuning::ByTrait(Range, Trait), 0.)); };
	Preference.TimeWeight = Weight(Tuning.TimeWeightByHurry, Hurry);
	Preference.WaitWeight = Weight(Tuning.WaitWeightByHurry, Hurry);
	Preference.EffortWeight = Weight(Tuning.EffortWeightByHurry, Hurry);
	Preference.CrowdWeight = Weight(Tuning.CrowdWeightByNervousness, Personality.Nervousness);
	Preference.PerceptionNoise = FMath::Min(Weight(Tuning.PerceptionNoiseByCuriosity, Personality.Curiosity), FCrowdRouteChoiceTuning::MaxPerceptionNoise);
	return Preference;
}

FCrowdRoutePreference FCrowdRoutePreference::FromAgent(const FCrowdAgentFragment& Crowd, float WalkSpeedCmPerSecond, const UCrowdLaneSettings& Settings) {
	// In a hurry on this step it weighs time and effort as the briefer, less patient agent it is now
	return FromEffectiveTraits(CrowdHurry::Effective(Settings.Hurry, Crowd.Personality, Crowd.DecisionSeed), WalkSpeedCmPerSecond, Crowd.DecisionSeed, Settings);
}

FCrowdRoutePreference FCrowdRoutePreference::FromEffectiveTraits(const FCrowdPersonality& Traits, float WalkSpeedCmPerSecond, int32 Seed, const UCrowdLaneSettings& Settings) {
	const FCrowdLanePreference LanePreference{ FCrowdLanePreference::FromPersonality(Traits, Settings.Flow, Settings.Belts) };
	return FromPersonality(Traits, WalkSpeedCmPerSecond, Seed, LanePreference.bWalksOnBelts, Settings.RouteChoice);
}
