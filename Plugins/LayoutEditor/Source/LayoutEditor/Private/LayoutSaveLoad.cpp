// Fill out your copyright notice in the Description page of Project Settings.

#include "LayoutSaveLoad.h"
#include "CrowdEscalator.h"
#include "CrowdLiftActor.h"
#include "CrowdLaneZone.h"
#include "DensityArea.h"
#include "HeatmapLayoutSubsystem.h"

#include "CrowdPersonalityLibrary.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdReplaySubsystem.h"
#include "Engine/World.h"
#include "FolderUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "JsonObjectConverter.h"
#include "LayoutEditorSystem.h"
#include "LayoutObjectState.h"
#include "LayoutUndoRedoSystem.h"
#include "LayoutWaypointNames.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ModelImportSubsystem.h"
#include "SiteImportSubsystem.h"
#include "SpawnerWaypoint.h"
#include "ThroughputTrigger.h"
#include "UObject/CoreRedirects.h"

DEFINE_LOG_CATEGORY_STATIC(LogLayoutSaveLoad, Log, All);

namespace {
	/** Reads a layout file into OutFile. Returns false if it's missing or not a layout file. */
	bool ReadLayoutFile(const FString& FilePath, FLayoutSaveFile& OutFile) {
		FString JsonText;
		return FFileHelper::LoadFileToString(JsonText, *FilePath) && FJsonObjectConverter::JsonObjectStringToUStruct(JsonText, &OutFile);
	}

	/**
	 * Full path of a model file saved with the layout, or empty if it has none or the file isn't there. Only files
	 * inside the layout's model folder count, so a layout from someone else can't point at other files.
	 */
	FString GetSavedModelPath(const FString& ModelDir, const FLayoutSaveModel& Model) {
		if (Model.File.IsEmpty()) {
			return FString();
		}
		const FString ModelPath = FPaths::ConvertRelativePathToFull(ModelDir / Model.File);
		return FPaths::IsUnderDirectory(ModelPath, ModelDir) && FPaths::FileExists(ModelPath) ? ModelPath : FString();
	}

	// The conversion itself is FControllerEntryPaths (CrowdSim), shared with replay files
	FLayoutSaveStep ToSaveStep(const FControllerEntry& Entry) {
		const FControllerEntryPaths Paths = FControllerEntryPaths::FromEntry(Entry);
		FLayoutSaveStep Step;
		Step.StepType = Paths.StepType;
		Step.TargetClass = Paths.TargetClass;
		Step.Mode = Paths.Mode;
		Step.Target = Paths.Name;
		return Step;
	}

	/** The step, or false if its step struct isn't one (e.g. renamed since, or a hand-edited file); such steps are left out. */
	bool FromSaveStep(const FLayoutSaveStep& Step, FControllerEntry& OutEntry) {
		return FControllerEntryPaths{ Step.StepType, Step.TargetClass, Step.Mode, Step.Target }.ToEntry(OutEntry);
	}

	/** Name of the floorplan picture in the reference folder when it has no file to copy (made in memory, e.g. by the tests) */
	const TCHAR* const WrittenPictureName = TEXT("Floorplan.png");

	/** A floorplan file bigger than this gets a warning when saved: StationLayouts is in git (GitHub warns at 50 MB) */
	constexpr int64 LargeFloorplanBytes = 20 * 1024 * 1024;

	/** GitHub refuses a push with a file bigger than this: a stronger warning */
	constexpr int64 GitHubFileLimitBytes = 100 * 1024 * 1024;

	/**
	 * Fills OutSaved with the floorplan importer's settings and puts its picture or drawing in ReferenceDir: its file
	 * copied as it is (kept if it already is the copy there), or a picture written as a PNG if it has none. OutSaved.File
	 * stays empty if there's no floorplan. Deletes nothing (CleanReferenceDirectory does, once the layout file is
	 * written). False, with OutError, if the floorplan couldn't be put there, or a drawing's file is gone.
	 */
	bool WriteFloorplan(const USiteImportSubsystem& SiteImport, const FString& ReferenceDir, FLayoutSaveFloorplan& OutSaved, FString& OutError) {
		OutSaved.Settings = SiteImport.GetSettings();
		OutSaved.Drawing = SiteImport.GetDrawingSettings();
		OutSaved.Opacity = SiteImport.GetPictureOpacity();
		OutSaved.bShowPicture = SiteImport.IsShowingPicture();

		// A floorplan that couldn't be read when the layout was loaded has a file but no image: it's kept all the same. A
		// drawing is only ever saved as its .dxf (its picture on the floor is made from it)
		const FString& SourceFile = SiteImport.GetSourceFile();
		const bool bHasSourceFile = !SourceFile.IsEmpty() && FPaths::FileExists(SourceFile);
		if (!bHasSourceFile && SiteImport.IsDrawing() && SiteImport.HasFloorplan()) {
			// Moved or deleted since it was opened: say so, rather than saving the station without its drawing
			OutError = FString::Printf(TEXT("its file %s is gone; open it again"), *SiteImport.GetFloorplanName());
			return false;
		}
		if (!bHasSourceFile && (!SiteImport.HasFloorplan() || SiteImport.IsDrawing())) {
			return true;
		}
		const FString FileName = bHasSourceFile ? FPaths::GetCleanFilename(SourceFile) : FString(WrittenPictureName);
		const FString Target = ReferenceDir / FileName;
		IFileManager::Get().MakeDirectory(*ReferenceDir, true);
		if (bHasSourceFile && FolderUtils::IsSamePath(SourceFile, Target)) {
			// Loaded from this layout's own copy
		} else if (bHasSourceFile) {
			if (IFileManager::Get().Copy(*Target, *SourceFile) != COPY_OK) {
				OutError = FString::Printf(TEXT("couldn't copy %s into %s"), *FileName, *FPaths::GetCleanFilename(ReferenceDir));
				return false;
			}
		} else if (!SiteImport::SaveGrayImageAsPng(SiteImport.GetFloorplan(), Target, OutError)) {
			return false;
		}
		OutSaved.File = FileName;
		return true;
	}

	/** In each backup folder: the full path of the file it's a backup of */
	const TCHAR* const BackupSourceFileName = TEXT("From.txt");

	/**
	 * A backup folder's name split into the time of its save and its number within that second: "... 15h15m42s" is 1,
	 * "... 15h15m42s (2)" is 2. Compared as a number, so (10) comes after (2).
	 */
	void SplitBackupFolderName(const FString& FolderName, FString& OutTime, int32& OutNumber) {
		OutTime = FolderName;
		OutNumber = 1;
		int32 OpenIndex = INDEX_NONE;
		const bool bHasNumber = FolderName.EndsWith(TEXT(")")) && FolderName.FindLastChar(TEXT('('), OpenIndex) && OpenIndex > 0;
		if (!bHasNumber) {
			return;
		}
		const FString Digits = FolderName.Mid(OpenIndex + 1, FolderName.Len() - OpenIndex - 2);
		if (Digits.IsNumeric()) {
			OutTime = FolderName.Left(OpenIndex).TrimEnd();
			OutNumber = FCString::Atoi(*Digits);
		}
	}

	/** The backup folders' names in Directory (each one save), newest first */
	TArray<FString> FindBackupFolderNames(const FString& Directory) {
		TArray<FString> FolderNames;
		IFileManager::Get().FindFiles(FolderNames, *(Directory / TEXT("*")), false, true);
		FolderNames.Sort([](const FString& A, const FString& B) {
			FString TimeA, TimeB;
			int32 NumberA = 1, NumberB = 1;
			SplitBackupFolderName(A, TimeA, NumberA);
			SplitBackupFolderName(B, TimeB, NumberB);
			return TimeA != TimeB ? TimeA > TimeB : NumberA > NumberB;
		});
		return FolderNames;
	}

	/**
	 * Copies the layout file at FilePath and its floorplan folder into a new backup folder (one per save, named by the
	 * time: they sort oldest first). Returns the backup's file, or empty when there's no file yet or it couldn't be
	 * copied: a backup is best effort and never stops a save. A save then moves the old models in (SaveToFile).
	 */
	FString BackUpFileAndReference(const FString& FilePath) {
		IFileManager& FileManager = IFileManager::Get();
		if (!FileManager.FileExists(*FilePath)) {
			return FString();
		}
		const FString FileBackupsDir = FLayoutSaveLoad::GetBackupDirectoryForFile(FilePath);
		// The local time of the save, as people read it ("2026-11-28 15h15m42s", 24-hour). Another save in the same second
		// gets the next number after the highest there (" (2)", " (3)", ...), never a name freed by pruning, which would
		// sort it as older
		const FString TimeStamp = FDateTime::Now().ToString(TEXT("%Y-%m-%d %Hh%Mm%Ss"));
		int32 HighestNumber = 0;
		for (const FString& FolderName : FindBackupFolderNames(FileBackupsDir)) {
			FString Time;
			int32 Number = 1;
			SplitBackupFolderName(FolderName, Time, Number);
			if (Time == TimeStamp) {
				HighestNumber = FMath::Max(HighestNumber, Number);
			}
		}
		const FString NewBackupDir = FileBackupsDir / (HighestNumber == 0 ? TimeStamp : FString::Printf(TEXT("%s (%d)"), *TimeStamp, HighestNumber + 1));
		const FString BackupFile = NewBackupDir / FPaths::GetCleanFilename(FilePath);
		// From.txt says which file it's a backup of: the folder name alone doesn't (two projects may share a name)
		if (!FileManager.MakeDirectory(*NewBackupDir, true) || FileManager.Copy(*BackupFile, *FilePath) != COPY_OK
			|| !FFileHelper::SaveStringToFile(FolderUtils::NormalizePath(FilePath), *(NewBackupDir / BackupSourceFileName))) {
			FileManager.DeleteDirectory(*NewBackupDir, false, true);
			return FString();
		}
		// The floorplan folder is copied in full every save (a big DXF makes that slow): the save may write over its picture
		const FString ReferenceDir = FLayoutSaveLoad::GetReferenceDirectoryForFile(FilePath);
		if (FileManager.DirectoryExists(*ReferenceDir)
			&& !FPlatformFileManager::Get().GetPlatformFile().CopyDirectoryTree(*FLayoutSaveLoad::GetReferenceDirectoryForFile(BackupFile), *ReferenceDir, true)) {
			FileManager.DeleteDirectory(*NewBackupDir, false, true);
			return FString();
		}
		return BackupFile;
	}

	/**
	 * Moves the model folder OldModelDir into the backup BackupFile (a rename; a copy when that fails, e.g. across drives),
	 * then deletes what's left of it. Without a backup the models just go.
	 */
	void MoveModelsIntoBackup(const FString& OldModelDir, const FString& BackupFile) {
		IFileManager& FileManager = IFileManager::Get();
		if (!FileManager.DirectoryExists(*OldModelDir)) {
			return;
		}
		if (!BackupFile.IsEmpty()) {
			const FString BackupModelDir = FLayoutSaveLoad::GetModelDirectoryForFile(BackupFile);
			if (FolderUtils::MoveFolder(OldModelDir, BackupModelDir)) {
				return;
			}
			FPlatformFileManager::Get().GetPlatformFile().CopyDirectoryTree(*BackupModelDir, *OldModelDir, true);
		}
		// If deleting fails, the next save clears them
		FileManager.DeleteDirectory(*OldModelDir, false, true);
	}

	/**
	 * Deletes the oldest backups of the layout file at FilePath beyond FLayoutSaveLoad::BackupsKeptPerFile, never
	 * NewBackupFile (the one just made): after the clock was put back it sorts as older, but it's still the newest
	 */
	void PruneBackups(const FString& FilePath, const FString& NewBackupFile) {
		TArray<FString> OlderBackups = FLayoutSaveLoad::FindBackups(FilePath);
		OlderBackups.RemoveAll([&NewBackupFile](const FString& Backup) { return FolderUtils::IsSamePath(Backup, NewBackupFile); });
		for (int32 Index = FLayoutSaveLoad::BackupsKeptPerFile - 1; Index < OlderBackups.Num(); ++Index) {
			IFileManager::Get().DeleteDirectory(*FPaths::GetPath(OlderBackups[Index]), false, true);
		}
	}

	/** After the layout file is written: anything in ReferenceDir but KeepFile is from an earlier save. No KeepFile: the folder goes. */
	void CleanReferenceDirectory(const FString& ReferenceDir, const FString& KeepFile) {
		IFileManager& FileManager = IFileManager::Get();
		if (KeepFile.IsEmpty()) {
			FileManager.DeleteDirectory(*ReferenceDir, false, true);
			return;
		}
		TArray<FString> Files;
		FileManager.FindFiles(Files, *(ReferenceDir / TEXT("*")), true, false);
		for (const FString& File : Files) {
			if (!File.Equals(KeepFile, ESearchCase::IgnoreCase)) {
				FileManager.Delete(*(ReferenceDir / File), false, true, true);
			}
		}
	}

	/**
	 * Gives the floorplan importer the layout's settings and picture or drawing (read from ReferenceDir), or takes its
	 * floorplan away if the layout has none. False, with OutError, if the saved file is missing or can't be read; one
	 * that's there but unreadable is still remembered, so the next save keeps it.
	 */
	bool ReadFloorplan(USiteImportSubsystem& SiteImport, const FString& ReferenceDir, const FLayoutSaveFloorplan& Saved, FString& OutError) {
		SiteImport.ClearFloorplan();
		SiteImport.SetSettings(Saved.Settings);
		SiteImport.SetDrawingSettings(Saved.Drawing);
		SiteImport.SetPictureOpacity(Saved.Opacity);
		SiteImport.SetShowPicture(Saved.bShowPicture);
		if (Saved.File.IsEmpty()) {
			return true;
		}
		// Only a file inside the layout's own folder, so a layout from someone else can't point at other files
		const FString Path = FPaths::ConvertRelativePathToFull(ReferenceDir / Saved.File);
		if (!FPaths::IsUnderDirectory(Path, ReferenceDir) || !FPaths::FileExists(Path)) {
			OutError = FString::Printf(TEXT("its floorplan %s is missing"), *Saved.File);
			return false;
		}
		FString ReadError;
		if (SiteImport::IsDxfFile(Path)) {
			FDxfDrawing Drawing;
			if (!SiteImport::LoadDxf(Path, Drawing, ReadError)) {
				SiteImport.KeepUnreadableFloorplan(Path);
				OutError = FString::Printf(TEXT("its floorplan drawing %s couldn't be read: %s"), *Saved.File, *ReadError);
				return false;
			}
			SiteImport.SetDrawing(MoveTemp(Drawing), Saved.File, Path, &Saved.Drawing);
			return true;
		}
		FGrayImage Image;
		if (!SiteImport::LoadGrayImage(Path, Image, ReadError)) {
			SiteImport.KeepUnreadableFloorplan(Path);
			OutError = FString::Printf(TEXT("its floorplan picture %s couldn't be read: %s"), *Saved.File, *ReadError);
			return false;
		}
		SiteImport.SetFloorplan(MoveTemp(Image), Saved.File, Path);
		return true;
	}

	/** How a spawner is named in warnings: its waypoint name, else where it stands */
	FString GetSpawnerLabel(const FLayoutSaveObject& SaveObject) {
		return SaveObject.WaypointName.IsEmpty() ? FString::Printf(TEXT("at %s"), *SaveObject.Location.ToCompactString()) : SaveObject.WaypointName;
	}

	/** A waypoint's or spawner's saved arrival area and arrival tolerance; a missing one (negative: an older file) keeps the default */
	void LoadArrivalSettings(ABaseWaypoint& Waypoint, const FLayoutSaveObject& SaveObject) {
		if (SaveObject.ArrivalArea.X >= 0.f && SaveObject.ArrivalArea.Y >= 0.f) {
			Waypoint.SetArrivalArea(float(SaveObject.ArrivalArea.X), float(SaveObject.ArrivalArea.Y));
		}
		if (SaveObject.ArrivalTolerance >= 0.f) {
			Waypoint.SetArrivalTolerance(SaveObject.ArrivalTolerance);
		}
	}
}

FString FLayoutSaveLoad::CleanLayoutName(const FString& LayoutName) {
	// Also names the <name>_Models folder, so Windows' folder rules apply
	return FolderUtils::MakeSafeFolderName(FPaths::MakeValidFileName(LayoutName), TEXT(" layout"));
}

FString FLayoutSaveLoad::LayoutDirectoryOverride;

FString FLayoutSaveLoad::GetLayoutDirectory() {
	if (!LayoutDirectoryOverride.IsEmpty()) {
		return LayoutDirectoryOverride;
	}
	return GIsEditor ? GetTeamLayoutDirectory() : GetUserLayoutDirectory();
}

void FLayoutSaveLoad::SetLayoutDirectoryOverride(const FString& Directory) {
	LayoutDirectoryOverride = Directory.IsEmpty() ? FString() : FolderUtils::NormalizePath(Directory);
}

FString FLayoutSaveLoad::GetTeamLayoutDirectory() {
	// Must match the RuntimeDependencies folder in LayoutEditor.Build.cs, which puts it in the .exe
	return FolderUtils::NormalizePath(FPaths::ProjectDir() / TEXT("StationLayouts"));
}

FString FLayoutSaveLoad::GetUserLayoutDirectory() {
	// Next to the project list (FProjectFiles::GetProjectListPath, same app folder name; CrowdCrush.Layout.SaveLoad.Folders checks it)
	return FolderUtils::NormalizePath(FString(FPlatformProcess::UserSettingsDir()) / TEXT("CrowdCrush/StationLayouts"));
}

FString FLayoutSaveLoad::GetLegacyLayoutDirectory() {
	return FolderUtils::NormalizePath(FPaths::ProjectSavedDir() / TEXT("Layouts"));
}

TArray<FString> FLayoutSaveLoad::GetLayoutSearchDirectories() {
	// In the editor the first two are the same folder
	return { GetLayoutDirectory(), GetTeamLayoutDirectory(), GetLegacyLayoutDirectory() };
}

FString FLayoutSaveLoad::FindLayoutFile(const FString& LayoutName, const TArray<FString>& Directories) {
	for (const FString& Directory : Directories) {
		// Files saved before names followed Windows' folder rules can have names cleaning now changes (e.g. "abc..json"):
		// the file as listed by FindSavedLayouts is still found, as long as the name doesn't lead out of the folder
		for (const FString& FileName : { CleanLayoutName(LayoutName), LayoutName }) {
			const FString FilePath = FPaths::ConvertRelativePathToFull(Directory / (FileName + TEXT(".json")));
			// Exists, or its .tmp left by an interrupted save is put back
			if (!FileName.IsEmpty() && FPaths::IsUnderDirectory(FilePath, Directory) && RecoverInterruptedSave(FilePath)) {
				return FilePath;
			}
		}
	}
	return FString();
}

FString FLayoutSaveLoad::GetLayoutFilePath(const FString& LayoutName) {
	return GetLayoutDirectory() / (CleanLayoutName(LayoutName) + TEXT(".json"));
}

FString FLayoutSaveLoad::GetModelDirectory(const FString& LayoutName) {
	return GetModelDirectoryForFile(GetLayoutFilePath(LayoutName));
}

FString FLayoutSaveLoad::GetModelDirectoryForFile(const FString& FilePath) {
	return FPaths::ConvertRelativePathToFull(FPaths::GetPath(FilePath) / (FPaths::GetBaseFilename(FilePath) + TEXT("_Models")));
}

FString FLayoutSaveLoad::GetBackupDirectory() {
	// Not in a layout folder: StationLayouts/ is in git and staged into the .exe, and every *.json there is a station.
	// In the editor Saved/ (per user, git-ignored); in the game beside the user's own layouts (%LOCALAPPDATA%), which are
	// writable where Saved/ may not be (a Development .exe in a read-only folder). Tests keep theirs by their layout folder.
	FString Root;
	if (!LayoutDirectoryOverride.IsEmpty()) {
		Root = FPaths::GetPath(LayoutDirectoryOverride);
	} else if (GIsEditor) {
		Root = FPaths::ProjectSavedDir();
	} else {
		Root = FPaths::GetPath(GetUserLayoutDirectory());
	}
	return FolderUtils::NormalizePath(Root / TEXT("LayoutBackups"));
}

bool FLayoutSaveLoad::BackUpLayoutFile(const FString& FilePath) {
	const FString BackupFile = BackUpFileAndReference(FilePath);
	if (BackupFile.IsEmpty()) {
		return false;
	}
	// A save moves the old models there; here they're copied, as the layout itself stays. A backup without them isn't one
	const FString ModelDir = GetModelDirectoryForFile(FilePath);
	if (IFileManager::Get().DirectoryExists(*ModelDir)
		&& !FPlatformFileManager::Get().GetPlatformFile().CopyDirectoryTree(*GetModelDirectoryForFile(BackupFile), *ModelDir, true)) {
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(BackupFile), false, true);
		return false;
	}
	PruneBackups(FilePath, BackupFile);
	return true;
}

FString FLayoutSaveLoad::GetBackupDirectoryForFile(const FString& FilePath) {
	// A station (a named layout) by its name; a project by its folder's name, as every project's file is Layout.json
	const FString Folder = FPaths::GetPath(FilePath);
	for (const FString& Directory : GetLayoutSearchDirectories()) {
		if (FolderUtils::IsSamePath(Folder, Directory)) {
			return GetBackupDirectory() / TEXT("Stations") / FPaths::GetBaseFilename(FilePath);
		}
	}
	const FString ProjectName = FPaths::GetCleanFilename(Folder);
	return GetBackupDirectory() / TEXT("Projects") / (ProjectName.IsEmpty() ? FPaths::GetBaseFilename(FilePath) : ProjectName);
}

TArray<FString> FLayoutSaveLoad::FindBackups(const FString& FilePath) {
	const FString FileBackupsDir = GetBackupDirectoryForFile(FilePath);
	TArray<FString> Backups;
	for (const FString& BackupFolderName : FindBackupFolderNames(FileBackupsDir)) {
		const FString BackupFile = FileBackupsDir / BackupFolderName / FPaths::GetCleanFilename(FilePath);
		if (!FPaths::FileExists(BackupFile)) {
			continue;
		}
		// Another file of the same name (a project of the same name elsewhere) shares the folder: only this file's count
		FString SourceFile;
		if (FFileHelper::LoadFileToString(SourceFile, *(FileBackupsDir / BackupFolderName / BackupSourceFileName))
			&& !FolderUtils::IsSamePath(SourceFile.TrimStartAndEnd(), FilePath)) {
			continue;
		}
		Backups.Add(BackupFile);
	}
	return Backups;
}

bool FLayoutSaveLoad::RecoverInterruptedSave(const FString& FilePath) {
	IFileManager& FileManager = IFileManager::Get();
	if (FileManager.FileExists(*FilePath)) {
		return true;
	}
	// FolderUtils::SaveTextReplacing deletes the file, then renames the .tmp: stopped in between, only the .tmp is left
	const FString TempPath = FilePath + TEXT(".tmp");
	return FileManager.FileExists(*TempPath) && FileManager.Move(*FilePath, *TempPath, false, false, false, true);
}

FString FLayoutSaveLoad::GetReferenceDirectoryForFile(const FString& FilePath) {
	return FPaths::ConvertRelativePathToFull(FPaths::GetPath(FilePath) / (FPaths::GetBaseFilename(FilePath) + TEXT("_Reference")));
}

TArray<FString> FLayoutSaveLoad::FindSavedLayouts(const TArray<FString>& Directories) {
	TSet<FString> Names;
	for (const FString& Directory : Directories) {
		// A save stopped half-way may have left only <name>.json.tmp: put it back first, so the layout is still listed
		TArray<FString> TempNames;
		IFileManager::Get().FindFiles(TempNames, *(Directory / TEXT("*.json.tmp")), true, false);
		for (const FString& TempName : TempNames) {
			RecoverInterruptedSave(Directory / FPaths::GetBaseFilename(TempName));	//"layout.json.tmp" -> "layout.json"
		}
		TArray<FString> FileNames;
		IFileManager::Get().FindFiles(FileNames, *(Directory / TEXT("*.json")), true, false);
		for (const FString& FileName : FileNames) {
			Names.Add(FPaths::GetBaseFilename(FileName));	//"layout.json" -> "layout"
		}
	}
	TArray<FString> Sorted = Names.Array();
	Sorted.Sort();
	return Sorted;
}

bool FLayoutSaveLoad::Save(const ULayoutEditorSystem& Layout, const FString& LayoutName, FString& OutMessage) {
	if (CleanLayoutName(LayoutName).IsEmpty()) {
		OutMessage = TEXT("Type a layout name first");
		return false;
	}
	// Models with no cache copy come from the layout's existing file, which may be in another folder (in the game: the
	// team's layout of that name, the first time it's saved)
	return SaveToFile(Layout, GetLayoutFilePath(LayoutName), OutMessage, FindLayoutFile(LayoutName));
}

bool FLayoutSaveLoad::Load(ULayoutEditorSystem& Layout, const FString& LayoutName, FString& OutMessage) {
	// Not found anywhere: LoadFromFile reports the save path as missing
	const FString FilePath = FindLayoutFile(LayoutName);
	return LoadFromFile(Layout, FilePath.IsEmpty() ? GetLayoutFilePath(LayoutName) : FilePath, OutMessage);
}

bool FLayoutSaveLoad::SaveToFile(const ULayoutEditorSystem& Layout, const FString& FilePath, FString& OutMessage, const FString& PreviousFilePath) {
	const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();
	UModelImportSubsystem* ModelImport = UWorld::GetSubsystem<UModelImportSubsystem>(Layout.GetWorld());
	const USiteImportSubsystem* SiteImport = UWorld::GetSubsystem<USiteImportSubsystem>(Layout.GetWorld());

	// Copy every placed object into the save struct, using its current transform so gizmo moves are saved
	FLayoutSaveFile SaveFile;
	TArray<int32> ModelTypeIndices;	//Imported models that placed objects use, in the order first used
	for (const FLayoutObject& Object : Layout.GetObjects()) {
		if (!IsValid(Object.Actor) || !Types.IsValidIndex(Object.TypeIndex)) {
			continue;
		}

		FLayoutSaveObject& SaveObject = SaveFile.Objects.AddDefaulted_GetRef();
		SaveObject.Type = Types[Object.TypeIndex].Name;
		SaveObject.Location = Object.Actor->GetActorLocation();
		SaveObject.Rotation = Object.Actor->GetActorRotation();
		SaveObject.Scale = Object.Actor->GetActorScale3D();
		if (Types[Object.TypeIndex].bLevelObject) {
			SaveObject.LevelActor = Object.Actor->GetName();
		}
		if (const AThroughputTrigger* Gate = Cast<AThroughputTrigger>(Object.Actor)) {
			SaveObject.PlaneSize = Gate->PlaneSize;
		}
		if (const ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(Object.Actor)) {
			SaveObject.LaneFlow = StaticEnum<ECrowdLaneFlow>()->GetNameStringByValue(int64(Zone->Flow));
			SaveObject.FlowMandatory = Zone->bFlowMandatory ? 1 : 0;
			SaveObject.LaneCount = Zone->LaneCount;
			SaveObject.BeltSpeed = Zone->BeltSpeed;
			SaveObject.MaxHoldSeconds = Zone->MaxHoldSeconds;
			SaveObject.MaxAgentsInside = Zone->MaxAgentsInside;
		}
		if (const ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(Object.Actor)) {
			SaveObject.EscalatorDown = Escalator->bRunsDown ? 1 : 0;
		}
		if (const ACrowdLift* Lift = Cast<ACrowdLift>(Object.Actor)) {
			SaveObject.LiftStops = Lift->StopCount;
			SaveObject.LiftSpacing = Lift->StopSpacingMetres;
			SaveObject.LiftSpeed = Lift->SpeedMetresPerSecond;
			SaveObject.LiftRearDoors = Lift->RearDoorStops;
		}
		if (const ADensityArea* DensityArea = Cast<ADensityArea>(Object.Actor)) {
			SaveObject.DensityAreaType = GetFruinAreaTypeName(DensityArea->AreaType);
		}
		if (const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Object.Actor)) {
			SaveObject.WaypointName = Waypoint->GetWaypointName();
			SaveObject.WaypointSets = Waypoint->WaypointSets;
			SaveObject.ArrivalArea = FVector2D(Waypoint->despawnLength, Waypoint->despawnWidth);
			SaveObject.ArrivalTolerance = Waypoint->arrivalTolerance;
		}
		if (const ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Object.Actor)) {
			SaveObject.BatchCount = Spawner->batchCount;
			SaveObject.SpawnDelay = Spawner->spawnDelay;
			SaveObject.SpawnArea = FVector2D(Spawner->spawnLength, Spawner->spawnWidth);
			// The shared personality by id, with its name and asset to find it by if the shared file doesn't have that id
			// (UCrowdPersonalityLibrary::ResolveSaved); an asset held instead of a copy by its path
			const UCrowdPersonalityProfile* Personality = Spawner->personality.Get();
			if (Personality && Personality->IsLibraryCopy()) {
				SaveObject.PersonalityId = Personality->Id.ToString(EGuidFormats::DigitsWithHyphens);
				SaveObject.PersonalityName = Personality->GetDisplayName();
				SaveObject.Personality = Personality->SourceAsset.ToString();
			} else if (Personality) {
				SaveObject.Personality = FSoftObjectPath(Personality).ToString();
			}
			// A mix: each personality referred to the same way
			for (const FPersonalityMixEntry& Entry : Spawner->personalityMix) {
				const UCrowdPersonalityProfile* Profile = Entry.Profile.Get();
				if (!Profile) continue;
				FLayoutSaveMixEntry& Saved = SaveObject.PersonalityMix.AddDefaulted_GetRef();
				if (Profile->IsLibraryCopy()) {
					Saved.PersonalityId = Profile->Id.ToString(EGuidFormats::DigitsWithHyphens);
					Saved.PersonalityName = Profile->GetDisplayName();
					Saved.Path = Profile->SourceAsset.ToString();
				} else {
					Saved.Path = FSoftObjectPath(Profile).ToString();
				}
				Saved.Weight = Entry.Weight;
			}
			for (const FControllerEntry& Entry : Spawner->controllers) {
				SaveObject.Steps.Add(ToSaveStep(Entry));
			}
		}
		if (ModelImport && ModelImport->IsImportedType(Object.TypeIndex)) {
			ModelTypeIndices.AddUnique(Object.TypeIndex);
		}
		SaveObject.bFromFloorplan = FLayoutObjectState::IsFromFloorplan(*Object.Actor);
	}

	// The model folder is replaced in steps that each either fully happen or not at all (folder renames):
	// <name>_Models.tmp is built first, then the old folder is renamed to .old, .tmp takes its place, the layout file is
	// written, and only then does .old go into the backup (MoveModelsIntoBackup; deleted if there's none). Any failure
	// puts the old folder back, so the file and its models match.
	IFileManager& FileManager = IFileManager::Get();
	const FString ModelDir = GetModelDirectoryForFile(FilePath);
	const FString NewModelDir = ModelDir + TEXT(".tmp");
	const FString OldModelDir = ModelDir + TEXT(".old");

	// Left over from a save that was interrupted. If it stopped after setting the old folder aside but before the new
	// one was in place, the .old folder is still the one the layout file uses: put it back.
	FileManager.DeleteDirectory(*NewModelDir, false, true);
	if (FileManager.DirectoryExists(*OldModelDir) && !FileManager.DirectoryExists(*ModelDir)) {
		FolderUtils::MoveFolder(OldModelDir, ModelDir);
	}
	FileManager.DeleteDirectory(*OldModelDir, false, true);

	// The layout as saved before, whose model copies are used for models that have no complete copy in the cache
	// (e.g. loaded from this layout on a computer where copying it into the cache failed). Usually this same file; a
	// station's user copy is first saved after loading the team's file.
	FLayoutSaveFile PreviousFile;
	const FString PreviousPath = PreviousFilePath.IsEmpty() ? FilePath : PreviousFilePath;
	const FString PreviousModelDir = GetModelDirectoryForFile(PreviousPath);
	ReadLayoutFile(PreviousPath, PreviousFile);

	TArray<FString> ModelsNotCopied;
	for (const int32 TypeIndex : ModelTypeIndices) {
		const FString& TypeName = Types[TypeIndex].Name;
		FLayoutSaveModel& SaveModel = SaveFile.Models.AddDefaulted_GetRef();
		SaveModel.Name = TypeName;
		const FMD5Hash Hash = ModelImport->GetModelHash(TypeIndex);
		if (Hash.IsValid()) {
			SaveModel.Hash = LexToString(Hash);
		}

		// Where to copy the model from: its cache folder, or else this layout's previous copy of the same model
		// (same hash, or same name if there's no hash)
		FString SourceFolder = ModelImport->GetModelFolder(TypeIndex);
		FString ModelFile = SourceFolder.IsEmpty() ? FString() : UModelImportSubsystem::FindModelFile(SourceFolder);
		if (ModelFile.IsEmpty()) {
			const FLayoutSaveModel* Previous = PreviousFile.Models.FindByPredicate([&SaveModel](const FLayoutSaveModel& Model) {
				return SaveModel.Hash.IsEmpty() ? Model.Name == SaveModel.Name : Model.Hash == SaveModel.Hash;
			});
			const FString PreviousModelPath = Previous ? GetSavedModelPath(PreviousModelDir, *Previous) : FString();
			if (!PreviousModelPath.IsEmpty()) {
				SourceFolder = FPaths::GetPath(PreviousModelPath);
				ModelFile = FPaths::GetCleanFilename(PreviousModelPath);
			}
		}

		// Imported type names are valid folder names (they are the cache folders' names)
		const FString CopyFolder = NewModelDir / TypeName;
		if (!ModelFile.IsEmpty() && FPlatformFileManager::Get().GetPlatformFile().CopyDirectoryTree(*CopyFolder, *SourceFolder, true)) {
			SaveModel.File = TypeName / ModelFile;
		} else {
			// Saved without its files: it then only loads where it's in the palette. No half-copied folder is kept.
			FileManager.DeleteDirectory(*CopyFolder, false, true);
			ModelsNotCopied.Add(TypeName);
		}
	}

	if (const UHeatmapLayoutSubsystem* HeatmapLayout = UWorld::GetSubsystem<UHeatmapLayoutSubsystem>(Layout.GetWorld())) {
		SaveFile.Heatmap.Settings = HeatmapLayout->GetSettings();
		SaveFile.Heatmap.bAutoLevels = HeatmapLayout->AreLevelsAuto();
	}

	// The save on disk now becomes a new backup, before anything of it is replaced (WriteFloorplan may write over its
	// picture). A save that fails with the file still there drops it again; older backups are pruned only once saved
	const FString BackupFile = BackUpFileAndReference(FilePath);
	auto DropBackup = [&BackupFile] {
		if (!BackupFile.IsEmpty()) {
			IFileManager::Get().DeleteDirectory(*FPaths::GetPath(BackupFile), false, true);
		}
	};

	// The floorplan picture goes in <name>_Reference. Not copying it doesn't stop the save (the walls are what matter); old
	// pictures there are only deleted once the layout file is written, so a failed save leaves the old file and its picture
	FString FloorplanError;
	const FString ReferenceDir = GetReferenceDirectoryForFile(FilePath);
	const bool bFloorplanSaved = !SiteImport || WriteFloorplan(*SiteImport, ReferenceDir, SaveFile.Floorplan, FloorplanError);

	// Unreal's reflection converts the whole struct to JSON in one call
	FString JsonText;
	if (!FJsonObjectConverter::UStructToJsonObjectString(SaveFile, JsonText)) {
		FileManager.DeleteDirectory(*NewModelDir, false, true);
		DropBackup();
		OutMessage = TEXT("Could not convert the layout to JSON");
		return false;
	}

	// Set the old model folder aside and put the new one in its place (with no models there's no new one)
	const FString ModelDirName = FPaths::GetCleanFilename(ModelDir);
	const bool bHadModelDir = FileManager.DirectoryExists(*ModelDir);
	if (bHadModelDir && !FolderUtils::MoveFolder(ModelDir, OldModelDir)) {
		// e.g. a file in it is open in another program
		FileManager.DeleteDirectory(*NewModelDir, false, true);
		DropBackup();
		OutMessage = FString::Printf(TEXT("Could not save: %s is in use (close any program using a file in it and save again)"), *ModelDirName);
		return false;
	}
	auto RestoreOldModelDir = [&] {
		if (bHadModelDir) {
			FolderUtils::MoveFolder(OldModelDir, ModelDir);
		}
	};
	if (FileManager.DirectoryExists(*NewModelDir) && !FolderUtils::MoveFolder(NewModelDir, ModelDir)) {
		RestoreOldModelDir();
		FileManager.DeleteDirectory(*NewModelDir, false, true);
		DropBackup();
		OutMessage = FString::Printf(TEXT("Could not save: couldn't create %s"), *ModelDirName);
		return false;
	}

	// Through a temporary file, so a crash while writing can't leave half a layout
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(FilePath), true);
	bool bWritten = FolderUtils::SaveTextReplacing(JsonText, FilePath);
	const FString TempPath = FilePath + TEXT(".tmp");
	if (!bWritten && !FileManager.FileExists(*FilePath) && FileManager.FileExists(*TempPath)) {
		// Replacing deleted the old file before renaming the finished .tmp failed (e.g. antivirus holding it): the .tmp is
		// the only copy of the new layout. Tried once more; if it still can't be renamed, the new models stay with it and
		// the backup keeps the previous save (RecoverInterruptedSave puts the .tmp in place next time layouts are listed)
		bWritten = RecoverInterruptedSave(FilePath);
		if (!bWritten) {
			MoveModelsIntoBackup(OldModelDir, BackupFile);
			OutMessage = FString::Printf(TEXT("Could not finish writing %s: the layout is in %s.tmp, which is put in its place when "
				"layouts are next listed."), *FilePath, *FPaths::GetCleanFilename(FilePath));
			if (!BackupFile.IsEmpty()) {
				OutMessage += FString::Printf(TEXT(" The previous save is kept in %s."), *GetBackupDirectory());
			}
			return false;
		}
	}
	if (!bWritten) {
		// Nothing written (SaveTextReplacing leaves no .tmp then): the old file, if any, stays the layout, with its models
		FileManager.DeleteDirectory(*ModelDir, false, true);
		RestoreOldModelDir();
		DropBackup();
		OutMessage = FString::Printf(TEXT("Could not write %s"), *FilePath);
		return false;
	}
	// The file holds the layout now, even if some models or the floorplan didn't make it (reported below)
	MoveModelsIntoBackup(OldModelDir, BackupFile);
	if (!BackupFile.IsEmpty()) {
		PruneBackups(FilePath, BackupFile);
	}
	if (SiteImport && bFloorplanSaved) {
		CleanReferenceDirectory(ReferenceDir, SaveFile.Floorplan.File);
	}

	// What is on screen is saved now (also when the layout agent saves): leaving doesn't need to ask
	if (ULayoutUndoRedoSystem* Undo = UWorld::GetSubsystem<ULayoutUndoRedoSystem>(Layout.GetWorld())) {
		Undo->MarkSaved();
	}

	const int32 CopiedCount = SaveFile.Models.Num() - ModelsNotCopied.Num();
	OutMessage = FString::Printf(TEXT("Saved %d objects to %s"), SaveFile.Objects.Num(), *FPaths::GetCleanFilename(FilePath));
	if (CopiedCount > 0) {
		OutMessage += FString::Printf(TEXT(", with %d imported models in %s"), CopiedCount, *ModelDirName);
	}
	if (!SaveFile.Floorplan.File.IsEmpty()) {
		const bool bDrawing = SiteImport::IsDxfFile(SaveFile.Floorplan.File);
		OutMessage += bDrawing ? TEXT(", and its floorplan drawing") : TEXT(", and its floorplan picture");
		const int64 FloorplanBytes = IFileManager::Get().FileSize(*(ReferenceDir / SaveFile.Floorplan.File));
		const TCHAR* const Smaller = bDrawing ? TEXT("purge unused layers and blocks in CAD, or save only the floor's plan")
			: TEXT("a smaller PNG of the plan is enough");
		if (FloorplanBytes > GitHubFileLimitBytes) {
			OutMessage += FString::Printf(TEXT(" (%lld MB: GitHub refuses files over 100 MB, so a team station can't be pushed with it: %s)"),
				FloorplanBytes / (1024 * 1024), Smaller);
		} else if (FloorplanBytes > LargeFloorplanBytes) {
			OutMessage += FString::Printf(TEXT(" (%lld MB: large for git; %s)"), FloorplanBytes / (1024 * 1024), Smaller);
		}
	}
	if (!bFloorplanSaved) {
		// Shown as a failure, like models not copied: the station would reopen without its floorplan
		OutMessage += FString::Printf(TEXT(". The floorplan wasn't saved with it: %s"), *FloorplanError);
	}
	if (!ModelsNotCopied.IsEmpty()) {
		// The layout is saved; shown as a failure so the user notices these models aren't in it
		OutMessage += FString::Printf(TEXT(". These models couldn't be copied with it, so it only shows them where they're already imported: %s"),
			*FString::Join(ModelsNotCopied, TEXT(", ")));
	}
	return bFloorplanSaved && ModelsNotCopied.IsEmpty();
}

bool FLayoutSaveLoad::LoadFromFile(ULayoutEditorSystem& Layout, const FString& FilePath, FString& OutMessage) {
	const FString FileName = FPaths::GetCleanFilename(FilePath);
	const FString ModelDir = GetModelDirectoryForFile(FilePath);

	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *FilePath)) {
		OutMessage = FString::Printf(TEXT("Could not read %s"), *FilePath);
		return false;
	}

	// Read the whole file into the struct first, so a bad file doesn't wipe the current layout
	FLayoutSaveFile SaveFile;
	if (!FJsonObjectConverter::JsonObjectStringToUStruct(JsonText, &SaveFile)) {
		OutMessage = FString::Printf(TEXT("%s is not a valid layout file"), *FileName);
		return false;
	}

	if (SaveFile.Version > FLayoutSaveFile().Version) {
		OutMessage = FString::Printf(TEXT("%s was saved by a newer version of the editor"), *FileName);
		return false;
	}

	// Imported models: the one in the palette with the same hash (it may have been renamed), otherwise import the copy
	// saved with the layout. Done before anything is deleted. A model found neither way falls back to its name below.
	UModelImportSubsystem* ModelImport = UWorld::GetSubsystem<UModelImportSubsystem>(Layout.GetWorld());
	if (ModelImport) {
		// Saved models still loading in the background must be in the palette before the lookups below
		ModelImport->FlushPendingLoads();
	}
	TMap<FString, int32> ModelTypes;	//Saved model name -> its type index now
	TArray<FString> AddedModels, FailedModels, ModelsUsedByName, MissingModels;
	for (const FLayoutSaveModel& SaveModel : SaveFile.Models) {
		FMD5Hash Hash;
		int32 TypeIndex = ModelImport && UModelImportSubsystem::HashFromString(SaveModel.Hash, Hash) ? ModelImport->FindModelByHash(Hash) : INDEX_NONE;

		const FString ModelPath = GetSavedModelPath(ModelDir, SaveModel);
		bool bImportFailed = false;
		if (TypeIndex == INDEX_NONE && ModelImport && !ModelPath.IsEmpty()) {
			// Its error goes to the Add section's message. AlreadyImported: a model saved without a hash was in the palette.
			const UModelImportSubsystem::EImportResult Result = ModelImport->ImportModel(ModelPath, TypeIndex);
			bImportFailed = TypeIndex == INDEX_NONE;
			if (Result != UModelImportSubsystem::EImportResult::AlreadyImported && TypeIndex != INDEX_NONE) {
				AddedModels.Add(Layout.GetObjectTypes()[TypeIndex].Name);
			}
		}

		if (TypeIndex != INDEX_NONE) {
			ModelTypes.Add(SaveModel.Name, TypeIndex);
		} else if (Layout.FindObjectType(SaveModel.Name) != INDEX_NONE) {
			// Objects get whatever type has that name now, which may be another model: say so
			ModelsUsedByName.Add(SaveModel.Name);
		} else if (bImportFailed) {
			FailedModels.Add(SaveModel.Name);
		} else {
			MissingModels.Add(SaveModel.Name);
		}
	}

	// Spawners refer to the shared personalities (UCrowdPersonalityLibrary) by id, a version 13 file's by asset. Loading a
	// station never changes them
	UCrowdPersonalityLibrary* PersonalityLibrary = UCrowdPersonalityLibrary::Get(Layout.GetWorld());
	auto LoadSpawnerPersonality = [PersonalityLibrary](const FLayoutSaveObject& SaveObject) -> UCrowdPersonalityProfile* {
		return PersonalityLibrary ? PersonalityLibrary->ResolveSaved(SaveObject.PersonalityId, SaveObject.PersonalityName,
			SaveObject.Personality, GetSpawnerLabel(SaveObject)) : nullptr;
	};
	// A mix's entry, the same way (one saved before mix entries had ids: by asset)
	auto LoadMixPersonality = [PersonalityLibrary](const FLayoutSaveObject& SaveObject, const FLayoutSaveMixEntry& Saved) -> UCrowdPersonalityProfile* {
		return PersonalityLibrary ? PersonalityLibrary->ResolveSaved(Saved.PersonalityId, Saved.PersonalityName, Saved.Path,
			GetSpawnerLabel(SaveObject)) : nullptr;
	};

	// Files saved before waypoints (version 1), throughput gates or spawners were part of the layout: keep the current
	// ones instead of leaving none. Deleted spawners take their agents with them. Two branches both used versions 4 and 5
	// (4: gates or imported models, 5: spawners or gates), so for those the file's contents decide. Spawners before
	// version 7 were the old ACrowdSpawner ("Crowd Spawner", skipped as an unknown type), so those files have none.
	auto FileHasObjectOfType = [&SaveFile](const TCHAR* TypeName) {
		return SaveFile.Objects.ContainsByPredicate([TypeName](const FLayoutSaveObject& Object) { return Object.Type == TypeName; });
	};
	const bool bFileHasWaypoints = SaveFile.Version >= 2;
	const bool bFileHasGates = SaveFile.Version >= 5 || (SaveFile.Version == 4 && FileHasObjectOfType(TEXT("Throughput Gate")));
	const bool bFileHasSpawners = SaveFile.Version >= 7;
	Layout.DeleteAllObjectsExcept([&Layout, bFileHasWaypoints, bFileHasGates, bFileHasSpawners](int32 TypeIndex) {
		return (!bFileHasWaypoints && Layout.IsWaypointType(TypeIndex))
			|| (!bFileHasGates && Layout.IsGateType(TypeIndex))
			|| (!bFileHasSpawners && Layout.IsSpawnerType(TypeIndex));
	});

	// Version 3 files also have the level's own objects. Older files leave them as they are.
	const bool bFileHasLevelObjects = SaveFile.Version >= 3;
	if (bFileHasLevelObjects) {
		// Level objects missing from the file had been deleted when it was saved
		TSet<FString> SavedLevelActors;
		for (const FLayoutSaveObject& SaveObject : SaveFile.Objects) {
			if (!SaveObject.LevelActor.IsEmpty()) {
				SavedLevelActors.Add(SaveObject.LevelActor);
			}
		}

		TArray<AActor*> LevelActorsToDelete;
		for (const FLayoutObject& Object : Layout.GetObjects()) {
			if (IsValid(Object.Actor) && Layout.IsLevelObject(Object.Actor) && !SavedLevelActors.Contains(Object.Actor->GetName())) {
				LevelActorsToDelete.Add(Object.Actor);
			}
		}
		for (AActor* Actor : LevelActorsToDelete) {
			Layout.DeleteObject(Actor);
		}
	}

	// The level's waypoints get their saved names (they may have been renamed) before any placed waypoint registers its
	// own, so a placed one doesn't find its name still held by a level one. Names are saved from version 7 on. Level
	// waypoints that hold each other's saved names, swapped included, get them all (LayoutWaypointNames::ApplyWaypointNames)
	const bool bFileHasWaypointNames = SaveFile.Version >= 7;
	if (bFileHasWaypointNames) {
		TArray<TPair<ABaseWaypoint*, FString>> LevelWaypointNames;
		for (const FLayoutSaveObject& SaveObject : SaveFile.Objects) {
			if (ABaseWaypoint* LevelWaypoint = SaveObject.LevelActor.IsEmpty() ? nullptr : Cast<ABaseWaypoint>(Layout.FindLevelObject(SaveObject.LevelActor))) {
				LevelWaypointNames.Emplace(LevelWaypoint, SaveObject.WaypointName);
			}
		}
		LayoutWaypointNames::ApplyWaypointNames(LevelWaypointNames);
	}

	int32 SkippedCount = 0;
	int32 MissingLevelObjectCount = 0;
	for (const FLayoutSaveObject& SaveObject : SaveFile.Objects) {
		const FTransform Transform(SaveObject.Rotation, SaveObject.Location, SaveObject.Scale);

		if (!SaveObject.LevelActor.IsEmpty()) {
			// A level object: move the one already in the level. It can't be brought back if it was deleted this session.
			if (AActor* Actor = Layout.FindLevelObject(SaveObject.LevelActor)) {
				Actor->SetActorTransform(Transform);
				// Its name was set above, before the placed objects
				ABaseWaypoint* LevelWaypoint = Cast<ABaseWaypoint>(Actor);
				if (LevelWaypoint) {
					if (bFileHasWaypointNames && LevelWaypoint->WaypointSets != SaveObject.WaypointSets) {
						LevelWaypoint->SetWaypointSets(SaveObject.WaypointSets);	// Started: leaves its sets and joins these
					}
					LoadArrivalSettings(*LevelWaypoint, SaveObject);
				}
				// A level's spawner keeps its own personality in older files (its asset's copy since its BeginPlay)
				ASpawnerWaypoint* LevelSpawner = Cast<ASpawnerWaypoint>(Actor);
				if (LevelSpawner && SaveFile.Version >= 14) {
					LevelSpawner->personality = LoadSpawnerPersonality(SaveObject);
				}
			} else {
				++MissingLevelObjectCount;
			}
			continue;
		}

		const int32* ModelTypeIndex = ModelTypes.Find(SaveObject.Type);
		int32 TypeIndex = ModelTypeIndex ? *ModelTypeIndex : Layout.FindObjectType(SaveObject.Type);
		// Saved before the escalator presets (2026-11-16): the two-lane one. Type names are ULayoutEditorSystem's (its
		// constructor): a renamed type gets its old name mapped here
		if (TypeIndex == INDEX_NONE && SaveObject.Type == TEXT("Escalator")) {
			TypeIndex = Layout.FindObjectType(TEXT("Escalator (2 lanes)"));
		}
		// A waypoint registers its name and joins its sets in BeginPlay, so they're set before that
		AActor* Actor = TypeIndex != INDEX_NONE ? Layout.SpawnObjectAt(TypeIndex, Transform, [&SaveObject, &LoadSpawnerPersonality, &LoadMixPersonality](AActor& NewActor) {
			// Made by the floorplan importer: the next Generate or Clear replaces it
			FLayoutObjectState::SetFromFloorplan(NewActor, SaveObject.bFromFloorplan);
			if (ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&NewActor)) {
				Waypoint->WaypointName = SaveObject.WaypointName;
				Waypoint->SetWaypointSets(SaveObject.WaypointSets);
				LoadArrivalSettings(*Waypoint, SaveObject);
			}
			// Before BeginPlay, so its lanes are first built with them
			if (ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(&NewActor)) {
				const int64 Flow = SaveObject.LaneFlow.IsEmpty() ? INDEX_NONE : StaticEnum<ECrowdLaneFlow>()->GetValueByNameString(SaveObject.LaneFlow);
				if (SaveObject.LaneCount >= 0) Zone->SetLaneCount(SaveObject.LaneCount);
				if (SaveObject.MaxAgentsInside >= 0) Zone->SetMaxAgentsInside(SaveObject.MaxAgentsInside);
				Zone->SetSettings(Flow == INDEX_NONE ? Zone->Flow : ECrowdLaneFlow(Flow),
					SaveObject.FlowMandatory >= 0 ? SaveObject.FlowMandatory != 0 : Zone->bFlowMandatory,
					SaveObject.BeltSpeed >= 0.f ? SaveObject.BeltSpeed : Zone->BeltSpeed,
					SaveObject.MaxHoldSeconds >= 0.f ? SaveObject.MaxHoldSeconds : Zone->MaxHoldSeconds);
			}
			if (ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(&NewActor); Escalator && SaveObject.EscalatorDown >= 0) {
				Escalator->SetRunsDown(SaveObject.EscalatorDown != 0);
			}
			// Before BeginPlay, so its links are first made with them
			if (ACrowdLift* Lift = Cast<ACrowdLift>(&NewActor)) {
				Lift->SetStops(SaveObject.LiftStops >= 0 ? SaveObject.LiftStops : Lift->StopCount, SaveObject.LiftSpacing >= 0.f ? SaveObject.LiftSpacing : Lift->StopSpacingMetres);
				if (SaveObject.LiftSpeed >= 0.f) Lift->SetSpeed(SaveObject.LiftSpeed);
				if (SaveObject.LiftRearDoors >= 0) Lift->SetRearDoorStops(SaveObject.LiftRearDoors);
			}
			if (ADensityArea* DensityArea = Cast<ADensityArea>(&NewActor)) {
				if (const TOptional<EFruinAreaType> AreaType = FindFruinAreaType(SaveObject.DensityAreaType)) {
					DensityArea->SetAreaType(*AreaType);
				}
			}
			if (ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&NewActor)) {
				if (SaveObject.BatchCount >= 0) {
					Spawner->batchCount = SaveObject.BatchCount;
				}
				if (SaveObject.SpawnDelay >= 0.f) {
					Spawner->spawnDelay = SaveObject.SpawnDelay;
				}
				if (SaveObject.SpawnArea.X >= 0.f && SaveObject.SpawnArea.Y >= 0.f) {
					Spawner->spawnLength = SaveObject.SpawnArea.X;
					Spawner->spawnWidth = SaveObject.SpawnArea.Y;
				}
				Spawner->personality = LoadSpawnerPersonality(SaveObject);
				Spawner->personalityMix.Reset();
				for (const FLayoutSaveMixEntry& Saved : SaveObject.PersonalityMix) {
					if (UCrowdPersonalityProfile* Profile = LoadMixPersonality(SaveObject, Saved)) {
						FPersonalityMixEntry& Entry = Spawner->personalityMix.AddDefaulted_GetRef();
						Entry.Profile = Profile;
						Entry.Weight = FMath::IsFinite(Saved.Weight) ? FMath::Clamp(Saved.Weight, 0.f, 100.f) : 0.f;
					}
				}
				Spawner->controllers.Reset();
				for (const FLayoutSaveStep& Step : SaveObject.Steps) {
					FControllerEntry Entry;
					if (FromSaveStep(Step, Entry)) {
						Spawner->controllers.Add(MoveTemp(Entry));
					}
				}
			}
		}) : nullptr;
		if (!Actor) {
			++SkippedCount;
		} else if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(Actor); Gate && !SaveObject.PlaneSize.IsZero()) {
			Gate->SetPlaneSize(SaveObject.PlaneSize);
		}
	}

	// The heatmap's settings (a file before version 13 has the defaults: standard tables, levels found in the navmesh)
	if (UHeatmapLayoutSubsystem* HeatmapLayout = UWorld::GetSubsystem<UHeatmapLayoutSubsystem>(Layout.GetWorld())) {
		HeatmapLayout->ApplyLayoutSettings(SaveFile.Heatmap.Settings, SaveFile.Heatmap.bAutoLevels);
	}

	// Clear undo after loading a layout, so undo will not bring back old changes from previous layout
	if (ULayoutUndoRedoSystem* Undo = UWorld::GetSubsystem<ULayoutUndoRedoSystem>(Layout.GetWorld())) {
		Undo->ClearHistory();
	}
	// A new layout is a new run: the crowd replay starts again from it
	if (UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(Layout.GetWorld())) {
		Replay->ResetRecording();
	}

	// The floorplan picture under the walls (or none: this layout's, not the one shown before). The walls it made were
	// flagged as they were spawned, above
	FString FloorplanError;
	bool bFloorplanLoaded = true;
	if (USiteImportSubsystem* SiteImport = UWorld::GetSubsystem<USiteImportSubsystem>(Layout.GetWorld())) {
		bFloorplanLoaded = ReadFloorplan(*SiteImport, GetReferenceDirectoryForFile(FilePath), SaveFile.Floorplan, FloorplanError);
	}

	OutMessage = FString::Printf(TEXT("Loaded %d objects from %s"), SaveFile.Objects.Num() - SkippedCount - MissingLevelObjectCount, *FileName);
	if (SkippedCount > 0) {
		OutMessage += FString::Printf(TEXT(" (%d skipped: unknown type)"), SkippedCount);
	}
	if (!AddedModels.IsEmpty()) {
		OutMessage += FString::Printf(TEXT(" (added to the palette from the layout: %s)"), *FString::Join(AddedModels, TEXT(", ")));
	}
	if (!ModelsUsedByName.IsEmpty()) {
		OutMessage += FString::Printf(TEXT(" (used the palette's model of the same name, which may differ: %s)"), *FString::Join(ModelsUsedByName, TEXT(", ")));
	}
	if (!FailedModels.IsEmpty()) {
		OutMessage += FString::Printf(TEXT(" (couldn't load the copy saved with the layout, see the Add section: %s)"), *FString::Join(FailedModels, TEXT(", ")));
	}
	if (!MissingModels.IsEmpty()) {
		OutMessage += FString::Printf(TEXT(" (models not in the palette and not saved with the layout: %s)"), *FString::Join(MissingModels, TEXT(", ")));
	}
	if (MissingLevelObjectCount > 0) {
		OutMessage += FString::Printf(TEXT(" (%d map objects were deleted earlier: restart to get them back)"), MissingLevelObjectCount);
	}
	if (!bFloorplanLoaded) {
		OutMessage += FString::Printf(TEXT(" (%s)"), *FloorplanError);
	}
	// The layout is as in the file: nothing to save yet
	if (ULayoutUndoRedoSystem* Undo = UWorld::GetSubsystem<ULayoutUndoRedoSystem>(Layout.GetWorld())) {
		Undo->MarkSaved();
	}
	return true;
}
