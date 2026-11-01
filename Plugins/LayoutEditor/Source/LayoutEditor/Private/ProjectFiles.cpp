// Fill out your copyright notice in the Description page of Project Settings.

#include "ProjectFiles.h"
#include "FolderUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "JsonObjectConverter.h"
#include "LayoutSaveLoad.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

const TCHAR* const FProjectFiles::Extension = TEXT(".ccproj");

namespace {
	const TCHAR* AppFolderName = TEXT("CrowdCrush");

	/** A file or folder is already at Path */
	bool IsPathTaken(const FString& Path) {
		return IFileManager::Get().DirectoryExists(*Path) || IFileManager::Get().FileExists(*Path);
	}

	/**
	 * Writes Text to Path through <Path>.tmp, which then replaces Path. SaveStringToFile alone empties the file before
	 * writing, so a crash (or the other running instance reading it) would find half a file. Replacing is a delete then
	 * a rename (IFileManager::Move), so a crash between the two leaves only the finished .tmp: LoadProjectList falls back
	 * to it. (Manifests are only written into new folders, so ReadManifest doesn't need to.)
	 */
	bool SaveTextReplacing(const FString& Text, const FString& Path) {
		const FString TempPath = Path + TEXT(".tmp");
		if (!FFileHelper::SaveStringToFile(Text, *TempPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) {
			return false;
		}
		if (!IFileManager::Get().Move(*Path, *TempPath, /*bReplace*/ true, /*bEvenIfReadOnly*/ false, /*bAttributes*/ false, /*bDoNotRetryOrError*/ true)) {
			// Move may have deleted Path before the rename failed (e.g. antivirus holding the .tmp): then the .tmp is
			// the only copy, and readers use it
			if (IFileManager::Get().FileExists(*Path)) {
				IFileManager::Get().Delete(*TempPath);
			}
			return false;
		}
		return true;
	}

	bool WriteManifest(const FString& ProjectFile, const FProjectManifest& Manifest) {
		FString Json;
		return FJsonObjectConverter::UStructToJsonObjectString(Manifest, Json) && SaveTextReplacing(Json, ProjectFile);
	}
}

FString FProjectFiles::GetDefaultLocation() {
	return FolderUtils::NormalizePath(FString(FPlatformProcess::UserDir()) / TEXT("CrowdCrush Projects"));
}

FString FProjectFiles::GetProjectListPath() {
	return FolderUtils::NormalizePath(FString(FPlatformProcess::UserSettingsDir()) / AppFolderName / TEXT("Projects.json"));
}

FString FProjectFiles::GetOldProjectListPath() {
	return FolderUtils::NormalizePath(FPaths::ProjectSavedDir() / TEXT("Projects.json"));
}

FString FProjectFiles::GetLayoutFile(const FString& ProjectFile) {
	return FPaths::GetPath(ProjectFile) / TEXT("Layout.json");
}

FString FProjectFiles::CleanProjectName(const FString& Name) {
	return FolderUtils::MakeSafeFolderName(FPaths::MakeValidFileName(Name), TEXT(" project"));
}

FString FProjectFiles::GetNewProjectFile(const FString& Location, const FString& Name) {
	const FString CleanName = CleanProjectName(Name);
	return FolderUtils::NormalizePath(Location / CleanName / (CleanName + Extension));
}

bool FProjectFiles::IsProjectFolderFree(const FString& Location, const FString& Name) {
	return !IsPathTaken(FPaths::GetPath(GetNewProjectFile(Location, Name)));
}

FString FProjectFiles::MakeUniqueName(TFunctionRef<FString(int32 Number)> NameFor, TFunctionRef<bool(const FString& Name)> IsTaken) {
	for (int32 Number = 1; Number <= MaxNameNumber; ++Number) {
		FString Name = NameFor(Number);
		if (!IsTaken(Name)) {
			return Name;
		}
	}
	return FString();
}

FString FProjectFiles::MakeUniqueProjectName(const FString& Location, const FString& BaseName, TFunctionRef<bool(const FString& Name)> IsListedName) {
	return MakeUniqueName(
		[&BaseName](int32 Number) { return FString::Printf(TEXT("%s %d"), *BaseName, Number); },
		[&Location, &IsListedName](const FString& Name) { return !IsProjectFolderFree(Location, Name) || IsListedName(Name); });
}

bool FProjectFiles::CreateProject(const FString& Location, const FString& Name, const FString& MapPath, FString& OutProjectFile, FString& OutError) {
	const FString CleanName = CleanProjectName(Name);
	if (CleanName.IsEmpty()) {
		OutError = TEXT("Type a project name first");
		return false;
	}

	const FString ProjectFile = GetNewProjectFile(Location, CleanName);
	const FString Folder = FPaths::GetPath(ProjectFile);
	if (!IsProjectFolderFree(Location, CleanName)) {
		OutError = FString::Printf(TEXT("%s already exists: choose another name or location"), *Folder);
		return false;
	}

	FProjectManifest Manifest;
	Manifest.Name = CleanName;
	Manifest.MapPath = MapPath;
	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.MakeDirectory(*Folder, true) || !WriteManifest(ProjectFile, Manifest)) {
		FileManager.DeleteDirectory(*Folder, false, true);
		OutError = FString::Printf(TEXT("Couldn't create %s"), *Folder);
		return false;
	}

	OutProjectFile = ProjectFile;
	return true;
}

bool FProjectFiles::ReadManifest(const FString& ProjectFile, FProjectManifest& OutManifest, FString& OutError) {
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *ProjectFile)) {
		OutError = FString::Printf(TEXT("Couldn't read %s"), *ProjectFile);
		return false;
	}

	// The version first: a newer format may have moved the other fields
	FProjectManifest Manifest;
	if (!FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Manifest)) {
		OutError = FString::Printf(TEXT("%s is not a CrowdCrush project"), *FPaths::GetCleanFilename(ProjectFile));
		return false;
	}
	if (Manifest.Version > FProjectManifest().Version) {
		OutError = FString::Printf(TEXT("%s was made by a newer version of CrowdCrush"), *FPaths::GetCleanFilename(ProjectFile));
		return false;
	}
	if (Manifest.MapPath.IsEmpty()) {
		OutError = FString::Printf(TEXT("%s is not a CrowdCrush project"), *FPaths::GetCleanFilename(ProjectFile));
		return false;
	}
	if (Manifest.Name.IsEmpty()) {
		Manifest.Name = FPaths::GetBaseFilename(ProjectFile);
	}

	OutManifest = MoveTemp(Manifest);
	return true;
}

bool FProjectFiles::ResolveProject(const FProjectInfo& Project, const FString& StationMapPath, TFunctionRef<bool(const FString& MapPath)> IsKnownLevel,
	FProjectInfo& OutResolved, FString& OutError) {
	FProjectInfo Resolved = Project;
	Resolved.bMissing = false;
	if (Project.IsStation()) {
		Resolved.MapPath = StationMapPath;
	} else {
		FProjectManifest Manifest;
		if (!ReadManifest(Project.ProjectFile, Manifest, OutError)) {
			return false;
		}
		Resolved.Name = Manifest.Name;
		Resolved.MapPath = Manifest.MapPath;
		Resolved.ProjectFile = FolderUtils::NormalizePath(Project.ProjectFile);
	}
	if (!IsKnownLevel(Resolved.MapPath)) {
		OutError = FString::Printf(TEXT("%s uses the level %s, which this version of CrowdCrush doesn't have"), *Resolved.Name, *Resolved.MapPath);
		return false;
	}

	OutResolved = MoveTemp(Resolved);
	return true;
}

EProjectListRead FProjectFiles::LoadProjectList(const FString& Path, FProjectListFile& OutList) {
	OutList = FProjectListFile();
	IFileManager& FileManager = IFileManager::Get();
	// Only the .tmp: a save stopped between deleting the old list and renaming the new one (see SaveTextReplacing)
	const FString TempPath = Path + TEXT(".tmp");
	const FString ReadPath = !FileManager.FileExists(*Path) && FileManager.FileExists(*TempPath) ? TempPath : Path;

	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *ReadPath)) {
		return FileManager.FileExists(*ReadPath) ? EProjectListRead::Unreadable : EProjectListRead::Missing;
	}
	if (!FJsonObjectConverter::JsonObjectStringToUStruct(Json, &OutList)) {
		OutList = FProjectListFile();
		return EProjectListRead::Unreadable;
	}
	return EProjectListRead::Read;
}

bool FProjectFiles::SaveProjectList(const FString& Path, const FProjectListFile& List) {
	FProjectListFile OnDisk;
	switch (LoadProjectList(Path, OnDisk)) {
	case EProjectListRead::Read:
		if (OnDisk.Version > FProjectListFile().Version) {
			return false;
		}
		break;
	case EProjectListRead::Unreadable:
		// Not ours to throw away: someone may be able to fix it by hand. Without a backup it isn't replaced.
		if (IFileManager::Get().FileExists(*Path) && IFileManager::Get().Copy(*(Path + TEXT(".bad")), *Path, /*bReplace*/ true) != COPY_OK) {
			return false;
		}
		break;
	case EProjectListRead::Missing:
		break;
	}

	FProjectListFile ToSave = List;
	ToSave.Version = FProjectListFile().Version;
	FString Json;
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	return FJsonObjectConverter::UStructToJsonObjectString(ToSave, Json) && SaveTextReplacing(Json, Path);
}

bool FProjectFiles::IsSameProject(const FProjectInfo& A, const FProjectInfo& B) {
	return A.IsStation()
		? B.IsStation() && A.Name.Equals(B.Name, ESearchCase::IgnoreCase)
		: !B.IsStation() && FolderUtils::IsSamePath(A.ProjectFile, B.ProjectFile);
}

FProjectInfo* FProjectFiles::FindProject(FProjectListFile& List, const FProjectInfo& Project) {
	return List.Projects.FindByPredicate([&Project](const FProjectInfo& Saved) {
		return IsSameProject(Project, Saved);
	});
}

void FProjectFiles::RecordOpened(FProjectListFile& List, const FProjectInfo& Project) {
	if (FProjectInfo* Saved = FindProject(List, Project)) {
		*Saved = Project;
	} else {
		List.Projects.Add(Project);
	}
}

void FProjectFiles::RecordRelocated(FProjectListFile& List, const FString& OldProjectFile, const FProjectInfo& Opened) {
	if (!FolderUtils::IsSamePath(OldProjectFile, Opened.ProjectFile)) {
		RemoveProject(List, OldProjectFile);
	}
	RecordOpened(List, Opened);
}

void FProjectFiles::RemoveProject(FProjectListFile& List, const FString& ProjectFile) {
	List.Projects.RemoveAll([&ProjectFile](const FProjectInfo& Saved) { return !Saved.IsStation() && FolderUtils::IsSamePath(Saved.ProjectFile, ProjectFile); });
}

TArray<FProjectInfo> FProjectFiles::MergeProjects(const TArray<FProjectInfo>& Stations, const FProjectListFile& List) {
	TArray<FProjectInfo> Projects = Stations;
	for (const FProjectInfo& Saved : List.Projects) {
		if (!Saved.IsStation()) {
			FProjectInfo& Project = Projects.Add_GetRef(Saved);
			Project.bMissing = !FPaths::FileExists(Project.ProjectFile);
		} else if (FProjectInfo* Station = Projects.FindByPredicate([&Saved](const FProjectInfo& Info) { return IsSameProject(Saved, Info); })) {
			Station->LastOpened = Saved.LastOpened;
		}
	}

	Projects.Sort([](const FProjectInfo& A, const FProjectInfo& B) {
		return A.LastOpened != B.LastOpened ? A.LastOpened > B.LastOpened : A.Name < B.Name;
	});
	return Projects;
}

bool FProjectFiles::MigrateOldProject(const FString& Name, const FString& MapPath, const FString& OldLayoutDirectory, const FString& Location, FString& OutProjectFile, FString& OutError) {
	IFileManager& FileManager = IFileManager::Get();
	// Version-1 names were cleaned when the project was made, so this is the file Save wrote
	const FString OldLayoutFile = FolderUtils::NormalizePath(OldLayoutDirectory / (Name + TEXT(".json")));

	// Made by an earlier start whose migration didn't finish for every project. Only a folder made from this very
	// file counts: a project the user made since may have the same name and level.
	const auto IsEarlierMigration = [&OldLayoutFile](const FString& ProjectFile) {
		FProjectManifest Existing;
		FString IgnoredError;
		return ReadManifest(ProjectFile, Existing, IgnoredError) && FolderUtils::IsSamePath(Existing.MigratedFrom, OldLayoutFile);
	};

	// Its folder: <Name>, or <Name> (2), ... if a folder of that name holds something else
	const FString FolderName = MakeUniqueName(
		[&Name](int32 Number) { return Number == 1 ? Name : FString::Printf(TEXT("%s (%d)"), *Name, Number); },
		[&Location, &IsEarlierMigration](const FString& Candidate) {
			const FString ProjectFile = GetNewProjectFile(Location, Candidate);
			return IsPathTaken(FPaths::GetPath(ProjectFile)) && !IsEarlierMigration(ProjectFile);
		});
	if (FolderName.IsEmpty()) {
		OutError = FString::Printf(TEXT("No free folder for %s in %s"), *Name, *Location);
		return false;
	}

	const FString ProjectFile = GetNewProjectFile(Location, FolderName);
	const FString Folder = FPaths::GetPath(ProjectFile);
	if (IsPathTaken(Folder)) {	// It exists, so MakeUniqueName accepted it as the earlier migration's folder
		OutProjectFile = ProjectFile;
		return true;
	}

	// The layout and its models first, the .ccproj last: a folder with a .ccproj is a finished project
	const FString OldModelDir = FLayoutSaveLoad::GetModelDirectoryForFile(OldLayoutFile);
	const FString LayoutFile = GetLayoutFile(ProjectFile);
	const FString ModelDir = FLayoutSaveLoad::GetModelDirectoryForFile(LayoutFile);

	bool bCopied = FileManager.MakeDirectory(*Folder, true);
	if (bCopied && FileManager.FileExists(*OldLayoutFile)) {
		bCopied = FileManager.Copy(*LayoutFile, *OldLayoutFile) == COPY_OK;
	}
	if (bCopied && FileManager.DirectoryExists(*OldModelDir)) {
		bCopied = FPlatformFileManager::Get().GetPlatformFile().CopyDirectoryTree(*ModelDir, *OldModelDir, false);
	}

	FProjectManifest Manifest;
	Manifest.Name = Name;
	Manifest.MapPath = MapPath;
	Manifest.MigratedFrom = OldLayoutFile;
	if (!bCopied || !WriteManifest(ProjectFile, Manifest)) {
		FileManager.DeleteDirectory(*Folder, false, true);
		OutError = FString::Printf(TEXT("Couldn't copy %s into %s"), *Name, *Folder);
		return false;
	}

	OutProjectFile = ProjectFile;
	return true;
}

bool FProjectFiles::MigrateOldProjectList(const FString& OldListPath, const FString& OldLayoutDirectory, const FString& Location,
	TFunctionRef<bool(const FString& MapPath)> IsFolderProject, FProjectListFile& InOutList, TArray<FString>& OutErrors) {
	// Version-1 entries have the same fields minus ProjectFile, so they read as station entries
	FProjectListFile OldList;
	if (LoadProjectList(OldListPath, OldList) != EProjectListRead::Read) {
		return false;
	}

	for (const FProjectInfo& Old : OldList.Projects) {
		FProjectInfo Migrated = Old;
		if (IsFolderProject(Old.MapPath)) {
			FString Error;
			if (!MigrateOldProject(Old.Name, Old.MapPath, OldLayoutDirectory, Location, Migrated.ProjectFile, Error)) {
				OutErrors.Add(FString::Printf(TEXT("%s: %s"), *Old.Name, *Error));
				continue;
			}
		}
		if (!FindProject(InOutList, Migrated)) {
			InOutList.Projects.Add(Migrated);
		}
	}
	return true;
}

bool FProjectFiles::RetireOldProjectList(const FString& OldListPath) {
	return IFileManager::Get().Move(*(OldListPath + TEXT(".migrated")), *OldListPath, true);
}
