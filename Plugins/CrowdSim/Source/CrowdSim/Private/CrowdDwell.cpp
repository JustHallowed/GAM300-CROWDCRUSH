#include "CrowdDwell.h"

namespace {
	// Smallest divisor the judging allows: a tuning of 0 must not divide by zero
	constexpr float MinDivisor{ UE_KINDA_SMALL_NUMBER };
}

CrowdDwell::FWeights CrowdDwell::WeightsFor(const FCrowdDwellTuning& Tuning, float Curiosity, float Pace, float Patience) {
	FWeights Weights;
	Weights.Wall = Tuning.WallWeight;
	Weights.Density = Tuning.DensityWeight;
	// The hurried won't go far to stand
	Weights.Walk = float(CrowdTuning::ByTrait(Tuning.WalkWeightByHurry, float(CrowdTuning::Hurry(Pace, Patience))));
	Weights.DensityTolerance = float(CrowdTuning::ByTrait(Tuning.DensityToleranceByPatience, Patience));
	Weights.ReachCm = float(CrowdTuning::ByTrait(Tuning.ReachByCuriosity, Curiosity));
	return Weights;
}

bool CrowdDwell::IsAdmissible(const FSpotFacts& Facts, const FWeights& Weights, const FCrowdDwellTuning& Tuning) {
	return Facts.ClearCm >= Tuning.KeepClearCm && Facts.DensityPerM2 <= Weights.DensityTolerance;
}

float CrowdDwell::Score(const FSpotFacts& Facts, const FWeights& Weights, const FCrowdDwellTuning& Tuning) {
	// The wall's appeal: all of it within WallComfortCm, none from WallReachCm out (and none where no wall is near)
	const float WallSpan{ FMath::Max(Tuning.WallReachCm - Tuning.WallComfortCm, MinDivisor) };
	const float WallAppeal{ 1.f - FMath::Clamp((Facts.WallCm - Tuning.WallComfortCm) / WallSpan, 0.f, 1.f) };
	// How near the crowd it puts up with, and how far the walk is against how far it looks
	const float Crowd{ FMath::Clamp(Facts.DensityPerM2 / FMath::Max(Weights.DensityTolerance, MinDivisor), 0.f, 1.f) };
	const float Walk{ FMath::Clamp(Facts.DistanceCm / FMath::Max(Weights.ReachCm, MinDivisor), 0.f, 1.f) };
	return Weights.Wall * WallAppeal - Weights.Density * Crowd - Weights.Walk * Walk;
}

int32 CrowdDwell::Choose(TConstArrayView<float> Scores, float Tolerance, float Roll) {
	float Best{ NotAPlace };
	for (const float Value : Scores) Best = FMath::Max(Best, Value);
	if (Best <= NotAPlace) return INDEX_NONE;
	// As good as the best: within Tolerance of its score
	const float Within{ FMath::Max(Tolerance, 0.f) };
	TArray<int32, TInlineAllocator<16>> Good;
	for (int32 i{}; i < Scores.Num(); ++i) {
		if (Scores[i] > NotAPlace && Scores[i] >= Best - Within) Good.Add(i);
	}
	return Good[FMath::Min(int32(FMath::Clamp(Roll, 0.f, 1.f) * float(Good.Num())), Good.Num() - 1)];
}

float CrowdDwell::StaySeconds(const FCrowdDwellTuning& Tuning, float Patience, float Roll) {
	const double Centre{ CrowdTuning::ByTrait(Tuning.StaySecondsByPatience, Patience) };
	const double Variation{ FMath::Clamp(double(Tuning.StayVariation), 0., 1.) };
	return float(FMath::Max(0., Centre * (1. + Variation * (2. * double(FMath::Clamp(Roll, 0.f, 1.f)) - 1.))));
}

float CrowdDwell::WalkSpeed(const FCrowdDwellTuning& Tuning, float Pace, float WalkSpeedCmPerSecond) {
	return float(double(WalkSpeedCmPerSecond) * CrowdTuning::ByTrait(Tuning.WalkSpeedShareByPace, Pace));
}

bool CrowdDwell::ShouldMoveOn(const FSpotFacts& Here, const FWeights& Weights, const FCrowdDwellTuning& Tuning) {
	return Here.ClearCm < Tuning.KeepClearCm || Here.DensityPerM2 > Weights.DensityTolerance * (1.f + FMath::Max(Tuning.DensityLeaveMargin, 0.f));
}

FVector2D CrowdDwell::CandidateOffset(float AngleRoll, float DistanceRoll, float ReachCm) {
	// The square root makes the places uniform over the disc, not crowded at its centre
	const float Angle{ FMath::Clamp(AngleRoll, 0.f, 1.f) * UE_TWO_PI };
	const float Distance{ FMath::Sqrt(FMath::Clamp(DistanceRoll, 0.f, 1.f)) * FMath::Max(ReachCm, 0.f) };
	return FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Distance;
}

CrowdDwell::EDecision CrowdDwell::Decide(int32 Chosen, float DistanceCm, float ArriveCm) {
	if (Chosen == INDEX_NONE) return EDecision::Nowhere;
	return DistanceCm <= ArriveCm ? EDecision::Pause : EDecision::Walk;
}
