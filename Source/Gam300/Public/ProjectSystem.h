#pragma once
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ProjectSystem.generated.h"

/** One project: a level to open, plus the layout saved under the project's name. */
USTRUCT()
struct FProjectInfo {
	GENERATED_BODY()

	/** Also the name of its layout file (Saved/Layouts/<Name>.json) */
	UPROPERTY()
	FString Name;

	/** Level it opens, e.g. /Game/Heatmap/Prototype1 */
	UPROPERTY()
	FString MapPath;

	/** When it was last opened. Zero if never. */
	UPROPERTY()
	FDateTime LastOpened;
};

/** What Saved/Projects.json holds: the projects created from the menu and when each project was last opened. */
USTRUCT()
struct FProjectListFile {
	GENERATED_BODY()

	UPROPERTY()
	TArray<FProjectInfo> Projects;
};

//Find create and open project for start menu
//Project is level and layout, layout is saved under project name
//Stay alive when level change, can load project layout once the level open
UCLASS()
class GAM300_API UProjectSystem : public UGameInstanceSubsystem {
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Every project, most recently opened first. */
	TArray<FProjectInfo> GetProjects() const;

	/** The Count most recently opened projects. */
	TArray<FProjectInfo> GetRecentProjects(int32 Count = 3) const;

	/** A project name that isn't taken yet, e.g. "Untitled Project 2". */
	FString MakeUniqueProjectName(const FString& BaseName = TEXT("Untitled Project")) const;

	/** Creates a project on the empty level and opens it. Returns false if the name is empty or taken. */
	bool CreateProject(const FString& ProjectName);

	/** Opens a project's level; its saved layout is loaded once the level is in. */
	bool OpenProject(const FString& ProjectName);

	/** Goes back to the start menu. */
	void ReturnToMenu();

	/** Name of the open project (also its layout name), or empty when no project is open (e.g. a level started directly). */
	FString GetCurrentProjectName() const { return CurrentProject; }

private:
	/** Station levels found in the content, as projects (not yet merged with the saved list). */
	TArray<FProjectInfo> FindStationLevels() const;

	void LoadProjectList();
	void SaveProjectList() const;

	/** Loads the open project's layout once its level is in. */
	void HandleMapLoaded(UWorld* World);

	/** Projects created with New Project, and last-opened times of every project */
	TArray<FProjectInfo> SavedProjects;

	FString CurrentProject;
	FString CurrentProjectMap;
	FDelegateHandle MapLoadedHandle;
};
