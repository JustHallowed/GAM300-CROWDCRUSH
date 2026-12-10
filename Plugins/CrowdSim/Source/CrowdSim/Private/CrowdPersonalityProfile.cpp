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

FCrowdPersonality UCrowdPersonalityProfile::Typical(bool bDisabled) const {
	const auto Middle = [](float Min, float Max) { return (Min + Max) * 0.5f; };
	FCrowdPersonality P;
	P.Pace = Middle(Pace.Min, Pace.Max);
	P.Curiosity = Middle(Curiosity.Min, Curiosity.Max);
	P.Sociability = Middle(Sociability.Min, Sociability.Max);
	P.Patience = Middle(Patience.Min, Patience.Max);
	P.Nervousness = Middle(Nervousness.Min, Nervousness.Max);
	P.Defiance = Middle(Defiance.Min, Defiance.Max);
	// m to cm
	P.WalkSpeed = Middle(WalkSpeed.Min, WalkSpeed.Max) * 100.f;
	P.PersonalSpace = Middle(PersonalSpace.Min, PersonalSpace.Max) * 100.f;
	P.bDisabled = bDisabled;
	if (bDisabled) P.BlockedZones = BlockedZones;
	return P;
}

TArray<FProperty*> UCrowdPersonalityProfile::GetValueProperties() {
	TArray<FProperty*> Properties;
	for (TFieldIterator<FProperty> It(StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It) {
		// Property flags, unlike categories, are there in the .exe too
		if (It->HasAnyPropertyFlags(CPF_Edit) && It->GetFName() != GET_MEMBER_NAME_CHECKED(UCrowdPersonalityProfile, DisplayName)) {
			Properties.Add(*It);
		}
	}
	return Properties;
}

TArray<FStructProperty*> UCrowdPersonalityProfile::GetTraitProperties() {
	TArray<FStructProperty*> Traits;
	for (FProperty* Property : GetValueProperties()) {
		FStructProperty* StructProperty = CastField<FStructProperty>(Property);
		if (StructProperty && StructProperty->Struct == FCrowdFloatRange::StaticStruct()) {
			Traits.Add(StructProperty);
		}
	}
	return Traits;
}

void UCrowdPersonalityProfile::CopyValuesFrom(const UCrowdPersonalityProfile& Other) {
	for (const FProperty* Property : GetValueProperties()) {
		Property->CopyCompleteValue_InContainer(this, &Other);
	}
}

namespace {
	/** True if it changed */
	template<typename RangeType>
	bool ClampRange(RangeType& Range, float Lowest, float Highest) {
		const RangeType Before = Range;
		Range.Min = FMath::Clamp(Range.Min, Lowest, Highest);
		Range.Max = FMath::Clamp(Range.Max, Lowest, Highest);
		if (Range.Min > Range.Max) {
			Swap(Range.Min, Range.Max);
		}
		return Range.Min != Before.Min || Range.Max != Before.Max;
	}
}

bool UCrowdPersonalityProfile::ClampValues() {
	bool bChanged = false;
	for (const FStructProperty* Trait : GetTraitProperties()) {
		bChanged |= ClampRange(*Trait->ContainerPtrToValuePtr<FCrowdFloatRange>(this), 0.f, 1.f);
	}
	bChanged |= ClampRange(WalkSpeed, MinWalkSpeed, MaxWalkSpeed);
	bChanged |= ClampRange(PersonalSpace, MinPersonalSpace, MaxPersonalSpace);
	const float Chance = FMath::IsFinite(DisabledChance) ? FMath::Clamp(DisabledChance, 0.f, 1.f) : 0.f;
	if (Chance != DisabledChance) {
		DisabledChance = Chance;
		bChanged = true;
	}
	// Only the kinds of zone there are (a file's unknown bits dropped)
	const uint8 KnownZones = uint8(ECrowdZoneKind::StandardGate | ECrowdZoneKind::Escalator);
	if ((BlockedZones & ~KnownZones) != 0) {
		BlockedZones &= KnownZones;
		bChanged = true;
	}
	return bChanged;
}

bool UCrowdPersonalityProfile::IsNamed(const FString& Name) const {
	return DisplayName.TrimStartAndEnd().Equals(Name.TrimStartAndEnd(), ESearchCase::IgnoreCase);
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
