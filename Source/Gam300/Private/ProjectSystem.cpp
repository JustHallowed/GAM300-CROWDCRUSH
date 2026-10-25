#include "ProjectSystem.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/World.h"
#include "JsonObjectConverter.h"
#include "Kismet/GameplayStatics.h"
#include "LayoutEditorSystem.h"
#include "LayoutSaveLoad.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "TimerManager.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogProjectSystem, Log, All);

namespace {
	const TCHAR* MenuMap = TEXT("/Game/CrowdCrush/MainMenu");
	const TCHAR* EmptyMap = TEXT("/Game/CrowdCrush/EmptyStationOpenWorldNoPartition");
	// New Project's level before EmptyMap. Projects made with it keep it: their layouts name its level objects, and
	// loading one in EmptyMap would delete EmptyMap's floor as a level object missing from the file.
	const TCHAR* OldEmptyMap = TEXT("/Game/CrowdCrush/EmptyStationOpenWorld");

	// Every level in this folder is a project. New station levels go here and appear in the menu by themselves.
	const TCHAR* StationFolder = TEXT("/Game/Stations");
	// Station levels outside that folder (Prototype1)
	const TCHAR* ExtraStationMaps[] = { TEXT("/Game/Heatmap/Prototype1") };

	FString GetProjectListPath() {
		return FPaths::ProjectSavedDir() / TEXT("Projects.json");
	}
}

void UProjectSystem::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);
	LoadProjectList();
	MapLoadedHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(this, &UProjectSystem::HandleMapLoaded);	//Load project layout into it after level finish loading
}

void UProjectSystem::Deinitialize() {
	FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(MapLoadedHandle);
	Super::Deinitialize();
}

TArray<FProjectInfo> UProjectSystem::FindStationLevels() const {
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
#if WITH_EDITOR
	// Outside a packaged game the asset registry may still be scanning at startup to make sure folders are in it 
	TArray<FString> Folders = { StationFolder };
	for (const TCHAR* MapPath : ExtraStationMaps) {
		Folders.AddUnique(FPackageName::GetLongPackagePath(MapPath));
	}
	AssetRegistry.ScanPathsSynchronous(Folders);
#endif

	// All levels + prototype1
	TArray<FAssetData> Assets;
	AssetRegistry.GetAssetsByPath(FName(StationFolder), Assets, true);
	for (const TCHAR* MapPath : ExtraStationMaps) {
		AssetRegistry.GetAssetsByPackageName(FName(MapPath), Assets);
	}

	//Keep only level, one project each
	TArray<FProjectInfo> Levels;
	for (const FAssetData& Asset : Assets) {
		if (Asset.AssetClassPath == UWorld::StaticClass()->GetClassPathName()) {
			FProjectInfo& Level = Levels.AddDefaulted_GetRef();
			Level.Name = Asset.AssetName.ToString();
			Level.MapPath = Asset.PackageName.ToString();
		}
	}
	return Levels;
}

TArray<FProjectInfo> UProjectSystem::GetProjects() const {
	TArray<FProjectInfo> Projects = FindStationLevels();

	// Station levels get their last-opened time from the saved list; the rest of the list are projects made with New Project
	for (const FProjectInfo& Saved : SavedProjects) {
		if (FProjectInfo* Level = Projects.FindByPredicate([&Saved](const FProjectInfo& Project) { return Project.Name == Saved.Name; })) {
			Level->LastOpened = Saved.LastOpened;
		} else if (Saved.MapPath == EmptyMap || Saved.MapPath == OldEmptyMap) {
			Projects.Add(Saved);
		}
	}

	Projects.Sort([](const FProjectInfo& A, const FProjectInfo& B) {
		return A.LastOpened != B.LastOpened ? A.LastOpened > B.LastOpened : A.Name < B.Name;
	});
	return Projects;
}

TArray<FProjectInfo> UProjectSystem::GetRecentProjects(int32 Count) const {
	TArray<FProjectInfo> Projects = GetProjects();
	if (Projects.Num() > Count) {
		Projects.SetNum(Count);
	}
	return Projects;
}

FString UProjectSystem::MakeUniqueProjectName(const FString& BaseName) const {
	const TArray<FProjectInfo> Projects = GetProjects();
	const auto IsTaken = [&Projects](const FString& Name) {	//check if name taken
		return Projects.ContainsByPredicate([&Name](const FProjectInfo& Project) { return Project.Name.Equals(Name, ESearchCase::IgnoreCase); });
	};

	for (int32 Number = 1; ; ++Number) {
		const FString Name = FString::Printf(TEXT("%s %d"), *BaseName, Number);
		if (!IsTaken(Name)) {
			return Name;
		}
	}
}

bool UProjectSystem::CreateProject(const FString& ProjectName) {
	// The project name is also its layout's file name
	const FString Name = FLayoutSaveLoad::CleanLayoutName(ProjectName);
	if (Name.IsEmpty() || GetProjects().ContainsByPredicate([&Name](const FProjectInfo& Project) { return Project.Name.Equals(Name, ESearchCase::IgnoreCase); })) {
		return false;
	}

	FProjectInfo& Project = SavedProjects.AddDefaulted_GetRef();
	Project.Name = Name;
	Project.MapPath = EmptyMap;
	return OpenProject(Name);
}

bool UProjectSystem::OpenProject(const FString& ProjectName) {
	const TArray<FProjectInfo> Projects = GetProjects();
	const FProjectInfo* Project = Projects.FindByPredicate([&ProjectName](const FProjectInfo& Info) { return Info.Name == ProjectName; });
	if (!Project) {
		UE_LOG(LogProjectSystem, Warning, TEXT("No project called %s"), *ProjectName);
		return false;
	}

	// Remember when it was opened, for Recent Projects
	FProjectInfo* Saved = SavedProjects.FindByPredicate([&ProjectName](const FProjectInfo& Info) { return Info.Name == ProjectName; });
	if (!Saved) {
		Saved = &SavedProjects.Add_GetRef(*Project);
	}
	Saved->LastOpened = FDateTime::Now();
	SaveProjectList();

	CurrentProject = Project->Name;
	CurrentProjectMap = Project->MapPath;
	UGameplayStatics::OpenLevel(GetGameInstance(), FName(*Project->MapPath));
	return true;
}

void UProjectSystem::ReturnToMenu() {
	CurrentProject.Empty();
	CurrentProjectMap.Empty();
	UGameplayStatics::OpenLevel(GetGameInstance(), FName(MenuMap));
}

void UProjectSystem::HandleMapLoaded(UWorld* World) {
	if (!World || World->GetGameInstance() != GetGameInstance() || CurrentProject.IsEmpty()) return;

	// Only in the project's own level (in PIE the package name has a UEDPIE_ prefix)
	if (UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()) != CurrentProjectMap) return;

	// A new project has no layout file yet: it starts empty
	if (!FLayoutSaveLoad::FindSavedLayouts().Contains(CurrentProject)) return;

	// Next tick, once the layout system has picked up the level's own objects (the layout moves or deletes them by name)
	World->GetTimerManager().SetTimerForNextTick([this, WeakWorld = TWeakObjectPtr<UWorld>(World)]() {
		ULayoutEditorSystem* Layout = WeakWorld.IsValid() ? WeakWorld->GetSubsystem<ULayoutEditorSystem>() : nullptr;
		FString Message;
		if (Layout && !FLayoutSaveLoad::Load(*Layout, CurrentProject, Message)) {
			UE_LOG(LogProjectSystem, Warning, TEXT("Couldn't load the layout of %s: %s"), *CurrentProject, *Message);
		}
	});
}

void UProjectSystem::LoadProjectList() {
	FString Json;
	FProjectListFile File;
	if (FFileHelper::LoadFileToString(Json, *GetProjectListPath()) && FJsonObjectConverter::JsonObjectStringToUStruct(Json, &File)) {
		SavedProjects = MoveTemp(File.Projects);
	}
}

void UProjectSystem::SaveProjectList() const {
	FProjectListFile File;
	File.Projects = SavedProjects;
	FString Json;
	if (!FJsonObjectConverter::UStructToJsonObjectString(File, Json) || !FFileHelper::SaveStringToFile(Json, *GetProjectListPath())) {
		UE_LOG(LogProjectSystem, Warning, TEXT("Couldn't save %s"), *GetProjectListPath());
	}
}
