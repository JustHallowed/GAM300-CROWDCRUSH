// Fill out your copyright notice in the Description page of Project Settings.

#include "LayoutSaveLoad.h"

#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "JsonObjectConverter.h"
#include "LayoutEditorSystem.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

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

	// Version 1 files were saved before waypoints were part of the layout: keep the current ones instead of leaving none
	const bool bFileHasWaypoints = SaveFile.Version >= 2;
	Layout.DeleteAllObjects(bFileHasWaypoints);

	int32 SkippedCount = 0;
	for (const FLayoutSaveObject& SaveObject : SaveFile.Objects) {
		const int32 TypeIndex = Layout.FindObjectType(SaveObject.Type);
		const FTransform Transform(SaveObject.Rotation, SaveObject.Location, SaveObject.Scale);
		if (TypeIndex == INDEX_NONE || !Layout.SpawnObjectAt(TypeIndex, Transform)) {
			++SkippedCount;
		}
	}

	OutMessage = FString::Printf(TEXT("Loaded %d objects from %s"), SaveFile.Objects.Num() - SkippedCount, *FileName);
	if (SkippedCount > 0) {
		OutMessage += FString::Printf(TEXT(" (%d skipped: unknown type)"), SkippedCount);
	}
	return true;
}
