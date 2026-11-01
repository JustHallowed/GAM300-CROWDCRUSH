#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "MassEntityConfigAsset.h"

class UScriptStruct;
class UWorld;

// Finds every DA_ Mass entity config once and gives access to their traits and live shared fragments
class FConfigStore {
public:
	struct FEntry {
		TStrongObjectPtr<UMassEntityConfigAsset> Config;
		FString Name;
	};

	// Adds configs not listed yet; existing entries are kept
	void Refresh();

	const TArray<FEntry>& GetEntries() const { return Entries; }

	template <typename T>
	const T* FindTrait(const FEntry& Entry) const { return Cast<T>(FindTraitOfClass(Entry, T::StaticClass())); }

	// Finds a struct property by name on the first trait of class T and returns a pointer to its value, or nullptr
	template<typename TTrait, typename TStruct>
	const TStruct* FindTraitProperty(const FEntry& Entry, const FName PropertyName) const {
		return static_cast<const TStruct*>(FindTraitPropertyImpl(Entry, TTrait::StaticClass(), PropertyName, TStruct::StaticStruct()));
	}

	template <typename T>
	static bool ApplySharedFragment(UWorld& World, const FEntry& Entry, const T& Value) { return ApplySharedFragmentImpl(World, Entry, T::StaticStruct(), &Value); }
private:
	static const UObject* FindTraitOfClass(const FEntry& Entry, const UClass* TraitClass);
	static const void* FindTraitPropertyImpl(const FEntry& Entry, const UClass* TraitClass, FName PropertyName, const UScriptStruct* Struct);
	static bool ApplySharedFragmentImpl(UWorld& World, const FEntry& Entry, const UScriptStruct* Struct, const void* Value);

	TArray<FEntry> Entries;
};