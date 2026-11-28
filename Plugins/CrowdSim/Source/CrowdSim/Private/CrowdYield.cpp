#include "CrowdYield.h"
#include "CrowdPassing.h"

float CrowdYield::NeedOf(const FCrowdYieldTuning& Tuning, bool bDisabled, bool bHurried) {
	if (bDisabled) return FMath::Clamp(Tuning.NeedDisabled, 0.f, 1.f);
	return bHurried ? FMath::Clamp(Tuning.NeedHurried, 0.f, 1.f) : 0.f;
}

float CrowdYield::Consideration(const FCrowdYieldTuning& Tuning, float Patience, float Defiance) {
	const float ByPatience{ float(FMath::Clamp(CrowdTuning::ByTrait(Tuning.ConsiderationByPatience, Patience), 0., 1.)) };
	return ByPatience * (1.f - FMath::Clamp(Tuning.DefianceDamping, 0.f, 1.f) * FMath::Clamp(Defiance, 0.f, 1.f));
}

CrowdYield::FAsk CrowdYield::AskOf(const FVector& Forward, const FVector& Offset, float Reach, float HalfWidth) {
	FAsk Ask;
	const float Ahead{ float(FVector::DotProduct(Offset, Forward)) };
	const float Lateral{ float(FVector::DotProduct(Offset, CrowdPassing::LeftOf(Forward))) };
	Ask.Amount = CrowdPassing::Ask(Ahead, Lateral, Reach, HalfWidth);
	Ask.SideOfLine = Lateral > 0.f ? 1.f : (Lateral < 0.f ? -1.f : 0.f);
	return Ask;
}

FVector CrowdYield::SideAcceleration(const FCrowdYieldTuning& Tuning, const FVector& Forward, const FAsk& Ask, float Need, float Consideration, bool bPreferLeft) {
	if (Ask.Amount <= 0.f || Need <= 0.f || Consideration <= 0.f) return FVector::ZeroVector;
	// Away from the asker's line: to the side it is on, exactly in line to the preferred side
	const float Side{ Ask.SideOfLine != 0.f ? Ask.SideOfLine : (bPreferLeft ? 1.f : -1.f) };
	return CrowdPassing::LeftOf(Forward) * Side * (Tuning.MaxSideAccelerationCmPerSecond2 * Ask.Amount * Need * Consideration);
}
