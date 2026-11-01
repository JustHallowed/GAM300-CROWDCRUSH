#include "ConfigStore.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/ARFilter.h"
#include "MassEntityTemplate.h"
#include "MassEntityTraitBase.h"
#include "UObject/UnrealType.h"

void FConfigStore::Refresh() {
	FAssetRegistryModule& AssetRegistryModule{ FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")) };

	FARFilter Filter;
	Filter.PackagePaths.Add(FName(TEXT("/Game/Mass/Config")));
	Filter.bRecursivePaths = true;
	Filter.ClassPaths.Add(UMassEntityConfigAsset::StaticClass()->GetClassPathName());

	TArray<FAssetData> Assets;
	AssetRegistryModule.Get().GetAssets(Filter, Assets);

	for (const auto& Asset : Assets) {
		const FString Name{ Asset.AssetName.ToString() };
		if (Entries.ContainsByPredicate([&](const FEntry& E) { return E.Name == Name; })) continue;

		auto* Config{ Cast<UMassEntityConfigAsset>(Asset.GetAsset()) };
		if (!Config) continue;

		FEntry Entry;
		Entry.Config = TStrongObjectPtr<UMassEntityConfigAsset>(Config);
		Entry.Name = Name;
		Entries.Add(MoveTemp(Entry));
	}

	Entries.Sort([](const FEntry& A, const FEntry& B) { return A.Name < B.Name;  });
}

const UObject* FConfigStore::FindTraitOfClass(const FEntry& Entry, const UClass* TraitClass) {
	for (const UMassEntityTraitBase* Trait : Entry.Config->GetConfig().GetTraits()) {
		if (Trait && Trait->IsA(TraitClass)) return Trait;
	}
	return nullptr;
}

const void* FConfigStore::FindTraitPropertyImpl(const FEntry& Entry, const UClass* TraitClass, FName PropertyName, const UScriptStruct* Struct) {
	for (const UMassEntityTraitBase* Trait : Entry.Config->GetConfig().GetTraits()) {
		if (!Trait || !Trait->IsA(TraitClass)) continue;

		const FStructProperty* Property{ CastField<FStructProperty>(Trait->GetClass()->FindPropertyByName(PropertyName)) };
		if (Property && Property->Struct == Struct) return Property->ContainerPtrToValuePtr<void>(Trait);
	}
	return nullptr;
}

bool FConfigStore::ApplySharedFragmentImpl(UWorld& World, const FEntry& Entry, const UScriptStruct* Struct, const void* Value) {
	// The cached template is what the spawner builds agents from; agents from it share this fragment instance
	const FMassEntityTemplate& Template{ Entry.Config->GetOrCreateEntityTemplate(World) };

	for (const auto& Shared : Template.GetSharedFragmentValues().GetConstSharedFragments()) {
		if (Shared.GetScriptStruct() != Struct) continue;

		Struct->CopyScriptStruct(const_cast<uint8*>(Shared.GetMemory()), Value);
		return true;
	}
	return false;
}