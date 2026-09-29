// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "LayoutEditorSystem.generated.h"

class UStaticMesh;

/** A kind of object the user can place, e.g. Wall or Pillar. */
USTRUCT()
struct FLayoutObjectType {
	GENERATED_BODY()

	UPROPERTY()
	FString Name;

	/** Spawned as a StaticMeshActor showing this mesh. Unused when ActorClass is set. */
	UPROPERTY()
	TObjectPtr<UStaticMesh> Mesh = nullptr;

	/** Scale applied to the mesh. The engine basic shapes are 1m in size, so this is the size in metres. */
	UPROPERTY()
	FVector Scale = FVector::OneVector;

	/** If set, this actor class is spawned instead of a mesh, standing on its pivot (e.g. waypoints). */
	UPROPERTY()
	TSubclassOf<AActor> ActorClass;
};

/** An object the user has placed while the application is running. */
USTRUCT()
struct FLayoutObject {
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<AActor> Actor = nullptr;

	UPROPERTY()
	int32 TypeIndex = INDEX_NONE;

	UPROPERTY()
	FString Name;
};

/**
 * Owns the objects placed in the layout at runtime and the commands that change them.
 * Contains no UI code: the ImGui panels (and later Qt) call these functions.
 */
UCLASS()
class GAM300_API ULayoutEditorSystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	ULayoutEditorSystem();

	const TArray<FLayoutObjectType>& GetObjectTypes() const { return ObjectTypes; }
	const TArray<FLayoutObject>& GetObjects() const { return Objects; }

	/** Spawns an object of the given type standing on Location. Returns the new actor, or null on failure. */
	AActor* SpawnObject(int32 TypeIndex, const FVector& Location, float Yaw = 0.f);

	/** Spawns an object with an exact transform, e.g. when loading a layout. Returns the new actor, or null on failure. */
	AActor* SpawnObjectAt(int32 TypeIndex, const FTransform& Transform);

	/** Destroys a placed object. Returns false if Actor was not placed through this system. */
	bool DeleteObject(AActor* Actor);

	/** Destroys every placed object, or every one except the waypoints. Names start again from _1 afterwards. */
	void DeleteAllObjects(bool bIncludeWaypoints = true);

	/** Index into GetObjects() for Actor, or INDEX_NONE if it is not a placed object. */
	int32 FindObject(const AActor* Actor) const;

	/** Index into GetObjectTypes() for TypeName (e.g. "Wall"), or INDEX_NONE if there is no such type. */
	int32 FindObjectType(const FString& TypeName) const;

	/** True if objects of this type are waypoints the crowd walks between. */
	bool IsWaypointType(int32 TypeIndex) const;

	/** Number of placed waypoints (including the level's own, see OnWorldBeginPlay). */
	int32 GetWaypointCount() const;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	/** Adds the waypoints already placed in the level to the layout, so they can be moved, deleted and saved too. */
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

private:
	void AddObjectType(const TCHAR* Name, UStaticMesh* Mesh, const FVector& Scale);
	void AddObjectType(const TCHAR* Name, TSubclassOf<AActor> ActorClass);

	/** Tags Actor as selectable, tracks it in Objects and names it, e.g. Wall_3. */
	void AddObject(AActor* Actor, int32 TypeIndex);

	/** Keeps Objects in sync when a placed actor is destroyed by anything (Delete button, gizmo, gameplay). */
	UFUNCTION()
	void HandleObjectDestroyed(AActor* DestroyedActor);

	UPROPERTY()
	TArray<FLayoutObjectType> ObjectTypes;	//What to be placed in the world, e.g. Wall, Pillar, etc.

	UPROPERTY()
	TArray<FLayoutObject> Objects;	//The objects that have been placed in the world

	/** Per-type counters used to name new objects: Wall_1, Wall_2, ... */
	TArray<int32> NextIdPerType;
};
