#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "LayoutEditorSystem.generated.h"

class AStaticMeshActor;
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

	/**
	 * Material for the mesh, or for the parts of an actor-class lane zone (ACrowdLaneZone::PartsMaterial: escalators,
	 * gantries); null keeps the mesh's own. Set from ULayoutObjectSettings in Initialize where that has one.
	 */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> Material = nullptr;

	/** If set, this actor class is spawned instead of a mesh (e.g. waypoints, throughput gates, crowd spawners). */
	UPROPERTY()
	TSubclassOf<AActor> ActorClass;

	/**
	 * Objects that were already in the level when play started (floors, ramps, cubes). They are listed and can be
	 * moved and deleted, but aren't in the Add palette, and layouts save them by actor name instead of respawning them.
	 */
	UPROPERTY()
	bool bLevelObject = false;

	/**
	 * The navmesh treats everything under the object as solid (bFillCollisionUnderneathForNavmesh), so no walkable
	 * navmesh is made inside it. Right for boxes and walls; off for imported models, which may be arches or gantries
	 * that agents walk under.
	 */
	UPROPERTY()
	bool bSolidUnderneath = true;

	/**
	 * Removed (by the user, e.g. an imported model). Kept in the array because objects and the UI refer to types by
	 * index; it isn't in the palette and FindObjectType doesn't find it.
	 */
	UPROPERTY()
	bool bRemoved = false;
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

/** Fired when a type is removed from the palette, with its index in ULayoutEditorSystem::GetObjectTypes(). */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnObjectTypeRemoved, int32 /*TypeIndex*/);

// Owns the objects placed in the layout at runtime and the commands that change them. Contains no UI code.
UCLASS()
class LAYOUTEDITOR_API ULayoutEditorSystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	ULayoutEditorSystem();

	const TArray<FLayoutObjectType>& GetObjectTypes() const { return ObjectTypes; }
	const TArray<FLayoutObject>& GetObjects() const { return Objects; }

	/**
	 * Adds a placeable type showing Mesh, scaled by Scale (the built-in shapes are 1 m, so Scale is their size in metres;
	 * imported models use their own size). See FLayoutObjectType::bSolidUnderneath. Material replaces the mesh's own if set.
	 * Returns its index in GetObjectTypes(), or INDEX_NONE if Mesh is null.
	 */
	int32 AddObjectType(const FString& Name, UStaticMesh* Mesh, const FVector& Scale = FVector::OneVector, bool bSolidUnderneath = true,
		UMaterialInterface* Material = nullptr);

	/**
	 * Destroys every object of the type and takes the type out of the palette (see FLayoutObjectType::bRemoved).
	 * Any type except the level's own objects can be removed; the UI only offers it for imported models.
	 * OnObjectTypeRemoved fires first, while the objects still exist.
	 */
	void RemoveObjectType(int32 TypeIndex);

	/** Fired by RemoveObjectType before the type's objects are destroyed, so UIs can let go of them (gizmo, placing mode). */
	FOnObjectTypeRemoved OnObjectTypeRemoved;

private:
	/** Index of an empty entry in ObjectTypes (a removed one is reused, otherwise a new one is added) and its id counter. */
	int32 AddTypeSlot();

public:

	/** Number of objects of the given type currently placed. */
	int32 GetObjectCountOfType(int32 TypeIndex) const;

	/**
	 * Spawns an object of the given type standing on Location. Returns the new actor, or null on failure.
	 * SizeMultiplier scales a mesh type's default size (e.g. 2 on X makes a wall twice as long); actor-class types ignore it.
	 * BeforeBeginPlay as SpawnObjectAt's.
	 */
	AActor* SpawnObject(int32 TypeIndex, const FVector& Location, float Yaw = 0.f, const FVector& SizeMultiplier = FVector::OneVector,
		TFunction<void(AActor&)> BeforeBeginPlay = nullptr);

	/**
	 * SpawnObject for an actor-class type (null for a mesh type) at the actor's own scale (a gantry's or an escalator's is
	 * its size in metres; SpawnObject ignores the size for them): standing on Location at that scale, a Z of 0 keeping
	 * its class's own. BeforeBeginPlay as SpawnObjectAt's.
	 */
	AActor* SpawnObjectScaled(int32 TypeIndex, const FVector& Location, float Yaw, const FVector& ActorScale, TFunction<void(AActor&)> BeforeBeginPlay = nullptr);

	/**
	 * The transform SpawnObject gives a new object of the given type standing on Location (the placement ghost shows it
	 * there). Identity for an invalid type.
	 */
	FTransform GetSpawnTransform(int32 TypeIndex, const FVector& Location, float Yaw = 0.f, const FVector& SizeMultiplier = FVector::OneVector) const;

	/**
	 * Spawns an object with an exact transform, e.g. when loading a layout. Returns the new actor, or null on failure.
	 * BeforeBeginPlay sets up any object before its BeginPlay runs (e.g. the name a waypoint registers under, or a wall's
	 * FLayoutObjectState::FromFloorplanTag).
	 */
	AActor* SpawnObjectAt(int32 TypeIndex, const FTransform& Transform, TFunction<void(AActor&)> BeforeBeginPlay = nullptr);

	/** Destroys a placed object. Returns false if Actor was not placed through this system. */
	bool DeleteObject(AActor* Actor);

	/**
	 * Destroys every placed object. Names start again from _1 afterwards.
	 * Level objects (floors, ramps...) are never removed here, only one at a time with DeleteObject.
	 */
	void DeleteAllObjects();

	/** Like DeleteAllObjects, but keeps the objects of every type KeepType returns true for (e.g. the waypoints). */
	void DeleteAllObjectsExcept(TFunctionRef<bool(int32 TypeIndex)> KeepType);

	/** Index into GetObjects() for Actor, or INDEX_NONE if it is not a placed object. */
	int32 FindObject(const AActor* Actor) const;

	/** Every layout object's type index, in one pass (FindObject for each of many actors would be slow in a big layout). */
	TMap<const AActor*, int32> MapActorsToTypes() const;

	/** True if Actor is one of the level's own objects (see FLayoutObjectType::bLevelObject). */
	bool IsLevelObject(const AActor* Actor) const;

	/** The level object whose actor is called ActorName (its name in the level, not its list name), or null. */
	AActor* FindLevelObject(const FString& ActorName) const;

	/**
	 * The name to show for Object: a waypoint's or spawner's own name, which spawner steps target it by (from BeginPlay on),
	 * otherwise its list name, e.g. Wall_3.
	 */
	const FString& GetObjectName(const FLayoutObject& Object) const;

	/** Number of objects placed by the user, i.e. not counting level objects. */
	int32 GetPlacedObjectCount() const;

	/** The objects placed by the user (not level objects): what DeleteAllObjects deletes. */
	TArray<AActor*> GetPlacedActors() const;

	/** Index into GetObjectTypes() for TypeName (e.g. "Wall"), or INDEX_NONE if there is no such type. */
	int32 FindObjectType(const FString& TypeName) const;

	/** True if objects of this type are waypoints the crowd walks between. */
	bool IsWaypointType(int32 TypeIndex) const;

	/** True if objects of this type are throughput gates (AThroughputTrigger) counting the agents walking through them. */
	bool IsGateType(int32 TypeIndex) const;

	/** True if objects of this type are crowd spawners (ASpawnerWaypoint). */
	bool IsSpawnerType(int32 TypeIndex) const;

	/** True if objects of this type can be placed: not the level's own objects, not a removed imported model. */
	bool IsPlaceableType(int32 TypeIndex) const;

	/** True if objects of this type are blocks made from a mesh (not an actor class), so they can be given a size. */
	bool IsMeshType(int32 TypeIndex) const;

	/** The Waypoint and Spawner types (Add End Point / Add Start Point), or INDEX_NONE. */
	int32 GetWaypointType() const { return WaypointTypeIndex; }
	int32 GetSpawnerType() const { return SpawnerTypeIndex; }

	/** The Wall type (what generated floorplan walls are placed as), or INDEX_NONE. */
	int32 GetWallType() const { return WallTypeIndex; }

	/** The Density Area type (ADensityArea: a kind of area for the heatmap), or INDEX_NONE. */
	int32 GetDensityAreaType() const { return DensityAreaTypeIndex; }

	/** Smallest width, length or height a block can be given, in metres. */
	static constexpr double MinBlockSize = 0.05;

	/** Size in metres (X = length, Y = width, Z = height) of a new object of a mesh type, or zero for other types. */
	FVector GetDefaultSize(int32 TypeIndex) const;

	/**
	 * Box around a new object of the given type in its own space, i.e. relative to the transform GetSpawnTransform gives it
	 * (the placement ghost's size). A mesh type: its mesh's box. An actor-class type: its class's default components (native
	 * and Blueprint; shapes and meshes only), approximate where a Blueprint attaches to a named native component or the actor
	 * sizes its parts in its construction. Invalid when there is nothing to measure. Walks the class's components each call:
	 * cache it per type.
	 */
	FBox GetTypeLocalBounds(int32 TypeIndex) const;

	/**
	 * Height in cm of Actor's pivot above the point it stands on, as SpawnObject lifts it: a block's bottom, half a gate's
	 * plane, half a lane zone's box (an escalator's foot: zero), zero for waypoints and spawners. Ignores pitch and roll.
	 */
	static double GetPivotHeightAboveBase(const AActor& Actor);

	/** Size of a block in metres (its mesh's size times its scale), or zero if it has no mesh. */
	static FVector GetBlockSize(const AStaticMeshActor& Block);

	/** Gives a block a size in metres (at least MinBlockSize), keeping its bottom where it is. Mirrored blocks stay mirrored. */
	static void SetBlockSize(AStaticMeshActor& Block, const FVector& SizeMetres);

	/** Number of placed waypoints (including the level's own, see OnWorldBeginPlay). */
	int32 GetWaypointCount() const;

	/**
	 * Area covered by the station being built: every object except the level's own static meshes (a new map's sky sphere
	 * or landscape would make it kilometres wide). Invalid if nothing is placed.
	 */
	FBox GetLayoutBounds() const;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Adds the objects already in the level (waypoints, throughput gates, crowd spawners and static meshes) to the layout, so they can be moved, deleted and saved too. */
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

private:
	int32 AddObjectType(const FString& Name, TSubclassOf<AActor> ActorClass);

	/** Destroys the placed objects ShouldDestroy returns true for and removes them from Objects. */
	void DestroyObjectsWhere(TFunctionRef<bool(const FLayoutObject&)> ShouldDestroy);

	/**
	 * Tags Actor as selectable, tracks it in Objects and names it, e.g. Wall_3 (or BaseName_3 if BaseName is set).
	 * Also makes throughput gates visible and clickable in the game, including ones placed in the level.
	 */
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
	int32 WallTypeIndex = INDEX_NONE;
	int32 WaypointTypeIndex = INDEX_NONE;
	int32 GateTypeIndex = INDEX_NONE;
	int32 SpawnerTypeIndex = INDEX_NONE;
	int32 DensityAreaTypeIndex = INDEX_NONE;
	int32 FloorTypeIndex = INDEX_NONE;
	int32 PillarTypeIndex = INDEX_NONE;
	int32 BarrierTypeIndex = INDEX_NONE;
	int32 BoxTypeIndex = INDEX_NONE;
	/** Both escalators (2 lanes, 1 lane), both gantries (standard, accessible): one material setting each */
	TArray<int32> EscalatorTypes;
	TArray<int32> GantryTypes;

	/** Gives the types the materials in ULayoutObjectSettings (in Initialize: the settings' assets aren't loaded in the constructor). */
	void ApplyMaterialSettings();

	/** Set in OnWorldBeginPlay: from then on, levels that stream in are added (see HandleLevelAdded). */
	bool bAddStreamedLevels = false;
};
