#include "CrowdPersonalityProfile.h"
#include "UObject/PropertyTag.h"

bool FCrowdFloatRange::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot) {
	static const FName NAME_FloatInterval{ TEXT("FloatInterval") };
	if (!Tag.GetType().IsStruct(NAME_FloatInterval)) return false;

	FFloatInterval Interval;
	TBaseStructure<FFloatInterval>::Get()->SerializeItem(Slot, &Interval, nullptr);
	Min = FMath::Clamp(Interval.Min, 0.f, 1.f);
	Max = FMath::Clamp(Interval.Max, 0.f, 1.f);
	return true;
}

FCrowdPersonality UCrowdPersonalityProfile::Roll() const {
	FCrowdPersonality P;
	P.Pace = Pace.GetRandomValue();
	P.Curiosity = Curiosity.GetRandomValue();
	P.Sociability = Sociability.GetRandomValue();
	P.Patience = Patience.GetRandomValue();
	P.Nervousness = Nervousness.GetRandomValue();
	P.Defiance = Defiance.GetRandomValue();

	// m to cm
	P.WalkSpeed = FMath::FRandRange(WalkSpeed.Min, WalkSpeed.Max) * 100.f;
	P.PersonalSpace = FMath::FRandRange(PersonalSpace.Min, PersonalSpace.Max) * 100.f;
	return P;
}

FString UCrowdPersonalityProfile::GetDisplayName() const {
	if (!DisplayName.IsEmpty()) return DisplayName;
	FString Name{ GetName() };
	Name.RemoveFromStart(TEXT("PP_"));
	return Name;
}
