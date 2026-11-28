#include "CrowdHurry.h"
#include "CrowdAgentFragment.h"
#include "CrowdLaneSettings.h"
#include "CrowdRouteChoice.h"

namespace {
	// Tells the roll for hurrying apart from the other hashes of a decision seed (route choice's misjudging by zone id, hesitating by choice point). Salts are
	// not listed in one place: a new use of HashUnit on the decision seed picks its own
	constexpr int32 HurrySalt{ 0x68e31da4 };
}

bool CrowdHurry::IsHurried(const FCrowdHurryTuning& Tuning, const FCrowdPersonality& Personality, int32 DecisionSeed) {
	if (!Tuning.bEnabled) return false;
	const float Inclination{ float(CrowdTuning::ByTrait(Tuning.ChanceByHurry, float(CrowdTuning::Hurry(Personality.Pace, Personality.Patience)))) };
	return CrowdRouteChoice::HashUnit(DecisionSeed, HurrySalt) < double(Inclination);
}

FCrowdPersonality CrowdHurry::Effective(const FCrowdHurryTuning& Tuning, const FCrowdPersonality& Personality, int32 DecisionSeed) {
	if (!IsHurried(Tuning, Personality, DecisionSeed)) return Personality;
	FCrowdPersonality Hurried{ Personality };
	Hurried.Pace = FMath::Lerp(Personality.Pace, 1.f, FMath::Clamp(Tuning.PaceShareToOne, 0.f, 1.f));
	Hurried.Patience = Personality.Patience * (1.f - FMath::Clamp(Tuning.PatienceLossShare, 0.f, 1.f));
	return Hurried;
}

float CrowdHurry::SpeedFactor(const FCrowdHurryTuning& Tuning, float Pace) {
	return float(FMath::Max(CrowdTuning::ByTrait(Tuning.SpeedFactorByPace, Pace), 1.));
}

bool CrowdHurry::IsHurried(const FCrowdAgentFragment& Crowd) {
	return IsHurried(UCrowdLaneSettings::Get().Hurry, Crowd.Personality, Crowd.DecisionSeed);
}

FCrowdPersonality CrowdHurry::TraitsOf(const FCrowdAgentFragment& Crowd) {
	return Effective(UCrowdLaneSettings::Get().Hurry, Crowd.Personality, Crowd.DecisionSeed);
}
