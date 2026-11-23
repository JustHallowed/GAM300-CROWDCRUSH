#pragma once

#include "CoreMinimal.h"
#include "JsonObjectWrapper.h"
#include "CrowdPersonalityFile.generated.h"

class UCrowdPersonalityProfile;

/**
 * One personality in the shared personality file (UCrowdPersonalityLibrary). Its values are UCrowdPersonalityProfile's
 * own properties (GetValueProperties), written by reflection under their names, so a property added to the class is
 * saved with no change here. On load a value the file doesn't have keeps the class default, one the class doesn't have
 * (renamed or removed since) is ignored with a warning; values out of range are clamped by the library.
 */
USTRUCT()
struct CROWDSIM_API FCrowdPersonalityFileEntry {
	GENERATED_BODY()

	UPROPERTY()
	FString Id;	//EGuidFormats::DigitsWithHyphens. An unreadable one gets a new id on load

	UPROPERTY()
	FString Name;

	UPROPERTY()
	FString Source;	//The PP_* asset it was made from (Reset to defaults), e.g. "/Game/Mass/Config/Personalities/PP_Tourist.PP_Tourist". Empty: none

	UPROPERTY()
	FJsonObjectWrapper Values;	//Its values by property name, e.g. {"Pace": {"Min": 0.4, "Max": 0.7}, "WalkSpeed": {...}, ...}

	static FCrowdPersonalityFileEntry FromProfile(const UCrowdPersonalityProfile& Profile);

	/** Onto Profile, which keeps its class defaults for values the file doesn't have. An unreadable Id leaves the
	 *  profile's invalid (the library gives it one as it loads the file) */
	void ToProfile(UCrowdPersonalityProfile& Profile) const;
};

/** A personality deleted from the shared file, so stations not open when it was get its replacement when next opened */
USTRUCT()
struct CROWDSIM_API FCrowdPersonalityDeletion {
	GENERATED_BODY()

	UPROPERTY()
	FString Id;

	UPROPERTY()
	FString Replacement;	//The id its spawners were given; empty: none
};

/** What reading a personality file found */
enum class ECrowdPersonalityFileRead : uint8 {
	Missing,
	Read,
	Newer,		// Made by a newer build: not read (this build could lose what it doesn't know)
	Unreadable	// Not JSON, or not a personality file (e.g. a git conflict)
};

/**
 * The shared personality file: every station's personalities, Content/Mass/Config/Personalities/Personalities.json next
 * to the PP_* assets (in git; the .exe saves its own copy, see UCrowdPersonalityLibrary::GetSaveFilePath).
 */
USTRUCT()
struct CROWDSIM_API FCrowdPersonalityFile {
	GENERATED_BODY()

	/** Format version; a file with a newer one is neither loaded nor overwritten */
	static constexpr int32 CurrentVersion = 1;

	/** Reads Path into Out. Its version is checked before anything else, so a newer file is never mistaken for a broken one */
	static ECrowdPersonalityFileRead Read(const FString& Path, FCrowdPersonalityFile& Out);

	/**
	 * Writes it to Path safely: whole to GetTempPath(Path) first, which then takes Path's place, so a failed or cut-short
	 * save leaves the old file as it was. No retries (a locked file mustn't stall the game). False, with the reason, if it
	 * couldn't
	 */
	bool Write(const FString& Path, FString& OutError) const;

	/** Where Write puts the new file before it takes Path's place (a save cut short leaves it: see the library's load) */
	static FString GetTempPath(const FString& Path) { return Path + TEXT(".tmp"); }

	UPROPERTY()
	int32 Version = CurrentVersion;

	UPROPERTY()
	TArray<FCrowdPersonalityFileEntry> Personalities;

	UPROPERTY()
	TArray<FCrowdPersonalityDeletion> Deleted;
};
