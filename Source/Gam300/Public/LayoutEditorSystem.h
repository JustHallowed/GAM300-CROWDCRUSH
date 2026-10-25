#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "LayoutEditorSystem.generated.h"

class UMaterialInterface;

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

	/** Material for the mesh, or null to keep the mesh's own (e.g. the checkered grid on floors) */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> Material = nullptr;

	/** If set, this actor class is spawned instead of a mesh, standing on its pivot (e.g. waypoints). */
	UPROPERTY()
	TSubclassOf<AActor> ActorClass;

	/** Actor classes only: how far above the clicked point the pivot goes, in cm (e.g. half a throughput gate's height). */
	UPROPERTY()
	double SpawnHeight = 0.0;

	/**
	 * Objects that were already in the level when play started (floors, ramps, cubes). They are listed and can be
	 * moved and deleted, but aren't in the Add palette, and layouts save them by actor name instead of respawning them.
	 */
	UPROPERTY()
	bool bLevelObject = false;
};

/** An object the user has placed while the application is running, or one of the level's own objects. */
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

	/**
	 * Spawns an object with an exact transform, e.g. when loading a layout. Returns the new actor, or null on failure.
	 * BeforeBeginPlay can set up an actor-class object before its BeginPlay runs (e.g. a crowd spawner's agent count).
	 */
	AActor* SpawnObjectAt(int32 TypeIndex, const FTransform& Transform, TFunction<void(AActor&)> BeforeBeginPlay = nullptr);

	/** Destroys a placed object. Returns false if Actor was not placed through this system. */
	bool DeleteObject(AActor* Actor);

	/**
	 * Destroys every placed object, optionally keeping the waypoints, throughput gates and/or crowd spawners. Names start again
	 * from _1 afterwards. Level objects (floors, ramps...) are never removed here, only one at a time with DeleteObject.
	 */
	void DeleteAllObjects(bool bIncludeWaypoints = true, bool bIncludeGates = true, bool bIncludeSpawners = true);

	/** Index into GetObjects() for Actor, or INDEX_NONE if it is not a placed object. */
	int32 FindObject(const AActor* Actor) const;

	/** True if Actor is one of the level's own objects (see FLayoutObjectType::bLevelObject). */
	bool IsLevelObject(const AActor* Actor) const;

	/** The level object whose actor is called ActorName (its name in the level, not its list name), or null. */
	AActor* FindLevelObject(const FString& ActorName) const;

	/** Number of objects placed by the user, i.e. not counting level objects. */
	int32 GetPlacedObjectCount() const;

	/** Index into GetObjectTypes() for TypeName (e.g. "Wall"), or INDEX_NONE if there is no such type. */
	int32 FindObjectType(const FString& TypeName) const;

	/** True if objects of this type are waypoints the crowd walks between. */
	bool IsWaypointType(int32 TypeIndex) const;

	/** True if objects of this type are throughput gates. */
	bool IsGateType(int32 TypeIndex) const;

	/** True if objects of this type are crowd spawners. */
	bool IsSpawnerType(int32 TypeIndex) const;

	/** Number of placed waypoints (including the level's own, see OnWorldBeginPlay). */
	int32 GetWaypointCount() const;

	/**
	 * Area covered by the station being built: every object except the level's own static meshes (a new map's sky sphere
	 * or landscape would make it kilometres wide), with crowd spawners' spawn radius. Invalid if nothing is placed.
	 */
	FBox GetLayoutBounds() const;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Adds the objects already in the level (waypoints, throughput gates, crowd spawners and static meshes) to the layout, so they can be moved, deleted and saved too. */
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

private:
	void AddObjectType(const TCHAR* Name, UStaticMesh* Mesh, const FVector& Scale, UMaterialInterface* Material = nullptr);
	void AddObjectType(const TCHAR* Name, TSubclassOf<AActor> ActorClass, double SpawnHeight = 0.0);

	/** Tags Actor as selectable, tracks it in Objects and names it, e.g. Wall_3 (or BaseName_3 if BaseName is set). */
	void AddObject(AActor* Actor, int32 TypeIndex, const FString& BaseName = FString());

	/** Adds Level's waypoints, throughput gates, crowd spawners and static mesh actors that aren't in the layout yet. */
	void AddLevelActors(const ULevel& Level);

	/** World Partition streams parts of the level in and out while playing; keep their objects in the list in step. */
	void HandleLevelAdded(ULevel* Level, UWorld* World);
	void HandleLevelRemoved(ULevel* Level, UWorld* World);

	/** Keeps Objects in sync when a placed actor is destroyed by anything (Delete button, gizmo, gameplay). */
	UFUNCTION()
	void HandleObjectDestroyed(AActor* DestroyedActor);

	UPROPERTY()
	TArray<FLayoutObjectType> ObjectTypes;	//What to be placed in the world, e.g. Wall, Pillar, etc.

	UPROPERTY()
	TArray<FLayoutObject> Objects;	//The objects that have been placed in the world

	/** Per-type counters used to name new objects: Wall_1, Wall_2, ... */
	TArray<int32> NextIdPerType;

	int32 LevelObjectTypeIndex = INDEX_NONE;

	/** Set in OnWorldBeginPlay: from then on, levels that stream in are added (see HandleLevelAdded). */
	bool bAddStreamedLevels = false;
};
