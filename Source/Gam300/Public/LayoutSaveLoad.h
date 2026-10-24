// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "LayoutSaveLoad.generated.h"

class ULayoutEditorSystem;

/**
 * One placed object as stored in a layout file. Only the type and transform are stored: actor classes (waypoints,
 * throughput gates) come back with their class defaults, so e.g. a gate's Plane Size set in the level isn't kept.
 */
USTRUCT()
struct FLayoutSaveObject {
	GENERATED_BODY()

	UPROPERTY()
	FString Type;	//Type name, e.g. "Wall". Saved by name so adding new types doesn't break old files

	UPROPERTY()
	FVector Location = FVector::ZeroVector;	//Unreal units (cm)

	UPROPERTY()
	FRotator Rotation = FRotator::ZeroRotator;	//Degrees

	UPROPERTY()
	FVector Scale = FVector::OneVector;

	UPROPERTY()
	FString LevelActor;	//Level objects only: the actor's name in the level, found again on load instead of spawning a new one
};

/**
 * An imported model (UModelImportSubsystem) used by the layout's objects. A copy of its files is saved next to the
 * layout, so the layout still loads after the model was removed from the palette, or on another computer.
 */
USTRUCT()
struct FLayoutSaveModel {
	GENERATED_BODY()

	UPROPERTY()
	FString Name;	//Type name the objects use (FLayoutSaveObject::Type). The model may have another name when loaded

	UPROPERTY()
	FString Hash;	//MD5 of the model's files (32 hex digits), to find it in the palette even if it was renamed. Empty if unknown

	UPROPERTY()
	FString File;	//Model file in the layout's model folder, e.g. "Duck/Duck.glb". Empty if it couldn't be copied there
};

/**
 * Everything in a layout file. Unreal's reflection (UPROPERTY) converts this to JSON and back,
 * so adding a field to the file is just adding a UPROPERTY here.
 */
USTRUCT()
struct FLayoutSaveFile {
	GENERATED_BODY()

	UPROPERTY()
	int32 Version = 5;	//Current format version. Bump when the format changes. 2: waypoints are saved too. 3: the level's own objects too. 4: imported models, copied to <name>_Models. 5: throughput gates

	UPROPERTY()
	TArray<FLayoutSaveObject> Objects;

	UPROPERTY()
	TArray<FLayoutSaveModel> Models;
};

/**
 * Saves and loads layouts as JSON files in <Project>/Saved/Layouts, with copies of the imported models they use in
 * <name>_Models next to the file. Only handles files: the objects themselves are owned by ULayoutEditorSystem.
 */
class GAM300_API FLayoutSaveLoad {
public:
	/** Folder layouts are saved in: <Project>/Saved/Layouts */
	static FString GetLayoutDirectory();

	/** Folder the layout's imported models are copied to: <Project>/Saved/Layouts/<LayoutName>_Models */
	static FString GetModelDirectory(const FString& LayoutName);

	/** Names (without .json) of the saved layout files, sorted. */
	static TArray<FString> FindSavedLayouts();

	/** The name as it will be used for the file: spaces trimmed, characters not allowed in file names removed. */
	static FString CleanLayoutName(const FString& LayoutName);

	/**
	 * Writes every placed object to <LayoutName>.json, and copies the imported models they use to <LayoutName>_Models
	 * (replacing what was there). A model with no complete copy in the cache is copied from the layout's previous copy.
	 * Returns false if nothing was saved, and also if the file was saved but some models couldn't be copied with it.
	 * OutMessage describes the result for the UI.
	 */
	static bool Save(const ULayoutEditorSystem& Layout, const FString& LayoutName, FString& OutMessage);

	/**
	 * Replaces the placed objects with the ones in <LayoutName>.json, and moves the level's own objects to where the file
	 * has them (deleting the ones it doesn't have). Keeps the current layout if the file can't be read.
	 * Imported models are found in the palette by hash; ones that aren't there are imported from <LayoutName>_Models.
	 */
	static bool Load(ULayoutEditorSystem& Layout, const FString& LayoutName, FString& OutMessage);
};
