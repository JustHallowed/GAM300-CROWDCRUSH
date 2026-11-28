#include "CrowdHesitate.h"

bool CrowdHesitate::IsInBand(float DistanceCm, const FCrowdHesitateTuning& Tuning) {
	return DistanceCm >= Tuning.BandCm.Min && DistanceCm <= Tuning.BandCm.Max;
}

float CrowdHesitate::Chance(const FCrowdHesitateTuning& Tuning, float Nervousness, float DensityPerM2, float DensityTolerance) {
	const double Base{ CrowdTuning::ByTrait(Tuning.ChanceByNervousness, Nervousness) };
	// How much of what it puts up with the crowd is (0..1): at the limit, the whole of CrowdChanceGain more
	const double CrowdShare{ FMath::Clamp(double(DensityPerM2) / FMath::Max(double(DensityTolerance), double(UE_KINDA_SMALL_NUMBER)), 0., 1.) };
	return float(FMath::Clamp(Base * (1. + double(Tuning.CrowdChanceGain) * CrowdShare), 0., 1.));
}

float CrowdHesitate::PauseSeconds(const FCrowdHesitateTuning& Tuning, float Nervousness, float Roll) {
	const double Centre{ CrowdTuning::ByTrait(Tuning.PauseSecondsByNervousness, Nervousness) };
	const double Variation{ FMath::Clamp(double(Tuning.PauseVariation), 0., 1.) };
	return float(FMath::Max(0., Centre * (1. + Variation * (2. * double(FMath::Clamp(Roll, 0.f, 1.f)) - 1.))));
}

CrowdHesitate::FDecision CrowdHesitate::Decide(const FCrowdHesitateTuning& Tuning, bool bAlreadyRolled, float DistanceCm, bool bAdmissible, float Nervousness,
	float DensityPerM2, float DensityTolerance, float ChanceRoll, float PauseRoll) {
	FDecision Decision;
	// Not looking: off, or this point already looked at, or too far or too near to be deciding (its look is still to come, or has no place here)
	if (!Tuning.bEnabled || bAlreadyRolled || !IsInBand(DistanceCm, Tuning)) return Decision;
	// This is its look at the point, whatever comes of it
	Decision.bRolled = true;
	// Nowhere it could stand, or sure of itself: it goes on
	if (!bAdmissible || ChanceRoll >= Chance(Tuning, Nervousness, DensityPerM2, DensityTolerance)) return Decision;
	Decision.bStops = true;
	Decision.PauseSeconds = PauseSeconds(Tuning, Nervousness, PauseRoll);
	return Decision;
}
