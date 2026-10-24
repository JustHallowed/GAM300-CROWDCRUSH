// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "LayoutSaveLoad.generated.h"

class ULayoutEditorSystem;

/** One placed object as stored in a layout file. */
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

	UPROPERTY()
	FVector2D PlaneSize = FVector2D::ZeroVector;	//Throughput gates only: width and height in cm before scaling. Zero keeps the default

	UPROPERTY()
	int32 NumberOfAgents = -1;	//Crowd spawners only: how many agents it spawns. -1 keeps the default

	UPROPERTY()
	float SpawnRadius = -1.f;	//Crowd spawners only: its WanderRadius in cm. -1 keeps the default
};

/**
 * Everything in a layout file. Unreal's reflection (UPROPERTY) converts this to JSON and back,
 * so adding a field to the file is just adding a UPROPERTY here.
 */
USTRUCT()
struct FLayoutSaveFile {
	GENERATED_BODY()

	UPROPERTY()
	int32 Version = 5;	//Current format version. Bump when the format changes. 2: waypoints are saved too. 3: the level's own objects too. 4: the level's throughput gates too. 5: crowd spawners too

	UPROPERTY()
	TArray<FLayoutSaveObject> Objects;
};

/**
 * Saves and loads layouts as JSON files in <Project>/Saved/Layouts.
 * Only handles files: the objects themselves are owned by ULayoutEditorSystem.
 */
class GAM300_API FLayoutSaveLoad {
public:
	/** Folder layouts are saved in: <Project>/Saved/Layouts */
	static FString GetLayoutDirectory();

	/** Names (without .json) of the saved layout files, sorted. */
	static TArray<FString> FindSavedLayouts();

	/** The name as it will be used for the file: spaces trimmed, characters not allowed in file names removed. */
	static FString CleanLayoutName(const FString& LayoutName);

	/** Writes every placed object to <LayoutName>.json. OutMessage describes the result for the UI. */
	static bool Save(const ULayoutEditorSystem& Layout, const FString& LayoutName, FString& OutMessage);

	/**
	 * Replaces the placed objects with the ones in <LayoutName>.json, and moves the level's own objects to where the file
	 * has them (deleting the ones it doesn't have). Keeps the current layout if the file can't be read.
	 */
	static bool Load(ULayoutEditorSystem& Layout, const FString& LayoutName, FString& OutMessage);
};
