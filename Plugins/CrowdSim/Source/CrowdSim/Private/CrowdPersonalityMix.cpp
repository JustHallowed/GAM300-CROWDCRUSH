#include "CrowdPersonalityMix.h"

float CrowdPersonalityMix::Usable(float Weight) {
	return (FMath::IsFinite(Weight) && Weight > 0.f) ? Weight : 0.f;
}

float CrowdPersonalityMix::Total(TConstArrayView<float> Weights) {
	float Sum{};
	for (const float Weight : Weights) Sum += Usable(Weight);
	return Sum;
}

int32 CrowdPersonalityMix::Pick(TConstArrayView<float> Weights, float Unit) {
	const float Sum{ Total(Weights) };
	if (Sum <= 0.f) return INDEX_NONE;
	const float Target{ FMath::Clamp(Unit, 0.f, 1.f) * Sum };
	float Run{};
	int32 LastWithWeight{ INDEX_NONE };
	for (int32 Index{}; Index < Weights.Num(); ++Index) {
		const float Weight{ Usable(Weights[Index]) };
		if (Weight <= 0.f) continue;
		LastWithWeight = Index;
		Run += Weight;
		if (Target < Run) return Index;
	}
	// Unit of exactly 1 (or rounding): the last one that has a weight
	return LastWithWeight;
}

float CrowdPersonalityMix::ShareOf(TConstArrayView<float> Weights, int32 Index) {
	const float Sum{ Total(Weights) };
	if (Sum <= 0.f || !Weights.IsValidIndex(Index)) return 0.f;
	return Usable(Weights[Index]) / Sum;
}
