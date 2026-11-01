// Fill out your copyright notice in the Description page of Project Settings.

#pragma once
#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "ProjectFiles.generated.h"

/**
 * The .ccproj file at the top of a project folder. The folder is the project: it can be moved, copied, zipped or
 * shared, and opened from anywhere. Next to the .ccproj: the layout (Layout.json) and its models (Layout_Models).
 */
USTRUCT()
struct FProjectManifest {
	GENERATED_BODY()

	UPROPERTY()
	int32 Version = 1;	//Bump when the format changes

	UPROPERTY()
	FString Name;

	/** Level it opens, e.g. /Game/CrowdCrush/EmptyStationOpenWorldNoPartition */
	UPROPERTY()
	FString MapPath;

	/** Projects copied out of Saved/Projects.json (version 1): the old layout file it was made from. Empty otherwise. */
	UPROPERTY()
	FString MigratedFrom;
};

/** One project in the start menu: a project folder, or a station (a team layout, which is a project by itself). */
USTRUCT()
struct FProjectInfo {
	GENERATED_BODY()

	/**
	 * Stations: the name of the team layout (StationLayouts/<Name>.json, a named layout, FLayoutSaveLoad), which tells
	 * stations apart. Project folders: the name in its .ccproj when it was last opened.
	 */
	UPROPERTY()
	FString Name;

	/** Level it opens: an empty level, which the layout fills. Station entries saved before 2026-10-31 name the station's old level, which ResolveProject replaces. */
	UPROPERTY()
	FString MapPath;

	/** Full path of the project's .ccproj. Empty for stations. */
	UPROPERTY()
	FString ProjectFile;

	/** When it was last opened. Zero if never. */
	UPROPERTY()
	FDateTime LastOpened;

	/** The .ccproj isn't there any more (moved, renamed or deleted). Not saved: checked when the list is made. */
	bool bMissing = false;

	bool IsStation() const { return ProjectFile.IsEmpty(); }
};

/**
 * The list of known projects, like a launcher's recent-projects list. It only points at project folders; deleting it
 * loses the list, not the projects. Stations are in it only for their last-opened time.
 */
USTRUCT()
struct FProjectListFile {
	GENERATED_BODY()

	UPROPERTY()
	int32 Version = 2;	//2: per-user list of project folders by path. 1: Saved/Projects.json, with every project's layout in Saved/Layouts (see MigrateOldProjectList)

	/** Folder the last new project was made in. Empty for the default. */
	UPROPERTY()
	FString LastLocation;

	UPROPERTY()
	TArray<FProjectInfo> Projects;
};

/** How reading the project list went */
enum class EProjectListRead : uint8 {
	Read,
	/** No file: a first start, or the list was deleted */
	Missing,
	/** A file that isn't a project list (damaged or badly edited). It mustn't be saved over without a backup. */
	Unreadable,
};

/**
 * Project folders and the project list: files, and the list's bookkeeping. No dialogs and no level loading, which are
 * the menu's and UProjectSystem's jobs, so all of it can be tested with temporary folders.
 */
class LAYOUTEDITOR_API FProjectFiles {
public:
	/** ".ccproj" */
	static const TCHAR* const Extension;

	/** How far MakeUniqueName counts (Name 2, Name 3, ...) before giving up */
	static constexpr int32 MaxNameNumber = 100;

	/** Where new projects go unless the user picks another folder: Documents/CrowdCrush Projects */
	static FString GetDefaultLocation();

	/** The project list, per user and outside the install folder: %LOCALAPPDATA%/CrowdCrush/Projects.json */
	static FString GetProjectListPath();

	/** The project list of version 1, in the game's Saved folder */
	static FString GetOldProjectListPath();

	/** The project's layout file: Layout.json next to its .ccproj */
	static FString GetLayoutFile(const FString& ProjectFile);

	/** A project name as used for its folder and .ccproj: characters invalid in file names removed, Windows' folder rules applied */
	static FString CleanProjectName(const FString& Name);

	/** The .ccproj CreateProject would make: <Location>/<Name>/<Name>.ccproj, with Name cleaned */
	static FString GetNewProjectFile(const FString& Location, const FString& Name);

	/** Nothing (folder or file) is called <Name> in Location yet, so CreateProject can make the project there */
	static bool IsProjectFolderFree(const FString& Location, const FString& Name);

	/**
	 * The first of NameFor(1), NameFor(2), ... up to MaxNameNumber that IsTaken says is free, or empty if all are taken.
	 * NameFor decides the style, e.g. "Untitled Project 2" or "Station (2)".
	 */
	static FString MakeUniqueName(TFunctionRef<FString(int32 Number)> NameFor, TFunctionRef<bool(const FString& Name)> IsTaken);

	/** "<BaseName> 1", "<BaseName> 2", ...: the first that is free in Location and that IsListedName doesn't know */
	static FString MakeUniqueProjectName(const FString& Location, const FString& BaseName, TFunctionRef<bool(const FString& Name)> IsListedName);

	/**
	 * Makes the folder <Location>/<Name> with <Name>.ccproj in it. No layout file yet: a new project starts empty.
	 * Fails (OutError) if the name is empty after cleaning, the folder is taken, or it can't be written.
	 */
	static bool CreateProject(const FString& Location, const FString& Name, const FString& MapPath, FString& OutProjectFile, FString& OutError);

	/** Reads a .ccproj. Fails if it's missing, from a newer version, or not a project file. An empty name becomes the file's name. */
	static bool ReadManifest(const FString& ProjectFile, FProjectManifest& OutManifest, FString& OutError);

	/**
	 * What opening Project means now: stations on StationMapPath, whatever level the entry names; project folders as
	 * their .ccproj says (its name and level win over the list's copy), with the path normalized. Fails (OutError) if
	 * the .ccproj can't be read or its level isn't one IsKnownLevel accepts.
	 */
	static bool ResolveProject(const FProjectInfo& Project, const FString& StationMapPath, TFunctionRef<bool(const FString& MapPath)> IsKnownLevel,
		FProjectInfo& OutResolved, FString& OutError);

	/**
	 * Reads the project list into OutList; empty unless Read. A newer version is read as it is. If only <Path>.tmp is
	 * there (a save interrupted at the swap), that is read.
	 */
	static EProjectListRead LoadProjectList(const FString& Path, FProjectListFile& OutList);

	/**
	 * Writes the project list (to a temporary file first, then swapped in, so a crash can't leave half a list).
	 * Refuses (false) to overwrite a list of a newer version, whose new fields would be lost. An unreadable file there
	 * is kept as <name>.bad first.
	 */
	static bool SaveProjectList(const FString& Path, const FProjectListFile& List);

	/** A and B are the same project: the same .ccproj path, or for stations the same name (ignoring case, like the layout file) */
	static bool IsSameProject(const FProjectInfo& A, const FProjectInfo& B);

	/** The entry for Project in List (IsSameProject), or null */
	static FProjectInfo* FindProject(FProjectListFile& List, const FProjectInfo& Project);

	/** Puts Project (just opened) in List, replacing its entry if it has one */
	static void RecordOpened(FProjectListFile& List, const FProjectInfo& Project);

	/** A missing project was found at Opened.ProjectFile and opened: records it and drops the entry for OldProjectFile */
	static void RecordRelocated(FProjectListFile& List, const FString& OldProjectFile, const FProjectInfo& Opened);

	/** Takes the project folder at ProjectFile off List */
	static void RemoveProject(FProjectListFile& List, const FString& ProjectFile);

	/**
	 * What the menu shows: the stations (with their last-opened time from List) and List's project folders, with
	 * bMissing set where the .ccproj is gone. Station entries whose layout no longer exists are left out.
	 * Most recently opened first.
	 */
	static TArray<FProjectInfo> MergeProjects(const TArray<FProjectInfo>& Stations, const FProjectListFile& List);

	/**
	 * Copies one version-1 project (its layout in OldLayoutDirectory/<Name>.json and <Name>_Models) into a project folder
	 * in Location: <Name>, or <Name> (2), ... if that folder holds something else. The old files stay where they are.
	 * A folder made by an earlier migration of the same file (FProjectManifest::MigratedFrom) is used again.
	 */
	static bool MigrateOldProject(const FString& Name, const FString& MapPath, const FString& OldLayoutDirectory, const FString& Location, FString& OutProjectFile, FString& OutError);

	/**
	 * Copies the projects of a version-1 list (OldListPath) into InOutList: entries IsFolderProject accepts (by level)
	 * become project folders (MigrateOldProject), the others are stations and keep their last-opened time.
	 * Projects that failed are added to OutErrors and left out; calling it again tries them again without adding
	 * entries twice. Returns false if there was no readable old list. The old list is left as it is: see RetireOldProjectList.
	 */
	static bool MigrateOldProjectList(const FString& OldListPath, const FString& OldLayoutDirectory, const FString& Location,
		TFunctionRef<bool(const FString& MapPath)> IsFolderProject, FProjectListFile& InOutList, TArray<FString>& OutErrors);

	/**
	 * Renames the version-1 list to <name>.migrated (kept as a backup), so it isn't migrated again. Call it only once
	 * every project is copied and the new list is saved, or projects would be in neither list.
	 */
	static bool RetireOldProjectList(const FString& OldListPath);
};
