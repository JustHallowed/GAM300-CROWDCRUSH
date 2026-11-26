#include "CrowdPersonalityProfile.h"
#include "Algo/Sort.h"
#include "AssetRegistry/IAssetRegistry.h"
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
	return Roll(FRandomStream(FMath::Rand32()));
}

FCrowdPersonality UCrowdPersonalityProfile::Roll(const FRandomStream& Random) const {
	FCrowdPersonality P;
	P.Pace = Pace.GetRandomValue(Random);
	P.Curiosity = Curiosity.GetRandomValue(Random);
	P.Sociability = Sociability.GetRandomValue(Random);
	P.Patience = Patience.GetRandomValue(Random);
	P.Nervousness = Nervousness.GetRandomValue(Random);
	P.Defiance = Defiance.GetRandomValue(Random);

	// m to cm
	P.WalkSpeed = Random.FRandRange(WalkSpeed.Min, WalkSpeed.Max) * 100.f;
	P.PersonalSpace = Random.FRandRange(PersonalSpace.Min, PersonalSpace.Max) * 100.f;
	// Drawn last and only when it can be: a profile without the chance rolls exactly as it did
	if (DisabledChance > 0.f) {
		P.bDisabled = Random.FRand() < DisabledChance;
		if (P.bDisabled) P.BlockedZones = BlockedZones;
	}
	return P;
}

FString UCrowdPersonalityProfile::GetDisplayName() const {
	if (!DisplayName.IsEmpty()) return DisplayName;
	FString Name{ GetName() };
	Name.RemoveFromStart(TEXT("PP_"));
	return Name;
}

TArray<TObjectPtr<UCrowdPersonalityProfile>> UCrowdPersonalityProfile::FindAll() {
	TArray<FAssetData> Assets;
	IAssetRegistry::GetChecked().GetAssetsByClass(StaticClass()->GetClassPathName(), Assets, true);
	TArray<TObjectPtr<UCrowdPersonalityProfile>> Profiles;
	for (const FAssetData& Asset : Assets) {
		if (UCrowdPersonalityProfile* Profile = Cast<UCrowdPersonalityProfile>(Asset.GetAsset())) {
			Profiles.Add(Profile);
		}
	}
	Algo::SortBy(Profiles, [](const TObjectPtr<UCrowdPersonalityProfile>& Profile) { return Profile->GetDisplayName(); });
	return Profiles;
}
