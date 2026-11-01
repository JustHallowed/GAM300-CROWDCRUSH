#include "CrowdPersonalityProfile.h"

namespace {
	float RollIn(const FFloatInterval& Range) { return FMath::Clamp(FMath::FRandRange(Range.Min, Range.Max), 0.f, 1.f); }
}

FCrowdPersonality UCrowdPersonalityProfile::Roll() const {
	FCrowdPersonality P;
	P.Pace = RollIn(Pace);
	P.Curiosity = RollIn(Curiosity);
	P.Sociability = RollIn(Sociability);
	P.Patience = RollIn(Patience);
	P.Nervousness = RollIn(Nervousness);
	return P;
}