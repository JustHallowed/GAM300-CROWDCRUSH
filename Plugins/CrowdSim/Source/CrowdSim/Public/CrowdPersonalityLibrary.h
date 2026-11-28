#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdPersonalityLibrary.generated.h"

class ASpawnerWaypoint;
class UCrowdPersonalityProfile;
struct FCrowdPersonalityFile;

/**
 * The personalities every station shares: copies of UCrowdPersonalityProfile edited at runtime (Edit -> Personalities...
 * in the layout editor) and saved in one shared file next to the PP_* assets (GetSaveFilePath), not in station layouts.
 * Stations only refer to them by id. The PP_* assets themselves are never changed (cooked, read-only content in the .exe):
 * each gets a copy with a fixed id made from its path (GetAssetCopyId), added when the file doesn't have it yet (a new
 * asset), unless it was deleted.
 *
 * Each personality has a stable Id (UCrowdPersonalityProfile::Id) that layouts, undo and the replay refer to; names are
 * unique (trimmed, any case) only so the lists read well. Spawners hold the personalities themselves
 * (ASpawnerWaypoint::personality): Delete re-points the spawners using one. A deletion is remembered in the file, so a
 * station not open at the time gets the replacement when it's next loaded (ResolveSaved).
 *
 * The list is read once, when the world starts (LoadFromDisk); loading a station never changes it. Edits mark it changed;
 * SaveIfChanged writes the file (the layout editor calls it once an edit is finished, and the library once more when the
 * world ends), safely: a new file takes the old one's place only once it's fully written (FCrowdPersonalityFile::Write).
 */
UCLASS()
class CROWDSIM_API UCrowdPersonalityLibrary : public UWorldSubsystem {
	GENERATED_BODY()

public:
	static UCrowdPersonalityLibrary* Get(const UObject* WorldContext);

	// Every personality, sorted by name
	TArray<UCrowdPersonalityProfile*> GetAll() const;

	UCrowdPersonalityProfile* FindById(const FGuid& Id) const;

	/**
	 * The personality with this id, or for a deleted one the personality its spawners were given instead (Delete's
	 * Replacement, followed through later deletes; remembered in the file). bOutDeleted: it was deleted (null: given none,
	 * or its replacement is gone too). How each kind of reference is resolved, and why they differ:
	 * - a station's spawner (ResolveSaved): id, a deletion's replacement, then by name, then by asset (ResolveAsset);
	 * - an undo / copy / layout-track state (FLayoutObjectState::FindPersonality): id, a deletion's replacement, then by
	 *   asset; no name (states don't keep one);
	 * - a recorded agent (CrowdReplay::ResolveRecordedProfile): id, else a stand-in with its recorded name and colour,
	 *   never a deletion's replacement: the agent really was that personality.
	 */
	UCrowdPersonalityProfile* ResolveId(const FGuid& Id, bool& bOutDeleted) const;

	/**
	 * What a reference naming only a PP_* asset gets (a version 13 station, a level's spawner, an older layout replay
	 * track's state; not the crowd replay, see ResolveId): the asset's own copy (its fixed id), or what that copy's deletion gave its spawners (bOutDeleted), else
	 * another copy made from it, else (bAllowAsset) the asset itself
	 */
	UCrowdPersonalityProfile* ResolveAsset(const FSoftObjectPath& Asset, bool& bOutDeleted, bool bAllowAsset) const;

	// Trimmed, any case
	UCrowdPersonalityProfile* FindByName(const FString& Name) const;

	// The copy made from this PP_* asset (its own, with the fixed id, first), or null (none, or deleted). Ignores what a
	// deletion gave its spawners: see ResolveAsset
	UCrowdPersonalityProfile* FindCopyOfAsset(const FSoftObjectPath& Asset) const;

	// FindCopyOfAsset, else the asset itself (loaded): what a recorded agent made from that asset was (the replay)
	UCrowdPersonalityProfile* FindCopyOfAssetOrAsset(const FSoftObjectPath& Asset) const;

	/**
	 * A station's spawner's personality as its layout saved it: PersonalityId, the personality's name, and its PP_* asset
	 * (a version 13 layout has only the asset). By id, a deleted one's replacement (or none), with a warning; an id the
	 * library doesn't have (the file was lost, or the station came from elsewhere): by name, else by asset, with a warning;
	 * no id: by asset (ResolveAsset, the asset itself if it has no copy), else by name. The same result every time it's
	 * loaded until the station is saved with it; changes nothing. SpawnerLabel names it in warnings
	 */
	UCrowdPersonalityProfile* ResolveSaved(const FString& SavedId, const FString& SavedName, const FString& SavedAsset, const FString& SpawnerLabel) const;

	// A new personality with the class defaults, named "New personality" (made unique)
	UCrowdPersonalityProfile* Create();

	// A copy of every value of Source (and its source asset), with a new id, named "<name> copy" (made unique)
	UCrowdPersonalityProfile* Duplicate(const UCrowdPersonalityProfile& Source);

	// Longest name, in characters (longer ones are cut: a rename, a file)
	static constexpr int32 MaxNameLength = 64;

	// False, changing nothing, if the trimmed name is empty or another personality's. Cut to MaxNameLength
	bool RenamePersonality(UCrowdPersonalityProfile& Profile, const FString& NewName);

	// Removes it from the list; every spawner using it (in this world) gets Replacement (may be null; in a mix, its share goes
	// to Replacement, or is dropped without one), and so will every
	// station's when it's next loaded. The object is kept, unlisted, for the agents it already spawned and the replay
	// (GetOrMakeStandIn finds it). Returns how many spawners in this world were changed
	int32 Delete(UCrowdPersonalityProfile& Profile, UCrowdPersonalityProfile* Replacement);

	// Its values back to its source asset's as it is now, keeping its id and name. False without a source asset
	bool ResetToSource(UCrowdPersonalityProfile& Profile);

	/**
	 * For the replay: a stand-in for a recorded personality the library no longer has, carrying its recorded name and
	 * colour for the agent debug view. The same object for the same id (a personality deleted this session is its own
	 * stand-in); never listed, found or saved.
	 */
	UCrowdPersonalityProfile* GetOrMakeStandIn(const FGuid& Id, const FString& Name, const FLinearColor& Color);

	// The spawners in the world using it, as their personality or in their mix
	TArray<ASpawnerWaypoint*> FindUsers(const UCrowdPersonalityProfile& Profile) const;

	// True the first time it's asked about this id in this world: a missing personality is warned about once, not on
	// every seek or paste
	bool ShouldWarnMissing(const FGuid& Id);

	// A personality's values were edited directly (the window's sliders): saved by the next SaveIfChanged. The library's
	// own edits (Create, Delete, ...) mark it themselves
	void MarkChanged() { ++ChangeCount; }
	bool HasUnsavedChanges() const { return ChangeCount != SavedChangeCount; }

	// Writes the file if anything changed since it was loaded or saved. False, with the reason, if it couldn't: the
	// changes stay in memory, and it isn't tried again (returning the same reason) until something else changes or the
	// world ends
	bool SaveIfChanged(FString& OutError);

	// What went wrong reading the file(s) when the library started (set aside, too new, can't be read); empty if nothing
	const FString& GetLoadWarning() const { return LoadWarning; }

	/**
	 * The team's file, next to the PP_* assets: Content/Mass/Config/Personalities/Personalities.json (in git; staged into
	 * the .exe by CrowdSim.Build.cs)
	 */
	static FString GetTeamFilePath();

	/**
	 * The file edits are saved to: the team's in the editor (and PIE); in the game, the player's own copy in
	 * %LOCALAPPDATA%/CrowdCrush/Personalities.json, which the team's never replaces: the team's personalities and deletions
	 * it doesn't have are added when it's read (a later build's), its own edits kept
	 */
	static FString GetSaveFilePath();

	/**
	 * Tests only: files to use instead (both empty: none). An empty UserFile saves to TeamFile, as the editor does. While
	 * set, worlds made then read and write only these
	 */
	static void SetFileOverride(const FString& TeamFile, const FString& UserFile);
	static bool HasFileOverride();

	// The fixed id of a PP_* asset's copy, the same on every machine and session (made from its path, any case). Moving or
	// renaming the asset changes it: its copies then count as made from another asset
	static FGuid GetAssetCopyId(const FSoftObjectPath& Asset);

	static const TCHAR* NewPersonalityName;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

private:
	UCrowdPersonalityProfile* MakeProfile();

	/**
	 * Reads the save file, and in the game the team's too: the team's personalities and deletions the player's copy doesn't
	 * have are added (all of them the first time, or when the copy can't be read and is set aside). Then a copy of every
	 * PP_* asset it doesn't have. An unreadable team file in the editor is left as it is (a git conflict to settle) and not
	 * saved over, as is a file from a newer build
	 */
	void LoadFromDisk();

	// Repairs the file's personalities and makes them the list, with a warning for each repair: values clamped, a missing
	// or repeated id (a git merge) given a new one (the first of a repeated id keeps it), names made unique. True if
	// anything was repaired (then saved, so the new ids last)
	bool AdoptLoaded(TConstArrayView<UCrowdPersonalityProfile*> Loaded);

	// A copy of every PP_* asset the list doesn't have yet (a new asset, or a first start), unless it was deleted
	void AddMissingAssetCopies();

	// The file as the list is now
	FCrowdPersonalityFile MakeFile() const;

	// Wanted (trimmed, cut to MaxNameLength) if no other personality has it, else with " 2", " 3"... Ignore: the one being renamed
	FString MakeUniqueName(const FString& Wanted, const UCrowdPersonalityProfile* Ignore = nullptr) const;

	// Base, else Base with " 2", " 3"... : the first IsTaken refuses
	static FString NumberedName(const FString& Base, TFunctionRef<bool(const FString&)> IsTaken);

	// Trims the names (cut to MaxNameLength), gives empty ones "New personality" and repeated ones (any case) " 2", " 3"...
	// in list order. True if any changed
	static bool RepairNames(TConstArrayView<UCrowdPersonalityProfile*> List);

	bool IsNameTaken(const FString& TrimmedName, const UCrowdPersonalityProfile* Ignore) const;

	UPROPERTY()
	TArray<TObjectPtr<UCrowdPersonalityProfile>> Profiles;

	UPROPERTY()
	TArray<TObjectPtr<UCrowdPersonalityProfile>> StandIns;

	// Deleted personalities: id -> the id of the one their spawners were given (invalid: none). Saved in the file
	TMap<FGuid, FGuid> Redirects;

	// Missing personalities already warned about (ShouldWarnMissing)
	TSet<FGuid> WarnedMissing;

	// Edits so far, and how many of them are in the file; FailedChangeCount: the last that couldn't be saved (LastSaveError)
	uint32 ChangeCount = 0;
	uint32 SavedChangeCount = 0;
	uint32 FailedChangeCount = 0;
	FString LastSaveError;

	// The file is from a newer build, or the team's can't be read in the editor: it isn't saved over
	bool bSaveBlocked = false;

	FString LoadWarning;

	// Where LoadFromDisk read from and where it saves (GetSaveFilePath then)
	FString SaveFilePath;
};
