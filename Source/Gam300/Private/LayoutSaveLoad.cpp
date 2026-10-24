// Fill out your copyright notice in the Description page of Project Settings.

#include "LayoutSaveLoad.h"

#include "CrowdSpawner.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "JsonObjectConverter.h"
#include "LayoutEditorSystem.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ThroughputTrigger.h"

namespace {
	/** Full path of <LayoutName>.json */
	FString GetLayoutFilePath(const FString& LayoutName) {
		return FLayoutSaveLoad::GetLayoutDirectory() / (FLayoutSaveLoad::CleanLayoutName(LayoutName) + TEXT(".json"));
	}
}

FString FLayoutSaveLoad::CleanLayoutName(const FString& LayoutName) {
	return FPaths::MakeValidFileName(LayoutName.TrimStartAndEnd());
}

FString FLayoutSaveLoad::GetLayoutDirectory() {
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Layouts"));
}

TArray<FString> FLayoutSaveLoad::FindSavedLayouts() {
	TArray<FString> FileNames;
	IFileManager::Get().FindFiles(FileNames, *(GetLayoutDirectory() / TEXT("*.json")), true, false);

	for (FString& FileName : FileNames) {
		FileName = FPaths::GetBaseFilename(FileName);	//"layout.json" -> "layout"
	}
	FileNames.Sort();
	return FileNames;
}

bool FLayoutSaveLoad::Save(const ULayoutEditorSystem& Layout, const FString& LayoutName, FString& OutMessage) {
	if (CleanLayoutName(LayoutName).IsEmpty()) {
		OutMessage = TEXT("Type a layout name first");
		return false;
	}

	const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();

	// Copy every placed object into the save struct, using its current transform so gizmo moves are saved
	FLayoutSaveFile SaveFile;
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
		if (const ACrowdSpawner* Spawner = Cast<ACrowdSpawner>(Object.Actor)) {
			SaveObject.NumberOfAgents = Spawner->NumberOfAgents;
			SaveObject.SpawnRadius = Spawner->WanderRadius;
		}
	}

	// Unreal's reflection converts the whole struct to JSON in one call
	FString JsonText;
	if (!FJsonObjectConverter::UStructToJsonObjectString(SaveFile, JsonText)) {
		OutMessage = TEXT("Could not convert the layout to JSON");
		return false;
	}

	const FString FilePath = GetLayoutFilePath(LayoutName);
	IFileManager::Get().MakeDirectory(*GetLayoutDirectory(), true);
	if (!FFileHelper::SaveStringToFile(JsonText, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) {
		OutMessage = FString::Printf(TEXT("Could not write %s"), *FilePath);
		return false;
	}

	OutMessage = FString::Printf(TEXT("Saved %d objects to %s"), SaveFile.Objects.Num(), *FPaths::GetCleanFilename(FilePath));
	return true;
}

bool FLayoutSaveLoad::Load(ULayoutEditorSystem& Layout, const FString& LayoutName, FString& OutMessage) {
	const FString FilePath = GetLayoutFilePath(LayoutName);
	const FString FileName = FPaths::GetCleanFilename(FilePath);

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

	// Older files were saved before waypoints (version 1), gates (versions 1-3) or crowd spawners (versions 1-4) were part
	// of the layout: keep the current ones instead of leaving none. Deleted spawners take their agents with them.
	const bool bFileHasWaypoints = SaveFile.Version >= 2;
	const bool bFileHasGates = SaveFile.Version >= 4;
	const bool bFileHasSpawners = SaveFile.Version >= 5;
	Layout.DeleteAllObjects(bFileHasWaypoints, bFileHasGates, bFileHasSpawners);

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

	int32 SkippedCount = 0;
	int32 MissingLevelObjectCount = 0;
	for (const FLayoutSaveObject& SaveObject : SaveFile.Objects) {
		const FTransform Transform(SaveObject.Rotation, SaveObject.Location, SaveObject.Scale);

		if (!SaveObject.LevelActor.IsEmpty()) {
			// A level object: move the one already in the level. It can't be brought back if it was deleted this session.
			if (AActor* Actor = Layout.FindLevelObject(SaveObject.LevelActor)) {
				Actor->SetActorTransform(Transform);
			} else {
				++MissingLevelObjectCount;
			}
			continue;
		}

		const int32 TypeIndex = Layout.FindObjectType(SaveObject.Type);
		// A spawner spawns its agents in BeginPlay, so its settings are set before that
		AActor* Actor = TypeIndex != INDEX_NONE ? Layout.SpawnObjectAt(TypeIndex, Transform, [&SaveObject](AActor& NewActor) {
			if (ACrowdSpawner* Spawner = Cast<ACrowdSpawner>(&NewActor)) {
				if (SaveObject.NumberOfAgents >= 0) {
					Spawner->NumberOfAgents = SaveObject.NumberOfAgents;
				}
				if (SaveObject.SpawnRadius >= 0.f) {
					Spawner->WanderRadius = SaveObject.SpawnRadius;
				}
			}
		}) : nullptr;
		if (!Actor) {
			++SkippedCount;
		} else if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(Actor); Gate && !SaveObject.PlaneSize.IsZero()) {
			Gate->SetPlaneSize(SaveObject.PlaneSize);
		}
	}

	OutMessage = FString::Printf(TEXT("Loaded %d objects from %s"), SaveFile.Objects.Num() - SkippedCount - MissingLevelObjectCount, *FileName);
	if (SkippedCount > 0) {
		OutMessage += FString::Printf(TEXT(" (%d skipped: unknown type)"), SkippedCount);
	}
	if (MissingLevelObjectCount > 0) {
		OutMessage += FString::Printf(TEXT(" (%d map objects were deleted earlier: restart to get them back)"), MissingLevelObjectCount);
	}
	return true;
}
