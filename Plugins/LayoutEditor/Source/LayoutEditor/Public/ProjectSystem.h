#pragma once
#include "CoreMinimal.h"
#include "ProjectFiles.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ProjectSystem.generated.h"

class ULayoutEditorSystem;

/** What happened when the open project's layout was loaded, for the editor to show once */
struct FLayoutLoadResult {
	FString Message;
	bool bFailed = false;
};

//Find create and open project for start menu
//A project is a folder anywhere on disk (FProjectFiles), or a station: a team layout in StationLayouts/, on the empty level
//The project list only remembers where the folders are, like Unity Hub / the Epic launcher
//Stay alive when level change, can load project layout once the level open
//No dialogs here: the menu asks the user for files and folders and passes the paths in
UCLASS()
class LAYOUTEDITOR_API UProjectSystem : public UGameInstanceSubsystem {
	GENERATED_BODY()

public:
	/** The project system of WorldContext's game instance, or null */
	static UProjectSystem* Get(const UObject* WorldContext);

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Every project, most recently opened first. Project folders that aren't there any more have bMissing set. */
	TArray<FProjectInfo> GetProjects() const;

	/** The Count most recently opened projects. */
	TArray<FProjectInfo> GetRecentProjects(int32 Count = 3) const;

	/** Folder New Project creates project folders in: the last one picked, or Documents/CrowdCrush Projects */
	FString GetNewProjectLocation() const;

	/** Sets that folder (remembered in the project list). */
	void SetNewProjectLocation(const FString& Folder);

	/**
	 * A project name that is free in the new-project location and not used by a listed project, e.g. "Untitled Project 2".
	 * Empty if the first FProjectFiles::MaxNameNumber are all taken.
	 */
	FString MakeUniqueProjectName(const FString& BaseName = TEXT("Untitled Project")) const;

	/**
	 * Creates a project folder in GetNewProjectLocation() on the empty level, and opens it. Fails (OutError) if the name
	 * is empty after cleaning, the folder is taken or can't be written, or the new project doesn't open (its folder is then removed).
	 */
	bool CreateProject(const FString& ProjectName, FString& OutError);

	/**
	 * Opens a project's level; its saved layout is loaded once the level is in. A project folder is opened as its .ccproj
	 * says now (FProjectFiles::ResolveProject), and recorded in the list with the time. Fails (OutError) if the .ccproj
	 * can't be read or its level isn't an empty level, or a station has no team layout (StationLayouts/<Name>.json).
	 */
	bool OpenProject(const FProjectInfo& Project, FString& OutError);

	/** Opens the station whose team layout is StationName (as OpenProject). Also how the station map opens one. */
	bool OpenStation(const FString& StationName, FString& OutError);

	/** Opens the project whose .ccproj is at ProjectFile (as OpenProject), adding it to the list if it isn't in it. */
	bool OpenProjectFile(const FString& ProjectFile, FString& OutError);

	/**
	 * For a missing project: opens the .ccproj at NewProjectFile instead and replaces the old entry with it. If that file
	 * can't be opened (OutError), the old entry stays. Stations can't be relocated.
	 */
	bool RelocateProject(const FProjectInfo& Project, const FString& NewProjectFile, FString& OutError);

	/** Takes a project folder off the list. The folder itself is left alone. Stations can't be removed. */
	void RemoveProject(const FProjectInfo& Project);

	/** Goes back to the start menu. */
	void ReturnToMenu();

	/** A project is open (not, e.g., a level started directly) */
	bool HasOpenProject() const { return !CurrentLayoutFile.IsEmpty(); }

	/** Name of the open project, or empty when none is open */
	FString GetCurrentProjectName() const { return CurrentProject.Name; }

	/** Level the open project is on (package name), or empty when none is open */
	FString GetCurrentProjectMapPath() const { return CurrentProject.MapPath; }

	/** Project is the open one (FProjectFiles::IsSameProject). False when none is open. */
	bool IsCurrentProject(const FProjectInfo& Project) const { return HasOpenProject() && FProjectFiles::IsSameProject(Project, CurrentProject); }

	/** The open project is a station (its layout is the named layout of its name). False when none is open. */
	bool IsCurrentProjectStation() const { return HasOpenProject() && CurrentProject.IsStation(); }

	/**
	 * The file File > Save project writes, or empty when none is open: a project folder's Layout.json, or for a station
	 * the named layout of its name (FLayoutSaveLoad::GetLayoutFilePath: the team's file in the editor, a user copy in the game)
	 */
	FString GetCurrentLayoutFile() const { return CurrentLayoutFile; }

	/**
	 * Saves the layout to the open project. False with a message if no project is open, its .ccproj is gone (moved or
	 * deleted while open), saving failed, or its layout couldn't be loaded (IsUnreadableLayoutFile) and
	 * bReplaceUnreadable isn't set.
	 */
	bool SaveCurrentProject(const ULayoutEditorSystem& Layout, FString& OutMessage, bool bReplaceUnreadable = false);

	/**
	 * The result of loading LayoutFile into the open project (HandleMapLoaded calls it). After a failed load the file is
	 * unreadable (IsUnreadableLayoutFile), and the result waits for the editor (TakeLayoutLoadResult).
	 */
	void NoteLayoutLoaded(const FString& LayoutFile, bool bLoaded, const FString& Message);

	/** The result of the last layout load, once: false if there's none since it was last taken. */
	bool TakeLayoutLoadResult(FLayoutLoadResult& OutResult);

	/**
	 * FilePath is the layout file the open project couldn't load (e.g. saved by a newer version). The editor shows an
	 * empty layout then, and saving over the file would replace a layout the user never saw (the save keeps it only as a
	 * backup), so saving there is refused (CanWriteLayoutFile) unless told to replace it, and then it's no longer
	 * unreadable. Until then it stays so, also after another layout is loaded into the project.
	 */
	bool IsUnreadableLayoutFile(const FString& FilePath) const;

	/**
	 * Whether a save may write the layout file at FilePath: not over the open project's layout that couldn't be loaded
	 * (IsUnreadableLayoutFile) while it's still there, unless bReplaceUnreadable. False with the reason. Every save checks
	 * it: SaveCurrentProject, the Save / Load dialog, the layout agent.
	 */
	bool CanWriteLayoutFile(const FString& FilePath, bool bReplaceUnreadable, FString& OutMessage) const;

	/** A layout was just written to FilePath on purpose: if it's the unreadable one, it's an ordinary file again */
	void NoteLayoutFileWritten(const FString& FilePath);

	/** Why the unreadable layout file couldn't be loaded; empty when there's none */
	const FString& GetUnreadableLayoutReason() const { return UnreadableLayoutReason; }

	/** The open station has a user copy of its layout (saved in the .exe), which overrides the team's layout of the same name */
	bool CanRevertToTeamLayout() const;

	/**
	 * Deletes the user copy of the station's layout and opens the station again with the team's layout. Unsaved
	 * changes are lost. False with a message if the copy couldn't be deleted.
	 */
	bool RevertToTeamLayout(FString& OutMessage);

private:
	/** Forgets the unreadable layout file and why: another project opened, back to the menu, or it was written (NoteLayoutFileWritten) */
	void ForgetUnreadableLayout();

	/** The stations: every team layout (FLayoutSaveLoad::GetTeamLayoutDirectory), as projects (not yet merged with the saved list). */
	TArray<FProjectInfo> FindStations() const;

	/** Resolves Project (FProjectFiles::ResolveProject), lets Record put it in the list with the time, and enters it */
	bool OpenResolved(const FProjectInfo& Project, TFunctionRef<void(FProjectListFile&, const FProjectInfo&)> Record, FString& OutError);

	/** Makes the resolved Project the open one and opens its level (its layout is loaded in HandleMapLoaded) */
	void EnterProject(const FProjectInfo& Project);

	/**
	 * Changes the project list and saves it. The list is read again first: another instance (the .exe next to PIE) may
	 * have changed the file since. If it can't be read, the list in memory is changed instead. Nothing is saved over a
	 * list from a newer version.
	 */
	void ModifyProjectList(TFunctionRef<void(FProjectListFile&)> Change);

	/**
	 * The open project's layout file that exists, or empty for a new project. A station's is the
	 * named layout of its name wherever it is (FLayoutSaveLoad::FindLayoutFile), which may not be where it's saved.
	 */
	FString FindLayoutFileToLoad() const;

	/** Loads the open project's layout once its level is in. */
	void HandleMapLoaded(UWorld* World);

	/** -OpenStation=<name> was acted on (only the first level load opens it) */
	bool bCommandLineStationOpened = false;

	/** The project list as last read or written */
	FProjectListFile ProjectList;

	FProjectInfo CurrentProject;
	FString CurrentLayoutFile;
	/** The layout file the open project was loaded from, if any. Can differ from CurrentLayoutFile for stations. */
	FString LoadedLayoutFile;
	/** The open project's layout file that couldn't be loaded, and why (see IsUnreadableLayoutFile); empty: none */
	FString UnreadableLayoutFile;
	FString UnreadableLayoutReason;
	/** The last layout load's result, until the editor takes it */
	TOptional<FLayoutLoadResult> PendingLayoutLoadResult;
	FDelegateHandle MapLoadedHandle;
};
