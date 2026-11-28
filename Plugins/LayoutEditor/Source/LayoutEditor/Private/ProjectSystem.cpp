#include "ProjectSystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "FolderUtils.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "LayoutEditorSystem.h"
#include "LayoutSaveLoad.h"
#include "LayoutUndoRedoSystem.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "StationBrowserSubsystem.h"
#include "TimerManager.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectSystem, Log, All);

namespace {
	const TCHAR* MenuMap = TEXT("/Game/CrowdCrush/MainMenu");
	// New projects and every station open on this level; the layout fills it
	const TCHAR* EmptyMap = TEXT("/Game/CrowdCrush/EmptyStationOpenWorldNoPartition");
	// New Project's level before EmptyMap. Projects made with it keep it: their layouts name its level objects, and
	// loading one in EmptyMap would delete EmptyMap's floor as a level object missing from the file.
	const TCHAR* OldEmptyMap = TEXT("/Game/CrowdCrush/EmptyStationOpenWorld");

	/** A level a project may open: one New Project has used. Its projects are project folders, or (EmptyMap) stations. */
	bool IsEmptyProjectLevel(const FString& MapPath) {
		return MapPath == EmptyMap || MapPath == OldEmptyMap;
	}

	/** UStationBrowserSubsystem::OpenStationHandler: a click on the station map opens the station in that game instance */
	bool OpenStationFromMap(const UObject* WorldContext, const FString& StationName, FString& OutMapPath, FString& OutError) {
		UProjectSystem* Projects = UProjectSystem::Get(WorldContext);
		if (!Projects) {
			OutError = TEXT("there's no project system");
			return false;
		}
		if (!Projects->OpenStation(StationName, OutError)) {
			return false;
		}
		OutMapPath = Projects->GetCurrentProjectMapPath();
		return true;
	}

	/** UStationBrowserSubsystem::HasUnsavedChangesHandler: Back to Map asks only when the layout has unsaved changes */
	bool HasUnsavedLayoutChanges(const UObject* WorldContext) {
		const ULayoutUndoRedoSystem* Undo = WorldContext ? UWorld::GetSubsystem<ULayoutUndoRedoSystem>(WorldContext->GetWorld()) : nullptr;
		return !Undo || Undo->HasUnsavedChanges();
	}
}

UProjectSystem* UProjectSystem::Get(const UObject* WorldContext) {
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UProjectSystem>() : nullptr;
}

void UProjectSystem::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);

	const FString ListPath = FProjectFiles::GetProjectListPath();
	if (FProjectFiles::LoadProjectList(ListPath, ProjectList) == EProjectListRead::Unreadable) {
		UE_LOG(LogProjectSystem, Warning, TEXT("%s can't be read; it is kept as Projects.json.bad when the list is next saved"), *ListPath);
	}

	// Projects of version 1 (Saved/Projects.json) are copied into project folders in the default location. The old
	// list is set aside only once all of them are copied and the new list is saved; otherwise the next start tries again.
	const FString OldListPath = FProjectFiles::GetOldProjectListPath();
	TArray<FString> Errors;
	if (FProjectFiles::MigrateOldProjectList(OldListPath, FLayoutSaveLoad::GetLegacyLayoutDirectory(), FProjectFiles::GetDefaultLocation(), IsEmptyProjectLevel, ProjectList, Errors)) {
		for (const FString& Error : Errors) {
			UE_LOG(LogProjectSystem, Warning, TEXT("Couldn't copy an old project into its own folder, will try again next start: %s"), *Error);
		}
		if (!FProjectFiles::SaveProjectList(ListPath, ProjectList)) {
			UE_LOG(LogProjectSystem, Warning, TEXT("Couldn't save %s, will copy the old projects again next start"), *ListPath);
		} else if (Errors.IsEmpty() && !FProjectFiles::RetireOldProjectList(OldListPath)) {
			UE_LOG(LogProjectSystem, Warning, TEXT("Couldn't rename %s; its projects are copied already"), *OldListPath);
		}
	}

	MapLoadedHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(this, &UProjectSystem::HandleMapLoaded);	//Load project layout into it after level finish loading
	// Clicking a station on the station map. A plain function, the same for every game instance (PIE with several clients).
	UStationBrowserSubsystem::OpenStationHandler.BindStatic(&OpenStationFromMap);
	UStationBrowserSubsystem::HasUnsavedChangesHandler.BindStatic(&HasUnsavedLayoutChanges);
}

void UProjectSystem::Deinitialize() {
	FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(MapLoadedHandle);
	Super::Deinitialize();
}

TArray<FProjectInfo> UProjectSystem::FindStations() const {
	// Every team layout is a station. Not the user's own copies: those only replace a station's layout (FindLayoutFileToLoad).
	TArray<FProjectInfo> Stations;
	for (const FString& LayoutName : FLayoutSaveLoad::FindSavedLayouts({ FLayoutSaveLoad::GetTeamLayoutDirectory() })) {
		FProjectInfo& Station = Stations.AddDefaulted_GetRef();
		Station.Name = LayoutName;
		Station.MapPath = EmptyMap;
	}
	return Stations;
}

TArray<FProjectInfo> UProjectSystem::GetProjects() const {
	return FProjectFiles::MergeProjects(FindStations(), ProjectList);
}

TArray<FProjectInfo> UProjectSystem::GetRecentProjects(int32 Count) const {
	TArray<FProjectInfo> Projects = GetProjects();
	if (Projects.Num() > Count) {
		Projects.SetNum(Count);
	}
	return Projects;
}

FString UProjectSystem::GetNewProjectLocation() const {
	return ProjectList.LastLocation.IsEmpty() ? FProjectFiles::GetDefaultLocation() : ProjectList.LastLocation;
}

void UProjectSystem::SetNewProjectLocation(const FString& Folder) {
	ModifyProjectList([&Folder](FProjectListFile& List) { List.LastLocation = FolderUtils::NormalizePath(Folder); });
}

FString UProjectSystem::MakeUniqueProjectName(const FString& BaseName) const {
	const TArray<FProjectInfo> Projects = GetProjects();
	return FProjectFiles::MakeUniqueProjectName(GetNewProjectLocation(), BaseName, [&Projects](const FString& Name) {
		return Projects.ContainsByPredicate([&Name](const FProjectInfo& Project) { return Project.Name.Equals(Name, ESearchCase::IgnoreCase); });
	});
}

bool UProjectSystem::CreateProject(const FString& ProjectName, FString& OutError) {
	FString ProjectFile;
	if (!FProjectFiles::CreateProject(GetNewProjectLocation(), ProjectName, EmptyMap, ProjectFile, OutError)) {
		return false;
	}
	if (!OpenProjectFile(ProjectFile, OutError)) {
		// Not in the list, so the folder (only the .ccproj so far) would just block trying the same name again
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(ProjectFile), false, true);
		return false;
	}
	return true;
}

bool UProjectSystem::OpenProject(const FProjectInfo& Project, FString& OutError) {
	return OpenResolved(Project, [](FProjectListFile& List, const FProjectInfo& Opened) { FProjectFiles::RecordOpened(List, Opened); }, OutError);
}

bool UProjectSystem::OpenStation(const FString& StationName, FString& OutError) {
	FProjectInfo Station;
	Station.Name = StationName;
	return OpenProject(Station, OutError);
}

bool UProjectSystem::OpenProjectFile(const FString& ProjectFile, FString& OutError) {
	FProjectInfo Project;
	Project.ProjectFile = ProjectFile;
	return OpenProject(Project, OutError);
}

bool UProjectSystem::RelocateProject(const FProjectInfo& Project, const FString& NewProjectFile, FString& OutError) {
	if (Project.IsStation()) {
		OutError = FString::Printf(TEXT("%s is a station, not a project folder"), *Project.Name);
		return false;
	}

	// The old entry is only replaced once the new file resolved, so picking a wrong file doesn't lose it
	FProjectInfo NewProject;
	NewProject.ProjectFile = NewProjectFile;
	return OpenResolved(NewProject, [&Project](FProjectListFile& List, const FProjectInfo& Opened) { FProjectFiles::RecordRelocated(List, Project.ProjectFile, Opened); }, OutError);
}

bool UProjectSystem::OpenResolved(const FProjectInfo& Project, TFunctionRef<void(FProjectListFile&, const FProjectInfo&)> Record, FString& OutError) {
	// A station is a team layout (FindStations); the user's own copy only replaces its layout once it's open
	if (Project.IsStation() && FLayoutSaveLoad::FindLayoutFile(Project.Name, { FLayoutSaveLoad::GetTeamLayoutDirectory() }).IsEmpty()) {
		OutError = FString::Printf(TEXT("There's no station %s (no %s.json in %s)"), *Project.Name, *Project.Name, *FLayoutSaveLoad::GetTeamLayoutDirectory());
		return false;
	}
	FProjectInfo Opened;
	if (!FProjectFiles::ResolveProject(Project, EmptyMap, IsEmptyProjectLevel, Opened, OutError)) {
		return false;
	}

	// Remember it and when it was opened, for Recent Projects
	Opened.LastOpened = FDateTime::Now();
	ModifyProjectList([&Record, &Opened](FProjectListFile& List) { Record(List, Opened); });
	EnterProject(Opened);
	return true;
}

void UProjectSystem::EnterProject(const FProjectInfo& Project) {
	CurrentProject = Project;
	// A station's layout is the named layout of its name (the team's file in the editor, a user copy in the game)
	CurrentLayoutFile = Project.IsStation() ? FLayoutSaveLoad::GetLayoutFilePath(Project.Name) : FProjectFiles::GetLayoutFile(Project.ProjectFile);
	LoadedLayoutFile.Empty();
	ForgetUnreadableLayout();
	PendingLayoutLoadResult.Reset();
	UGameplayStatics::OpenLevel(GetGameInstance(), FName(*Project.MapPath));
}

void UProjectSystem::RemoveProject(const FProjectInfo& Project) {
	if (Project.IsStation()) return;

	ModifyProjectList([&Project](FProjectListFile& List) { FProjectFiles::RemoveProject(List, Project.ProjectFile); });
}

void UProjectSystem::ReturnToMenu() {
	CurrentProject = FProjectInfo();
	CurrentLayoutFile.Empty();
	LoadedLayoutFile.Empty();
	ForgetUnreadableLayout();
	PendingLayoutLoadResult.Reset();
	UGameplayStatics::OpenLevel(GetGameInstance(), FName(MenuMap));
}

bool UProjectSystem::SaveCurrentProject(const ULayoutEditorSystem& Layout, FString& OutMessage, bool bReplaceUnreadable) {
	if (!CanWriteLayoutFile(CurrentLayoutFile, bReplaceUnreadable, OutMessage)) {
		return false;
	}
	if (!HasOpenProject()) {
		OutMessage = TEXT("No project is open");
		return false;
	}
	// Saving would make a new folder with only the layout in it, which the menu can't open
	if (!CurrentProject.IsStation() && !FPaths::FileExists(CurrentProject.ProjectFile)) {
		OutMessage = FString::Printf(TEXT("Not saved: %s was moved or deleted. Go back to the menu and open the project from where it is now."), *CurrentProject.ProjectFile);
		return false;
	}
	// Models with no cache copy come from the file the layout was loaded from (for a station's first user copy, the team's)
	const bool bSaved = FLayoutSaveLoad::SaveToFile(Layout, CurrentLayoutFile, OutMessage, LoadedLayoutFile);
	if (bSaved) {
		LoadedLayoutFile = CurrentLayoutFile;
		// Written on purpose (refused above unless bReplaceUnreadable): it's this layout now
		NoteLayoutFileWritten(CurrentLayoutFile);
	}
	// Every project folder's file is Layout.json, so the message names the project
	OutMessage = FString::Printf(TEXT("%s: %s"), *CurrentProject.Name, *OutMessage);
	return bSaved;
}

FString UProjectSystem::FindLayoutFileToLoad() const {
	if (!CurrentProject.IsStation()) {
		return FLayoutSaveLoad::RecoverInterruptedSave(CurrentLayoutFile) ? CurrentLayoutFile : FString();
	}
	// The named layout of the station's name: the user's copy (game), else the team's, else the one in Saved/Layouts
	return FLayoutSaveLoad::FindLayoutFile(CurrentProject.Name);
}

bool UProjectSystem::CanRevertToTeamLayout() const {
	// Only in the game (the editor saves the team's file itself), and only if there's a team layout to go back to
	return HasOpenProject() && CurrentProject.IsStation()
		&& !FolderUtils::IsSamePath(FLayoutSaveLoad::GetLayoutDirectory(), FLayoutSaveLoad::GetTeamLayoutDirectory())
		&& FPaths::FileExists(CurrentLayoutFile)
		&& !FLayoutSaveLoad::FindLayoutFile(CurrentProject.Name, { FLayoutSaveLoad::GetTeamLayoutDirectory() }).IsEmpty();
}

bool UProjectSystem::RevertToTeamLayout(FString& OutMessage) {
	if (!CanRevertToTeamLayout()) {
		OutMessage = TEXT("There's no saved copy of this station's layout to revert");
		return false;
	}
	// Deleting the user's copy makes the station load the team's layout when it's opened again (unsaved changes are lost).
	// If it can't be deleted, reopening would load the same copy and only lose the changes. It's backed up first
	// (BackUpLayoutFile: found again with FindBackups), as a save would; never deleted without a backup.
	if (FPaths::FileExists(CurrentLayoutFile) && !FLayoutSaveLoad::BackUpLayoutFile(CurrentLayoutFile)) {
		OutMessage = FString::Printf(TEXT("Not reverted: your copy %s couldn't be backed up to %s"), *CurrentLayoutFile, *FLayoutSaveLoad::GetBackupDirectory());
		return false;
	}
	if (!IFileManager::Get().Delete(*CurrentLayoutFile, false, true, true)) {
		OutMessage = FString::Printf(TEXT("Not reverted: %s couldn't be deleted (close any program using it and try again)"), *CurrentLayoutFile);
		return false;
	}
	// A .tmp left by an interrupted save would otherwise be put back as the user's copy when the station opens again
	IFileManager::Get().Delete(*(CurrentLayoutFile + TEXT(".tmp")), false, true, true);
	IFileManager::Get().DeleteDirectory(*FLayoutSaveLoad::GetModelDirectoryForFile(CurrentLayoutFile), false, true);
	IFileManager::Get().DeleteDirectory(*FLayoutSaveLoad::GetReferenceDirectoryForFile(CurrentLayoutFile), false, true);
	// Opened from the station map, it keeps Back to Map
	UStationBrowserSubsystem::NotifyStationReopening(GetGameInstance()->GetWorld());
	EnterProject(CurrentProject);
	return true;
}

void UProjectSystem::HandleMapLoaded(UWorld* World) {
	if (!World || World->GetGameInstance() != GetGameInstance()) return;

	// -OpenStation=<name> on the command line: that station opens once the first level (the menu) has loaded, without the
	// menu (profiling and other unattended runs)
	FString StationFromCommandLine;
	if (!bCommandLineStationOpened && FParse::Value(FCommandLine::Get(), TEXT("-OpenStation="), StationFromCommandLine)) {
		bCommandLineStationOpened = true;
		FString Error;
		if (!OpenStation(StationFromCommandLine, Error)) {
			UE_LOG(LogProjectSystem, Error, TEXT("-OpenStation=%s: %s"), *StationFromCommandLine, *Error);
		}
		return;
	}
	if (!HasOpenProject()) return;

	// Only in the project's own level (in PIE the package name has a UEDPIE_ prefix)
	if (UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()) != CurrentProject.MapPath) return;

	// A new project has no layout file yet: it starts empty
	const FString LayoutFile = FindLayoutFileToLoad();
	LoadedLayoutFile = LayoutFile;
	if (LayoutFile.IsEmpty()) return;

	// Next tick, once the layout system has picked up the level's own objects (the layout moves or deletes them by name)
	World->GetTimerManager().SetTimerForNextTick([this, LayoutFile, WeakWorld = TWeakObjectPtr<UWorld>(World)]() {
		ULayoutEditorSystem* Layout = WeakWorld.IsValid() ? WeakWorld->GetSubsystem<ULayoutEditorSystem>() : nullptr;
		if (!Layout) {
			return;
		}
		FString Message;
		const bool bLoaded = FLayoutSaveLoad::LoadFromFile(*Layout, LayoutFile, Message);
		if (!bLoaded) {
			UE_LOG(LogProjectSystem, Warning, TEXT("Couldn't load the layout of %s: %s"), *CurrentProject.Name, *Message);
		}
		NoteLayoutLoaded(LayoutFile, bLoaded, Message);
	});
}

void UProjectSystem::NoteLayoutLoaded(const FString& LayoutFile, bool bLoaded, const FString& Message) {
	if (bLoaded) {
		NoteLayoutFileWritten(LayoutFile);	// It reads after all (e.g. opened again with a newer build)
	} else {
		UnreadableLayoutFile = LayoutFile;
		UnreadableLayoutReason = Message;
	}
	FLayoutLoadResult& Result = PendingLayoutLoadResult.Emplace();
	Result.Message = Message;
	Result.bFailed = !bLoaded;
}

bool UProjectSystem::TakeLayoutLoadResult(FLayoutLoadResult& OutResult) {
	if (!PendingLayoutLoadResult.IsSet()) {
		return false;
	}
	OutResult = MoveTemp(PendingLayoutLoadResult.GetValue());
	PendingLayoutLoadResult.Reset();
	return true;
}

bool UProjectSystem::CanWriteLayoutFile(const FString& FilePath, bool bReplaceUnreadable, FString& OutMessage) const {
	// What's open isn't that layout (it couldn't be loaded): saving would replace a layout the user never saw. Moved away
	// (or deleted), there's nothing to replace
	if (bReplaceUnreadable || !IsUnreadableLayoutFile(FilePath) || !FPaths::FileExists(FilePath)) {
		return true;
	}
	OutMessage = FString::Printf(TEXT("Not saved: %s couldn't be opened (%s), and saving would replace it with what's shown. "
		"Save it under another name (File > Save As / Load: that makes it a station), or move the file away first."),
		*FilePath, *UnreadableLayoutReason);
	return false;
}

void UProjectSystem::NoteLayoutFileWritten(const FString& FilePath) {
	if (IsUnreadableLayoutFile(FilePath)) {
		ForgetUnreadableLayout();
	}
}

bool UProjectSystem::IsUnreadableLayoutFile(const FString& FilePath) const {
	return !UnreadableLayoutFile.IsEmpty() && FolderUtils::IsSamePath(FilePath, UnreadableLayoutFile);
}

void UProjectSystem::ForgetUnreadableLayout() {
	UnreadableLayoutFile.Empty();
	UnreadableLayoutReason.Empty();
}

void UProjectSystem::ModifyProjectList(TFunctionRef<void(FProjectListFile&)> Change) {
	// A missing or unreadable file keeps the list in memory: starting from empty would save over every entry
	const FString Path = FProjectFiles::GetProjectListPath();
	FProjectListFile OnDisk;
	if (FProjectFiles::LoadProjectList(Path, OnDisk) == EProjectListRead::Read) {
		ProjectList = MoveTemp(OnDisk);
	}
	Change(ProjectList);
	if (!FProjectFiles::SaveProjectList(Path, ProjectList)) {
		UE_LOG(LogProjectSystem, Warning, TEXT("Couldn't save %s (or it's from a newer version of CrowdCrush): this change to the project list is lost"), *Path);
	}
}
