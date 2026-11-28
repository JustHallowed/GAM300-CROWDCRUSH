#include "CrowdPersonalityLibrary.h"
#include "Algo/Sort.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CrowdPersonalityFile.h"
#include "CrowdPersonalityProfile.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "SpawnerWaypoint.h"

DEFINE_LOG_CATEGORY_STATIC(LogCrowdPersonality, Log, All);

const TCHAR* UCrowdPersonalityLibrary::NewPersonalityName = TEXT("New personality");

namespace {
	/** SetFileOverride's files (tests) */
	struct FPersonalityFileOverride {
		FString TeamFile;
		FString UserFile;
		bool bSet = false;
	};

	FPersonalityFileOverride& GetFileOverride() {
		static FPersonalityFileOverride Override;
		return Override;
	}

	/** The team's file under the project's Content folder, next to the PP_* assets. Must match CrowdSim.Build.cs's RuntimeDependencies */
	constexpr const TCHAR* TeamFileInContent = TEXT("Mass/Config/Personalities/Personalities.json");

	void AddWarning(FString& Warnings, const FString& Warning) {
		UE_LOG(LogCrowdPersonality, Warning, TEXT("%s"), *Warning);
		Warnings += Warnings.IsEmpty() ? Warning : TEXT("\n") + Warning;
	}
}

UCrowdPersonalityLibrary* UCrowdPersonalityLibrary::Get(const UObject* WorldContext) {
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UCrowdPersonalityLibrary>() : nullptr;
}

FString UCrowdPersonalityLibrary::GetTeamFilePath() {
	const FPersonalityFileOverride& Override = GetFileOverride();
	if (Override.bSet) {
		return Override.TeamFile;
	}
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TeamFileInContent);
}

FString UCrowdPersonalityLibrary::GetSaveFilePath() {
	const FPersonalityFileOverride& Override = GetFileOverride();
	if (Override.bSet) {
		return Override.UserFile.IsEmpty() ? Override.TeamFile : Override.UserFile;
	}
	// As station layouts (FLayoutSaveLoad::GetLayoutDirectory): the team's file in the editor, the player's own in the game
	return GIsEditor ? GetTeamFilePath()
		: FPaths::ConvertRelativePathToFull(FString(FPlatformProcess::UserSettingsDir()) / TEXT("CrowdCrush/Personalities.json"));
}

void UCrowdPersonalityLibrary::SetFileOverride(const FString& TeamFile, const FString& UserFile) {
	FPersonalityFileOverride& Override = GetFileOverride();
	Override.TeamFile = TeamFile;
	Override.UserFile = UserFile;
	Override.bSet = !TeamFile.IsEmpty() || !UserFile.IsEmpty();
}

bool UCrowdPersonalityLibrary::HasFileOverride() {
	return GetFileOverride().bSet;
}

FGuid UCrowdPersonalityLibrary::GetAssetCopyId(const FSoftObjectPath& Asset) {
	// Any case: a path's case isn't kept the same everywhere (editor, cooked game)
	return FGuid::NewDeterministicGuid(Asset.ToString().ToLower());
}

bool UCrowdPersonalityLibrary::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCrowdPersonalityLibrary::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);
	// The editor scans assets in the background: a PIE started before it's done would get only some of the defaults
	// (the .exe's registry is loaded whole at startup)
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	if (AssetRegistry.IsLoadingAssets()) {
		AssetRegistry.WaitForCompletion();
	}
	LoadFromDisk();
}

void UCrowdPersonalityLibrary::Deinitialize() {
	// Edits not saved yet (a save that failed, or the window's last edit as the world ends: opening another station or the
	// map), tried once more so they aren't lost
	if (HasUnsavedChanges() && !bSaveBlocked) {
		LastSaveError.Reset();
		FString Error;
		SaveIfChanged(Error);
	}
	Super::Deinitialize();
}

void UCrowdPersonalityLibrary::LoadFromDisk() {
	IFileManager& FileManager = IFileManager::Get();
	const FString SavePath = GetSaveFilePath();
	const FString TeamPath = GetTeamFilePath();
	SaveFilePath = SavePath;	// Saved where it was read, whatever the paths are by then
	const bool bOwnCopy = SavePath != TeamPath;

	// A save cut short after the old file went and before the new one took its place: the new one, if it's whole
	const FString TempPath = FCrowdPersonalityFile::GetTempPath(SavePath);
	FCrowdPersonalityFile Interrupted;
	if (!FileManager.FileExists(*SavePath) && FCrowdPersonalityFile::Read(TempPath, Interrupted) == ECrowdPersonalityFileRead::Read) {
		FileManager.Move(*SavePath, *TempPath, false, true, false, true);
	}

	FCrowdPersonalityFile File;
	switch (FCrowdPersonalityFile::Read(SavePath, File)) {
	case ECrowdPersonalityFileRead::Newer:
		// This build could lose what it doesn't know: left as it is
		bSaveBlocked = true;
		AddWarning(LoadWarning, FString::Printf(TEXT("%s was saved by a newer version: not loaded, and edits aren't saved over it"), *SavePath));
		break;
	case ECrowdPersonalityFileRead::Unreadable:
		if (bOwnCopy) {
			// The player's own copy: set aside (not deleted: it may be mended by hand); the team's file starts it again
			const FString Aside = SavePath + FDateTime::Now().ToString(TEXT(".bad-%Y%m%d-%H%M%S"));
			bSaveBlocked = !FileManager.Move(*Aside, *SavePath, false, true, false, true);
			AddWarning(LoadWarning, bSaveBlocked
				? FString::Printf(TEXT("%s couldn't be read or set aside: edits aren't saved over it"), *SavePath)
				: FString::Printf(TEXT("%s couldn't be read: set aside as %s, the team's personalities are used"), *SavePath, *Aside));
		} else {
			// The team's file, in git: most likely a merge conflict, settled there, not by overwriting it
			bSaveBlocked = true;
			AddWarning(LoadWarning, FString::Printf(TEXT("%s couldn't be read (a git merge conflict?): the default personalities are used, and edits aren't saved over it until it's mended"), *SavePath));
		}
		File = FCrowdPersonalityFile();
		break;
	default:
		break;
	}

	// In the game, the team's file too: what a later build's team added, without touching what the player changed. Its
	// personalities the player's copy has (by id) or deleted are left out, and its deletions the copy already has
	if (bOwnCopy) {
		FCrowdPersonalityFile Team;
		const ECrowdPersonalityFileRead TeamRead = FCrowdPersonalityFile::Read(TeamPath, Team);
		if (TeamRead == ECrowdPersonalityFileRead::Read) {
			// By the ids themselves (any format); a team entry whose id can't be read is left out, or it would be added again
			// (with a new id) every time
			TSet<FGuid> Known;
			auto ParsedId = [](const FString& Text) {
				FGuid Id;
				return FGuid::Parse(Text, Id) ? Id : FGuid();
			};
			for (const FCrowdPersonalityFileEntry& Entry : File.Personalities) {
				Known.Add(ParsedId(Entry.Id));
			}
			for (const FCrowdPersonalityDeletion& Deletion : File.Deleted) {
				Known.Add(ParsedId(Deletion.Id));
			}
			for (const FCrowdPersonalityFileEntry& Entry : Team.Personalities) {
				const FGuid Id = ParsedId(Entry.Id);
				if (Id.IsValid() && !Known.Contains(Id)) {
					File.Personalities.Add(Entry);
				}
			}
			for (const FCrowdPersonalityDeletion& Deletion : Team.Deleted) {
				const FGuid Id = ParsedId(Deletion.Id);
				if (Id.IsValid() && !Known.Contains(Id)) {
					File.Deleted.Add(Deletion);
				}
			}
		} else if (TeamRead != ECrowdPersonalityFileRead::Missing) {
			AddWarning(LoadWarning, FString::Printf(TEXT("The team's personalities in %s couldn't be read"), *TeamPath));
		}
	}

	TArray<UCrowdPersonalityProfile*> Loaded;
	for (const FCrowdPersonalityFileEntry& Entry : File.Personalities) {
		UCrowdPersonalityProfile* Profile = NewObject<UCrowdPersonalityProfile>(this, NAME_None, RF_Transient);
		Entry.ToProfile(*Profile);
		Loaded.Add(Profile);
	}
	for (const FCrowdPersonalityDeletion& Deletion : File.Deleted) {
		FGuid Id;
		FGuid Replacement;
		if (FGuid::Parse(Deletion.Id, Id)) {
			Redirects.Add(Id, FGuid::Parse(Deletion.Replacement, Replacement) ? Replacement : FGuid());
		}
	}
	const bool bRepaired = AdoptLoaded(Loaded);
	AddMissingAssetCopies();
	SavedChangeCount = ChangeCount;
	FailedChangeCount = ChangeCount;
	// Repairs (new ids above all) are saved, so stations saved now refer to ids the file will have next time
	if (bRepaired && !bSaveBlocked) {
		MarkChanged();
	}
}

bool UCrowdPersonalityLibrary::AdoptLoaded(TConstArrayView<UCrowdPersonalityProfile*> Loaded) {
	bool bRepaired = false;
	TSet<FGuid> Ids;
	for (UCrowdPersonalityProfile* Profile : Loaded) {
		if (Profile->ClampValues()) {
			bRepaired = true;
			UE_LOG(LogCrowdPersonality, Warning, TEXT("Personality \"%s\": values out of range, clamped"), *Profile->DisplayName);
		}
		if (!Profile->Id.IsValid()) {
			Profile->Id = FGuid::NewGuid();
			bRepaired = true;
			UE_LOG(LogCrowdPersonality, Warning, TEXT("Personality \"%s\" had no id: given a new one"), *Profile->DisplayName);
		} else if (Ids.Contains(Profile->Id)) {
			const FGuid Repeated = Profile->Id;
			Profile->Id = FGuid::NewGuid();
			bRepaired = true;
			UE_LOG(LogCrowdPersonality, Warning, TEXT("Personality \"%s\" repeats the id %s of an earlier one: given a new id"),
				*Profile->DisplayName, *Repeated.ToString(EGuidFormats::DigitsWithHyphens));
		}
		Ids.Add(Profile->Id);
	}
	bRepaired |= RepairNames(Loaded);
	Profiles = Loaded;
	return bRepaired;
}

void UCrowdPersonalityLibrary::AddMissingAssetCopies() {
	for (const UCrowdPersonalityProfile* Asset : UCrowdPersonalityProfile::FindAll()) {
		const FSoftObjectPath AssetPath(Asset);
		const FGuid Id = GetAssetCopyId(AssetPath);
		// Kept as it is if it has its copy (maybe edited), or its copy was deleted on purpose
		if (FindById(Id) || Redirects.Contains(Id) || FindCopyOfAsset(AssetPath)) {
			continue;
		}
		UCrowdPersonalityProfile* Copy = NewObject<UCrowdPersonalityProfile>(this, NAME_None, RF_Transient);
		Copy->Id = Id;
		Copy->CopyValuesFrom(*Asset);
		Copy->SourceAsset = AssetPath;
		Copy->DisplayName = MakeUniqueName(Asset->GetDisplayName());
		Profiles.Add(Copy);
	}
}

FCrowdPersonalityFile UCrowdPersonalityLibrary::MakeFile() const {
	FCrowdPersonalityFile File;
	for (const UCrowdPersonalityProfile* Profile : GetAll()) {
		File.Personalities.Add(FCrowdPersonalityFileEntry::FromProfile(*Profile));
	}
	for (const TPair<FGuid, FGuid>& Redirect : Redirects) {
		FCrowdPersonalityDeletion& Deletion = File.Deleted.AddDefaulted_GetRef();
		Deletion.Id = Redirect.Key.ToString(EGuidFormats::DigitsWithHyphens);
		Deletion.Replacement = Redirect.Value.IsValid() ? Redirect.Value.ToString(EGuidFormats::DigitsWithHyphens) : FString();
	}
	Algo::SortBy(File.Deleted, &FCrowdPersonalityDeletion::Id);	// The same order every save: small diffs in git
	return File;
}

bool UCrowdPersonalityLibrary::SaveIfChanged(FString& OutError) {
	if (!HasUnsavedChanges()) {
		return true;
	}
	// Failed with these very changes: not tried again (every frame) until there's a new one
	if (ChangeCount == FailedChangeCount && !LastSaveError.IsEmpty()) {
		OutError = LastSaveError;
		return false;
	}
	const FString& Path = SaveFilePath;
	const bool bSaved = !bSaveBlocked && MakeFile().Write(Path, OutError);
	if (bSaveBlocked) {
		OutError = FString::Printf(TEXT("%s wasn't loaded (see the log), so it isn't saved over"), *Path);
	}
	if (bSaved) {
		SavedChangeCount = ChangeCount;
		LastSaveError.Reset();
	} else {
		FailedChangeCount = ChangeCount;
		LastSaveError = OutError;
		UE_LOG(LogCrowdPersonality, Error, TEXT("Personalities not saved: %s"), *OutError);
	}
	return bSaved;
}

TArray<UCrowdPersonalityProfile*> UCrowdPersonalityLibrary::GetAll() const {
	TArray<UCrowdPersonalityProfile*> All(Profiles);
	Algo::SortBy(All, [](const UCrowdPersonalityProfile* Profile) { return Profile->GetDisplayName(); });
	return All;
}

UCrowdPersonalityProfile* UCrowdPersonalityLibrary::FindById(const FGuid& Id) const {
	if (!Id.IsValid()) {
		return nullptr;
	}
	const TObjectPtr<UCrowdPersonalityProfile>* Found = Profiles.FindByPredicate([&Id](const UCrowdPersonalityProfile* Profile) { return Profile->Id == Id; });
	return Found ? Found->Get() : nullptr;
}

UCrowdPersonalityProfile* UCrowdPersonalityLibrary::ResolveId(const FGuid& Id, bool& bOutDeleted) const {
	bOutDeleted = false;
	FGuid Current = Id;
	for (int32 Hop = 0; Hop <= Redirects.Num(); ++Hop) {
		UCrowdPersonalityProfile* Found = FindById(Current);
		if (Found) {
			return Found;
		}
		const FGuid* Next = Redirects.Find(Current);
		if (!Next) {
			return nullptr;
		}
		bOutDeleted = true;
		Current = *Next;
	}
	return nullptr;
}

UCrowdPersonalityProfile* UCrowdPersonalityLibrary::ResolveAsset(const FSoftObjectPath& Asset, bool& bOutDeleted, bool bAllowAsset) const {
	bOutDeleted = false;
	if (Asset.IsNull()) {
		return nullptr;
	}
	UCrowdPersonalityProfile* Profile = ResolveId(GetAssetCopyId(Asset), bOutDeleted);
	if (Profile || bOutDeleted) {
		return Profile;
	}
	Profile = FindCopyOfAsset(Asset);
	return Profile || !bAllowAsset ? Profile : Cast<UCrowdPersonalityProfile>(Asset.TryLoad());
}

UCrowdPersonalityProfile* UCrowdPersonalityLibrary::ResolveSaved(const FString& SavedId, const FString& SavedName, const FString& SavedAsset,
	const FString& SpawnerLabel) const {
	const FString Name = SavedName.TrimStartAndEnd();
	const FSoftObjectPath Asset(SavedAsset.TrimStartAndEnd());
	if (SavedId.IsEmpty() && Name.IsEmpty() && Asset.IsNull()) {
		return nullptr;	// Saved with none
	}
	auto WarnDeleted = [&](const UCrowdPersonalityProfile* Given) {
		UE_LOG(LogCrowdPersonality, Warning, TEXT("Spawner %s: its personality \"%s\" was deleted, %s"), *SpawnerLabel,
			Name.IsEmpty() ? *Asset.GetAssetName() : *Name,
			Given ? *FString::Printf(TEXT("given \"%s\" instead"), *Given->GetDisplayName()) : TEXT("it has none"));
	};
	FGuid Id;
	const bool bHasId = FGuid::Parse(SavedId, Id) && Id.IsValid();
	bool bDeleted = false;
	if (!bHasId && Name.IsEmpty()) {
		// A version 13 station (or an asset held instead of a copy): by asset, the asset itself if it never had a copy
		UCrowdPersonalityProfile* Profile = ResolveAsset(Asset, bDeleted, /*bAllowAsset*/ true);
		if (bDeleted) {
			WarnDeleted(Profile);
		} else if (!Profile) {
			UE_LOG(LogCrowdPersonality, Warning, TEXT("Spawner %s: personality %s not found or not a personality profile, it has none"),
				*SpawnerLabel, *Asset.ToString());
		}
		return Profile;
	}
	UCrowdPersonalityProfile* Profile = bHasId ? ResolveId(Id, bDeleted) : nullptr;
	if (bDeleted) {
		WarnDeleted(Profile);
	}
	if (Profile || bDeleted) {
		return Profile;
	}
	// An id the library doesn't have (the file was lost, or the station came from elsewhere), or none at all (a merge): by
	// name first when it had an id (its own personality), by asset first when it didn't
	bool bAssetDeleted = false;
	UCrowdPersonalityProfile* ByName = Name.IsEmpty() ? nullptr : FindByName(Name);
	UCrowdPersonalityProfile* ByAsset = ResolveAsset(Asset, bAssetDeleted, /*bAllowAsset*/ false);
	Profile = bHasId ? (ByName ? ByName : ByAsset) : (ByAsset ? ByAsset : ByName);
	UE_LOG(LogCrowdPersonality, Warning, TEXT("Spawner %s: personality %s (\"%s\") isn't in the shared personalities, %s"), *SpawnerLabel,
		SavedId.IsEmpty() ? TEXT("with no id") : *SavedId, *Name,
		Profile ? *FString::Printf(TEXT("given \"%s\" by its %s"), *Profile->GetDisplayName(), Profile == ByName ? TEXT("name") : TEXT("asset"))
			: TEXT("it has none"));
	return Profile;
}

UCrowdPersonalityProfile* UCrowdPersonalityLibrary::FindByName(const FString& Name) const {
	const FString Trimmed = Name.TrimStartAndEnd();
	const TObjectPtr<UCrowdPersonalityProfile>* Found = Profiles.FindByPredicate([&Trimmed](const UCrowdPersonalityProfile* Profile) {
		return Profile->IsNamed(Trimmed);
	});
	return Found ? Found->Get() : nullptr;
}

UCrowdPersonalityProfile* UCrowdPersonalityLibrary::FindCopyOfAsset(const FSoftObjectPath& Asset) const {
	if (Asset.IsNull()) {
		return nullptr;
	}
	// Its own copy first; another made from it (a duplicate, or a copy from a file older than fixed ids) otherwise
	UCrowdPersonalityProfile* Own = FindById(GetAssetCopyId(Asset));
	if (Own) {
		return Own;
	}
	const TObjectPtr<UCrowdPersonalityProfile>* Found = Profiles.FindByPredicate([&Asset](const UCrowdPersonalityProfile* Profile) { return Profile->SourceAsset == Asset; });
	return Found ? Found->Get() : nullptr;
}

UCrowdPersonalityProfile* UCrowdPersonalityLibrary::FindCopyOfAssetOrAsset(const FSoftObjectPath& Asset) const {
	UCrowdPersonalityProfile* Copy = FindCopyOfAsset(Asset);
	return Copy ? Copy : Cast<UCrowdPersonalityProfile>(Asset.TryLoad());
}

UCrowdPersonalityProfile* UCrowdPersonalityLibrary::MakeProfile() {
	// Transient: saved in the shared personality file, never as assets
	UCrowdPersonalityProfile* Profile = NewObject<UCrowdPersonalityProfile>(this, NAME_None, RF_Transient);
	Profile->Id = FGuid::NewGuid();
	return Profile;
}

UCrowdPersonalityProfile* UCrowdPersonalityLibrary::Create() {
	UCrowdPersonalityProfile* Profile = MakeProfile();
	Profile->DisplayName = MakeUniqueName(NewPersonalityName);
	Profiles.Add(Profile);
	MarkChanged();
	return Profile;
}

UCrowdPersonalityProfile* UCrowdPersonalityLibrary::Duplicate(const UCrowdPersonalityProfile& Source) {
	UCrowdPersonalityProfile* Profile = MakeProfile();
	Profile->CopyValuesFrom(Source);
	// A copy of a copy keeps its asset; a copy of an asset itself is made from that asset
	Profile->SourceAsset = Source.IsLibraryCopy() ? Source.SourceAsset : FSoftObjectPath(&Source);
	Profile->DisplayName = MakeUniqueName(Source.GetDisplayName() + TEXT(" copy"));
	Profiles.Add(Profile);
	MarkChanged();
	return Profile;
}

bool UCrowdPersonalityLibrary::RenamePersonality(UCrowdPersonalityProfile& Profile, const FString& NewName) {
	const FString Trimmed = NewName.TrimStartAndEnd().Left(MaxNameLength).TrimEnd();
	if (Trimmed.IsEmpty() || IsNameTaken(Trimmed, &Profile)) {
		return false;
	}
	Profile.DisplayName = Trimmed;
	MarkChanged();
	return true;
}

int32 UCrowdPersonalityLibrary::Delete(UCrowdPersonalityProfile& Profile, UCrowdPersonalityProfile* Replacement) {
	if (Replacement == &Profile) {
		Replacement = nullptr;
	}
	const TArray<ASpawnerWaypoint*> Users = FindUsers(Profile);
	for (ASpawnerWaypoint* Spawner : Users) {
		if (Spawner->personality == &Profile) {
			Spawner->personality = Replacement;
		}
		// In a mix: its share goes to the replacement (added to the replacement's own if it's in the mix too), or is dropped
		TArray<FPersonalityMixEntry>& Mix = Spawner->personalityMix;
		const int32 Index = Mix.IndexOfByPredicate([&Profile](const FPersonalityMixEntry& Entry) { return Entry.Profile == &Profile; });
		if (Index != INDEX_NONE) {
			FPersonalityMixEntry* Existing = Replacement ? Mix.FindByPredicate([Replacement](const FPersonalityMixEntry& Entry) { return Entry.Profile == Replacement; }) : nullptr;
			if (Existing) {
				Existing->Weight = FMath::Min(Existing->Weight + Mix[Index].Weight, 100.f);
			}
			if (Replacement && !Existing) {
				Mix[Index].Profile = Replacement;
			} else {
				Mix.RemoveAt(Index);
			}
		}
	}
	Profiles.Remove(&Profile);
	// Remembered in the file: stations not open now get the replacement when they're next loaded (ResolveSaved)
	Redirects.Add(Profile.Id, Replacement ? Replacement->Id : FGuid());
	// Kept (unlisted) for the agents it already spawned, which still point at it, and for the replay (GetOrMakeStandIn)
	StandIns.AddUnique(&Profile);
	MarkChanged();
	return Users.Num();
}

bool UCrowdPersonalityLibrary::ResetToSource(UCrowdPersonalityProfile& Profile) {
	const UCrowdPersonalityProfile* Asset = Cast<UCrowdPersonalityProfile>(Profile.SourceAsset.TryLoad());
	if (!Asset) {
		return false;
	}
	Profile.CopyValuesFrom(*Asset);
	MarkChanged();
	return true;
}

FString UCrowdPersonalityLibrary::NumberedName(const FString& Base, TFunctionRef<bool(const FString&)> IsTaken) {
	FString Name = Base;
	for (int32 Suffix = 2; IsTaken(Name); ++Suffix) {
		Name = FString::Printf(TEXT("%s %d"), *Base, Suffix);
	}
	return Name;
}

bool UCrowdPersonalityLibrary::RepairNames(TConstArrayView<UCrowdPersonalityProfile*> List) {
	bool bChanged = false;
	TSet<FString> Names;	// Lower case, trimmed
	for (UCrowdPersonalityProfile* Profile : List) {
		// DisplayName, not GetDisplayName: an empty one would show the object's own name, different every session
		const FString Trimmed = Profile->DisplayName.TrimStartAndEnd();
		const FString Cut = Trimmed.Left(MaxNameLength).TrimEnd();
		const FString Name = NumberedName(Cut.IsEmpty() ? FString(NewPersonalityName) : Cut, [&Names](const FString& Candidate) {
			return Names.Contains(Candidate.ToLower());
		});
		if (!Name.Equals(Profile->DisplayName)) {
			bChanged = true;
			if (!Name.Equals(Trimmed)) {
				UE_LOG(LogCrowdPersonality, Warning, TEXT("Personality name \"%s\" was empty, too long or repeated: renamed \"%s\""), *Profile->DisplayName, *Name);
			}
		}
		Profile->DisplayName = Name;
		Names.Add(Name.ToLower());
	}
	return bChanged;
}

FString UCrowdPersonalityLibrary::MakeUniqueName(const FString& Wanted, const UCrowdPersonalityProfile* Ignore) const {
	FString Base = Wanted.TrimStartAndEnd().Left(MaxNameLength).TrimEnd();
	if (Base.IsEmpty()) {
		Base = NewPersonalityName;
	}
	return NumberedName(Base, [this, Ignore](const FString& Candidate) { return IsNameTaken(Candidate, Ignore); });
}

bool UCrowdPersonalityLibrary::IsNameTaken(const FString& TrimmedName, const UCrowdPersonalityProfile* Ignore) const {
	return Profiles.ContainsByPredicate([&TrimmedName, Ignore](const UCrowdPersonalityProfile* Profile) {
		return Profile != Ignore && Profile->IsNamed(TrimmedName);
	});
}

UCrowdPersonalityProfile* UCrowdPersonalityLibrary::GetOrMakeStandIn(const FGuid& Id, const FString& Name, const FLinearColor& Color) {
	const TObjectPtr<UCrowdPersonalityProfile>* Found = StandIns.FindByPredicate([&Id](const UCrowdPersonalityProfile* Profile) { return Profile->Id == Id; });
	if (Found) {
		return Found->Get();
	}
	UCrowdPersonalityProfile* StandIn = NewObject<UCrowdPersonalityProfile>(this, NAME_None, RF_Transient);
	StandIn->Id = Id;
	StandIn->DisplayName = Name;
	StandIn->DebugColor = Color;
	StandIns.Add(StandIn);
	return StandIn;
}

bool UCrowdPersonalityLibrary::ShouldWarnMissing(const FGuid& Id) {
	bool bAlreadyWarned = false;
	WarnedMissing.Add(Id, &bAlreadyWarned);
	return !bAlreadyWarned;
}

TArray<ASpawnerWaypoint*> UCrowdPersonalityLibrary::FindUsers(const UCrowdPersonalityProfile& Profile) const {
	TArray<ASpawnerWaypoint*> Users;
	UWorld* World = GetWorld();
	if (!World) {
		return Users;
	}
	for (TActorIterator<ASpawnerWaypoint> It(World); It; ++It) {
		// Its one personality, or one of its mix's
		if (It->personality == &Profile || It->personalityMix.ContainsByPredicate([&Profile](const FPersonalityMixEntry& Entry) { return Entry.Profile == &Profile; })) {
			Users.Add(*It);
		}
	}
	return Users;
}
