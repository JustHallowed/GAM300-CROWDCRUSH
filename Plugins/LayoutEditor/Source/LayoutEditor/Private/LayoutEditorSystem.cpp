// Fill out your copyright notice in the Description page of Project Settings.

#include "LayoutEditorSystem.h"
#include "LayoutObjectSettings.h"

#include "Components/ShapeComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CrowdEscalator.h"
#include "CrowdGantry.h"
#include "CrowdLiftActor.h"
#include "CrowdLaneZone.h"
#include "DensityArea.h"
#include "SpawnerWaypoint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Level.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "ThroughputTrigger.h"
#include "UObject/ConstructorHelpers.h"
#include "Waypoint.h"

DEFINE_LOG_CATEGORY_STATIC(LogLayoutEditor, Log, All);

namespace {
	const FName LayoutObjectTag(TEXT("LayoutObject"));

	/** BP_CCPawn only activates the transform gizmo on actors with this tag */
	const FName GizmoSelectableTag(TEXT("Selectable"));

	/**
	 * Gets an actor class ready to be edited in the game. A throughput gate's plane is hidden and ignores clicks by default:
	 * show its outline and arrow and let it be clicked. This overrides bShowPlaneInGame on gates placed in the level too.
	 * A lane zone is always drawn but ignores clicks by default too: let it be clicked (Visibility traces only).
	 */
	void PrepareForEditing(AActor& Actor) {
		if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(&Actor)) {
			Gate->SetShowPlaneInGame(true);
			Gate->SetClickable(true);
		}
		if (ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(&Actor)) Zone->SetClickable(true);
		if (ADensityArea* DensityArea = Cast<ADensityArea>(&Actor)) DensityArea->SetClickable(true);
	}

	/** How far above Location an actor class's pivot goes so it stands on the floor. Waypoints have their pivot at their feet. */
	double GetPivotHeight(TSubclassOf<AActor> ActorClass) {
		// The class default object's, as an object's own (GetPivotHeightAboveBase reads the CDO right: a lane zone its box's relative scale)
		return ULayoutEditorSystem::GetPivotHeightAboveBase(*ActorClass->GetDefaultObject<AActor>());
	}

	/** An actor class's root's own transform (its default scale: a Lane Zone's box is 10 m by 3 m by it) */
	FTransform GetDefaultRootTransform(TSubclassOf<AActor> ActorClass) {
		const USceneComponent* Root = ActorClass->GetDefaultObject<AActor>()->GetRootComponent();
		return Root ? Root->GetRelativeTransform() : FTransform::Identity;
	}

	/**
	 * The transform an actor class's object gets standing on Location at ActorScale (the actor's own): lifted by its pivot
	 * height (GetPivotHeight, at the class's default scale) as far as its Z scale stretches it; its root's default place
	 * and turn kept
	 */
	FTransform MakeStandingActorTransform(TSubclassOf<AActor> ActorClass, const FVector& Location, float Yaw, const FVector& ActorScale) {
		const FTransform DefaultRoot = GetDefaultRootTransform(ActorClass);
		const double DefaultScaleZ = DefaultRoot.GetScale3D().Z;
		const double Lift = FMath::IsNearlyZero(DefaultScaleZ) ? 0.0 : GetPivotHeight(ActorClass) * ActorScale.Z / DefaultScaleZ;
		// The root's default times this is the actor's scale
		const FVector OnTopOfRoot = ActorScale * FTransform::GetSafeScaleReciprocal(DefaultRoot.GetScale3D());
		return DefaultRoot * FTransform(FRotator(0.f, Yaw, 0.f), Location + FVector(0.0, 0.0, Lift), OnTopOfRoot);
	}

	/** Size of a static mesh in centimetres, never zero (so it can be divided by). */
	FVector GetMeshSize(const UStaticMesh& Mesh) {
		return (Mesh.GetBounds().BoxExtent * 2.0).ComponentMax(FVector(1.0));
	}

	/**
	 * Height of a mesh's pivot above its bottom at a Z scale. Basic shapes have their pivot in the middle (half their
	 * height), the floor on top (its whole thickness). Mirrored (negative ScaleZ), the mesh's top is at the bottom.
	 */
	double GetPivotHeightAboveBottom(const UStaticMesh& Mesh, double ScaleZ) {
		const FBoxSphereBounds Bounds = Mesh.GetBounds();
		return ScaleZ >= 0.0 ? (Bounds.BoxExtent.Z - Bounds.Origin.Z) * ScaleZ : (Bounds.BoxExtent.Z + Bounds.Origin.Z) * -ScaleZ;
	}
}

ULayoutEditorSystem::ULayoutEditorSystem() {
	// Loaded in the constructor so the meshes are always included in packaged builds
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	// The floor mesh of the engine's level templates (10 x 10 m, 0.5 m thick, pivot on its top), so placed floors look the same
	static ConstructorHelpers::FObjectFinder<UStaticMesh> TemplateFloorMesh(TEXT("/Engine/MapTemplates/SM_Template_Map_Floor.SM_Template_Map_Floor"));
	// The checkered grid on the floor of the engine's level templates is world-aligned, so the squares keep their size however a floor is scaled
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> GridMaterial(TEXT("/Engine/OpenWorldTemplate/LandscapeMaterial/MI_ProcGrid.MI_ProcGrid"));
	// The same waypoint Blueprint as placed in the levels: an AWaypoint with a visible, clickable cylinder
	static ConstructorHelpers::FClassFinder<AWaypoint> WaypointClass(TEXT("/Game/CustomBlueprints/waypointbp"));
	// The same for spawners: an ASpawnerWaypoint showing its spawn area (spawnWidth x spawnLength) and direction
	static ConstructorHelpers::FClassFinder<ASpawnerWaypoint> SpawnerClass(TEXT("/Game/CustomBlueprints/spawnerwaypointbp"));

	//Unreal buildin cube, ccylinder shapes
	WallTypeIndex = AddObjectType(TEXT("Wall"), CubeMesh.Object, FVector(4.0, 0.2, 3.0));
	PillarTypeIndex = AddObjectType(TEXT("Pillar"), CylinderMesh.Object, FVector(0.6, 0.6, 3.0));
	BarrierTypeIndex = AddObjectType(TEXT("Barrier"), CubeMesh.Object, FVector(2.0, 0.1, 1.0));
	BoxTypeIndex = AddObjectType(TEXT("Box"), CubeMesh.Object, FVector(1.0, 1.0, 1.0));
	FloorTypeIndex = AddObjectType(TEXT("Floor"), TemplateFloorMesh.Object, FVector(1.0, 1.0, 0.4), /*bSolidUnderneath*/ true, GridMaterial.Object);	// 10 x 10 m slab, 20 cm thick
	WaypointTypeIndex = AddObjectType(TEXT("Waypoint"), WaypointClass.Class ? TSubclassOf<AActor>(WaypointClass.Class) : TSubclassOf<AActor>(AWaypoint::StaticClass()));
	GateTypeIndex = AddObjectType(TEXT("Throughput Gate"), AThroughputTrigger::StaticClass());
	SpawnerTypeIndex = AddObjectType(TEXT("Spawner"), SpawnerClass.Class ? TSubclassOf<AActor>(SpawnerClass.Class) : TSubclassOf<AActor>(ASpawnerWaypoint::StaticClass()));
	// A corridor agents walk in lanes (hybrid navigation); its scale X and Y are its length and width in metres
	AddObjectType(TEXT("Lane Zone"), ACrowdLaneZone::StaticClass());
	// Ready-made escalators: a ramp with landings and sides and a one-way belted zone on it, two lanes or one; its pivot is
	// its foot and scale X, Y, Z its run, width and rise in metres
	EscalatorTypes.Add(AddObjectType(TEXT("Escalator (2 lanes)"), ACrowdEscalator::StaticClass()));
	EscalatorTypes.Add(AddObjectType(TEXT("Escalator (1 lane)"), ACrowdSingleLaneEscalator::StaticClass()));
	GantryTypes.Add(AddObjectType(TEXT("Gantry"), ACrowdGantry::StaticClass()));
	GantryTypes.Add(AddObjectType(TEXT("Gantry (accessible)"), ACrowdAccessibleGantry::StaticClass()));
	// A lift: one cabin between floors, a lobby at each stop and navmesh links between them; its pivot is on the lowest floor, its scale X and Y
	// the cabin's length (its door on the +X end) and width in metres
	AddObjectType(TEXT("Lift"), ACrowdLift::StaticClass());
	// Marks part of the station as a walkway, stairway or queuing area for the density heatmap's Fruin levels; its scale X,
	// Y, Z is its size in metres
	DensityAreaTypeIndex = AddObjectType(TEXT("Density Area"), ADensityArea::StaticClass());

	// The level's own floors, ramps, cubes...: listed and editable, but not in the Add palette
	FLayoutObjectType& LevelType = ObjectTypes.AddDefaulted_GetRef();
	LevelType.Name = TEXT("Level");
	LevelType.bLevelObject = true;
	NextIdPerType.Add(0);
	LevelObjectTypeIndex = ObjectTypes.Num() - 1;
}

void ULayoutEditorSystem::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);

	FWorldDelegates::LevelAddedToWorld.AddUObject(this, &ULayoutEditorSystem::HandleLevelAdded);
	FWorldDelegates::LevelRemovedFromWorld.AddUObject(this, &ULayoutEditorSystem::HandleLevelRemoved);

	ApplyMaterialSettings();
}

void ULayoutEditorSystem::ApplyMaterialSettings() {
	const ULayoutObjectSettings* Settings = ULayoutObjectSettings::Get();
	// Unset or missing: the types keep what the constructor gave them
	auto Apply = [this](TConstArrayView<int32> Types, const TSoftObjectPtr<UMaterialInterface>& Material) {
		if (Material.IsNull()) return;
		UMaterialInterface* Loaded = Material.LoadSynchronous();
		if (!Loaded) {
			UE_LOG(LogLayoutEditor, Warning, TEXT("Layout Objects material %s not found (not cooked?), objects keep their own"), *Material.ToString());
			return;
		}
		for (const int32 TypeIndex : Types) {
			if (ObjectTypes.IsValidIndex(TypeIndex)) ObjectTypes[TypeIndex].Material = Loaded;
		}
	};

	Apply({ WallTypeIndex }, Settings->WallMaterial);
	Apply({ PillarTypeIndex }, Settings->PillarMaterial);
	Apply({ BarrierTypeIndex }, Settings->BarrierMaterial);
	Apply({ BoxTypeIndex }, Settings->BoxMaterial);
	Apply(EscalatorTypes, Settings->EscalatorMaterial);
	Apply(GantryTypes, Settings->GantryMaterial);
	Apply({ FloorTypeIndex }, Settings->FloorMaterial);
}

void ULayoutEditorSystem::Deinitialize() {
	FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
	FWorldDelegates::LevelRemovedFromWorld.RemoveAll(this);

	Super::Deinitialize();
}

void ULayoutEditorSystem::OnWorldBeginPlay(UWorld& InWorld) {
	Super::OnWorldBeginPlay(InWorld);

	bAddStreamedLevels = true;
	for (const ULevel* Level : InWorld.GetLevels()) {
		if (Level && Level->bIsVisible) {
			AddLevelActors(*Level);
		}
	}
}

void ULayoutEditorSystem::AddLevelActors(const ULevel& Level) {
	for (AActor* Actor : Level.Actors) {
		if (!IsValid(Actor) || FindObject(Actor) != INDEX_NONE) {
			continue;
		}
		if (Actor->IsA<AWaypoint>()) {
			AddObject(Actor, WaypointTypeIndex);
		} else if (Actor->IsA<AThroughputTrigger>()) {
			AddObject(Actor, GateTypeIndex);
		} else if (Actor->IsA<ASpawnerWaypoint>()) {
			AddObject(Actor, SpawnerTypeIndex);
		}
	}

	// Only plain StaticMeshActors (the station geometry), so lights, sky, volumes and gameplay actors stay out of the list
	for (AActor* Actor : Level.Actors) {
		AStaticMeshActor* MeshActor = Cast<AStaticMeshActor>(Actor);
		if (!IsValid(MeshActor) || FindObject(MeshActor) != INDEX_NONE) {
			continue;
		}

		UStaticMeshComponent* MeshComponent = MeshActor->GetStaticMeshComponent();
		const UStaticMesh* Mesh = MeshComponent ? MeshComponent->GetStaticMesh() : nullptr;
		if (!Mesh) {
			continue;
		}

		// Level geometry is usually Static, which can't be moved while playing
		MeshComponent->SetMobility(EComponentMobility::Movable);
		AddObject(MeshActor, LevelObjectTypeIndex, Mesh->GetName());
	}
}

void ULayoutEditorSystem::HandleLevelAdded(ULevel* Level, UWorld* World) {
	if (Level && World == GetWorld() && bAddStreamedLevels) {
		AddLevelActors(*Level);
	}
}

void ULayoutEditorSystem::HandleLevelRemoved(ULevel* Level, UWorld* World) {
	if (World != GetWorld()) {
		return;
	}

	// Actors unloaded with their level aren't Destroy()ed, so HandleObjectDestroyed doesn't see them. A null Level means every level.
	Objects.RemoveAll([Level](const FLayoutObject& Object) {
		return !IsValid(Object.Actor) || !Level || Object.Actor->GetLevel() == Level;
	});
}

int32 ULayoutEditorSystem::AddObjectType(const FString& Name, UStaticMesh* Mesh, const FVector& Scale, bool bSolidUnderneath, UMaterialInterface* Material) {
	if (!Mesh) {
		// e.g. a built-in shape missing from a bad cook: say so rather than have it quietly vanish from the palette
		UE_LOG(LogLayoutEditor, Warning, TEXT("Object type %s has no mesh and isn't added"), *Name);
		return INDEX_NONE;
	}

	const int32 TypeIndex = AddTypeSlot();
	FLayoutObjectType& Type = ObjectTypes[TypeIndex];
	Type.Name = Name;
	Type.Mesh = Mesh;
	Type.Scale = Scale;
	Type.bSolidUnderneath = bSolidUnderneath;
	Type.Material = Material;
	return TypeIndex;
}

int32 ULayoutEditorSystem::AddObjectType(const FString& Name, TSubclassOf<AActor> ActorClass) {
	const int32 TypeIndex = AddTypeSlot();
	FLayoutObjectType& Type = ObjectTypes[TypeIndex];
	Type.Name = Name;
	Type.ActorClass = ActorClass;
	return TypeIndex;
}

int32 ULayoutEditorSystem::AddTypeSlot() {
	// A removed type's entry is free again (its objects were destroyed and the UI let go of it), so importing and
	// removing models over and over doesn't grow the list. It shows at the old position in the palette.
	const int32 FreeIndex = ObjectTypes.IndexOfByPredicate([](const FLayoutObjectType& Type) { return Type.bRemoved; });
	if (FreeIndex != INDEX_NONE) {
		ObjectTypes[FreeIndex] = FLayoutObjectType();
		NextIdPerType[FreeIndex] = 0;
		return FreeIndex;
	}

	ObjectTypes.AddDefaulted();
	NextIdPerType.Add(0);
	return ObjectTypes.Num() - 1;
}

void ULayoutEditorSystem::RemoveObjectType(int32 TypeIndex) {
	if (!ObjectTypes.IsValidIndex(TypeIndex) || ObjectTypes[TypeIndex].bLevelObject || ObjectTypes[TypeIndex].bRemoved) {
		return;
	}

	OnObjectTypeRemoved.Broadcast(TypeIndex);
	DestroyObjectsWhere([TypeIndex](const FLayoutObject& Object) { return Object.TypeIndex == TypeIndex; });

	// The entry stays in the array (objects and UIs refer to types by index), it's just no longer offered or found
	FLayoutObjectType& Type = ObjectTypes[TypeIndex];
	Type.bRemoved = true;
	Type.Mesh = nullptr;	// Lets the imported mesh be garbage collected
}

int32 ULayoutEditorSystem::GetObjectCountOfType(int32 TypeIndex) const {
	int32 Count = 0;
	for (const FLayoutObject& Object : Objects) {
		Count += (Object.TypeIndex == TypeIndex);
	}
	return Count;
}

AActor* ULayoutEditorSystem::SpawnObject(int32 TypeIndex, const FVector& Location, float Yaw, const FVector& SizeMultiplier,
	TFunction<void(AActor&)> BeforeBeginPlay) {
	if (!ObjectTypes.IsValidIndex(TypeIndex)) {
		return nullptr;
	}
	return SpawnObjectAt(TypeIndex, GetSpawnTransform(TypeIndex, Location, Yaw, SizeMultiplier), MoveTemp(BeforeBeginPlay));
}

FTransform ULayoutEditorSystem::GetSpawnTransform(int32 TypeIndex, const FVector& Location, float Yaw, const FVector& SizeMultiplier) const {
	if (!ObjectTypes.IsValidIndex(TypeIndex)) {
		return FTransform::Identity;
	}

	const FLayoutObjectType& Type = ObjectTypes[TypeIndex];
	// SpawnObjectAt takes the actor's whole transform; a new one starts at its class's own size (e.g. a Lane Zone's box is
	// 10 m by 3 m by its root's scale)
	if (Type.ActorClass) {
		const FVector ActorScale = GetDefaultRootTransform(Type.ActorClass).GetScale3D() * Type.Scale;
		return MakeStandingActorTransform(Type.ActorClass, Location, Yaw, ActorScale);
	}
	// Lift the object so it stands on Location, otherwise part of its body will be inside the ground
	const FVector Scale = Type.Scale * SizeMultiplier;
	const double Lift = Type.Mesh ? GetPivotHeightAboveBottom(*Type.Mesh, Scale.Z) : 0.0;
	return FTransform(FRotator(0.f, Yaw, 0.f), Location + FVector(0.0, 0.0, Lift), Scale);
}

AActor* ULayoutEditorSystem::SpawnObjectScaled(int32 TypeIndex, const FVector& Location, float Yaw, const FVector& ActorScale,
	TFunction<void(AActor&)> BeforeBeginPlay) {
	if (!ObjectTypes.IsValidIndex(TypeIndex) || !ObjectTypes[TypeIndex].ActorClass) {
		return nullptr;
	}
	const TSubclassOf<AActor> ActorClass = ObjectTypes[TypeIndex].ActorClass;
	FVector Scale = ActorScale;
	if (Scale.Z == 0.0) {
		Scale.Z = GetDefaultRootTransform(ActorClass).GetScale3D().Z;	// its class's own height
	}
	return SpawnObjectAt(TypeIndex, MakeStandingActorTransform(ActorClass, Location, Yaw, Scale), MoveTemp(BeforeBeginPlay));
}

AActor* ULayoutEditorSystem::SpawnObjectAt(int32 TypeIndex, const FTransform& Transform, TFunction<void(AActor&)> BeforeBeginPlay) {
	UWorld* World = GetWorld();
	if (!World || !ObjectTypes.IsValidIndex(TypeIndex)) {
		return nullptr;
	}

	const FLayoutObjectType& Type = ObjectTypes[TypeIndex];
	if (Type.bRemoved) {
		return nullptr;
	}

	if (Type.ActorClass) {
		// Deferred so BeforeBeginPlay runs before BeginPlay (in FinishSpawning). Transform is the actor's own (as saved,
		// undone or copied): not multiplied by its root's default scale, which would grow a Lane Zone on every load
		AActor* Actor = World->SpawnActorDeferred<AActor>(Type.ActorClass, Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn, ESpawnActorScaleMethod::OverrideRootScale);
		if (!Actor) {
			return nullptr;
		}
		// Before its construction script, which builds its parts
		if (ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(Actor); Zone && Type.Material) {
			Zone->PartsMaterial = Type.Material;
		}
		if (BeforeBeginPlay) {
			BeforeBeginPlay(*Actor);
		}
		Actor->FinishSpawning(Transform);
		AddObject(Actor, TypeIndex);
		return Actor;
	}

	if (!Type.Mesh) {
		return nullptr;
	}

	AStaticMeshActor* Actor = World->SpawnActorDeferred<AStaticMeshActor>(
		AStaticMeshActor::StaticClass(), Transform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Actor) {
		return nullptr;
	}

	// Movable so the object can be moved by the gizmo while the simulation runs
	Actor->SetMobility(EComponentMobility::Movable);
	Actor->GetStaticMeshComponent()->SetStaticMesh(Type.Mesh);
	if (Type.Material) {
		Actor->GetStaticMeshComponent()->SetMaterial(0, Type.Material);
	}
	// Treat the inside of the object as solid for navigation. Without this, a box taller than an agent
	// (e.g. a Box scaled up with the gizmo) gets walkable navmesh inside it, trapping agents there.
	// Off for imported models, which may have openings agents walk under (see FLayoutObjectType::bSolidUnderneath).
	Actor->GetStaticMeshComponent()->bFillCollisionUnderneathForNavmesh = Type.bSolidUnderneath;
	if (BeforeBeginPlay) {
		BeforeBeginPlay(*Actor);	// e.g. loading flags walls the floorplan importer made
	}
	Actor->FinishSpawning(Transform);

	AddObject(Actor, TypeIndex);
	return Actor;
}

void ULayoutEditorSystem::AddObject(AActor* Actor, int32 TypeIndex, const FString& BaseName) {
	Actor->Tags.AddUnique(LayoutObjectTag);
	// Level objects aren't tagged Selectable, but BP_CCPawn still lets them be clicked
	if (!ObjectTypes[TypeIndex].bLevelObject) {
		Actor->Tags.AddUnique(GizmoSelectableTag);
	}
	Actor->OnDestroyed.AddUniqueDynamic(this, &ULayoutEditorSystem::HandleObjectDestroyed);

	PrepareForEditing(*Actor);

	FLayoutObject& Object = Objects.AddDefaulted_GetRef();
	Object.Actor = Actor;
	Object.TypeIndex = TypeIndex;
	Object.Name = FString::Printf(TEXT("%s_%d"), BaseName.IsEmpty() ? *ObjectTypes[TypeIndex].Name : *BaseName, ++NextIdPerType[TypeIndex]);
}

bool ULayoutEditorSystem::DeleteObject(AActor* Actor) {
	if (!IsValid(Actor) || FindObject(Actor) == INDEX_NONE)
	{
		return false;
	}

	// HandleObjectDestroyed removes it from Objects
	Actor->Destroy();
	return true;
}

void ULayoutEditorSystem::DeleteAllObjects() {
	DeleteAllObjectsExcept([](int32) { return false; });
}

void ULayoutEditorSystem::DeleteAllObjectsExcept(TFunctionRef<bool(int32 TypeIndex)> KeepType) {
	auto ShouldDelete = [this, &KeepType](int32 TypeIndex) {
		return !ObjectTypes[TypeIndex].bLevelObject && !KeepType(TypeIndex);
	};

	DestroyObjectsWhere([&ShouldDelete](const FLayoutObject& Object) { return ShouldDelete(Object.TypeIndex); });

	// Start naming from Wall_1 again for the next layout
	for (int32 TypeIndex = 0; TypeIndex < NextIdPerType.Num(); ++TypeIndex) {
		if (ShouldDelete(TypeIndex)) {
			NextIdPerType[TypeIndex] = 0;
		}
	}
}

void ULayoutEditorSystem::DestroyObjectsWhere(TFunctionRef<bool(const FLayoutObject&)> ShouldDestroy) {
	Objects.RemoveAll([this, &ShouldDestroy](const FLayoutObject& Object) {
		if (!ShouldDestroy(Object)) {
			return false;
		}
		if (IsValid(Object.Actor)) {
			// Unbind first: HandleObjectDestroyed would otherwise change Objects while RemoveAll walks it
			Object.Actor->OnDestroyed.RemoveDynamic(this, &ULayoutEditorSystem::HandleObjectDestroyed);
			Object.Actor->Destroy();
		}
		return true;
	});
}

int32 ULayoutEditorSystem::FindObject(const AActor* Actor) const {
	if (!Actor)
	{
		return INDEX_NONE;
	}

	return Objects.IndexOfByPredicate([Actor](const FLayoutObject& Object) { return Object.Actor == Actor; });
}

bool ULayoutEditorSystem::IsLevelObject(const AActor* Actor) const {
	const int32 ObjectIndex = FindObject(Actor);
	return ObjectIndex != INDEX_NONE && ObjectTypes[Objects[ObjectIndex].TypeIndex].bLevelObject;
}

AActor* ULayoutEditorSystem::FindLevelObject(const FString& ActorName) const {
	for (const FLayoutObject& Object : Objects) {
		if (ObjectTypes[Object.TypeIndex].bLevelObject && IsValid(Object.Actor) && Object.Actor->GetName() == ActorName) {
			return Object.Actor;
		}
	}
	return nullptr;
}

const FString& ULayoutEditorSystem::GetObjectName(const FLayoutObject& Object) const {
	const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Object.Actor);
	return Waypoint && !Waypoint->GetWaypointName().IsEmpty() ? Waypoint->GetWaypointName() : Object.Name;
}

int32 ULayoutEditorSystem::GetPlacedObjectCount() const {
	int32 Count = 0;
	for (const FLayoutObject& Object : Objects) {
		Count += !ObjectTypes[Object.TypeIndex].bLevelObject;
	}
	return Count;
}

//All objects in layout except level own ones like floor
TArray<AActor*> ULayoutEditorSystem::GetPlacedActors() const {
	TArray<AActor*> Actors;
	for (const FLayoutObject& Object : Objects) {
		if (!ObjectTypes[Object.TypeIndex].bLevelObject) {
			Actors.Add(Object.Actor);
		}
	}
	return Actors;
}

TMap<const AActor*, int32> ULayoutEditorSystem::MapActorsToTypes() const {
	TMap<const AActor*, int32> TypeOfActor;
	TypeOfActor.Reserve(Objects.Num());
	for (const FLayoutObject& Object : Objects) {
		TypeOfActor.Add(Object.Actor, Object.TypeIndex);
	}
	return TypeOfActor;
}

int32 ULayoutEditorSystem::FindObjectType(const FString& TypeName) const {
	return ObjectTypes.IndexOfByPredicate([&TypeName](const FLayoutObjectType& Type) { return !Type.bRemoved && Type.Name == TypeName; });
}

bool ULayoutEditorSystem::IsWaypointType(int32 TypeIndex) const {
	return ObjectTypes.IsValidIndex(TypeIndex) && ObjectTypes[TypeIndex].ActorClass
		&& ObjectTypes[TypeIndex].ActorClass->IsChildOf<AWaypoint>();
}

bool ULayoutEditorSystem::IsGateType(int32 TypeIndex) const {
	return ObjectTypes.IsValidIndex(TypeIndex) && ObjectTypes[TypeIndex].ActorClass
		&& ObjectTypes[TypeIndex].ActorClass->IsChildOf<AThroughputTrigger>();
}

bool ULayoutEditorSystem::IsSpawnerType(int32 TypeIndex) const {
	return ObjectTypes.IsValidIndex(TypeIndex) && ObjectTypes[TypeIndex].ActorClass
		&& ObjectTypes[TypeIndex].ActorClass->IsChildOf<ASpawnerWaypoint>();
}

bool ULayoutEditorSystem::IsPlaceableType(int32 TypeIndex) const {
	return ObjectTypes.IsValidIndex(TypeIndex) && !ObjectTypes[TypeIndex].bLevelObject && !ObjectTypes[TypeIndex].bRemoved;
}

bool ULayoutEditorSystem::IsMeshType(int32 TypeIndex) const {
	return ObjectTypes.IsValidIndex(TypeIndex) && !ObjectTypes[TypeIndex].ActorClass && ObjectTypes[TypeIndex].Mesh;
}

FVector ULayoutEditorSystem::GetDefaultSize(int32 TypeIndex) const {
	if (!IsMeshType(TypeIndex)) {
		return FVector::ZeroVector;
	}
	const FLayoutObjectType& Type = ObjectTypes[TypeIndex];
	return GetMeshSize(*Type.Mesh) * Type.Scale.GetAbs() / 100.0;
}

namespace TypeLocalBounds {
	/** Adds a component's box in actor space to Box: shapes and meshes only (not arrows, text or editor sprites, which stick out) */
	void AddPrimitiveBounds(const USceneComponent& Component, const FTransform& ComponentToActor, FBox& Box) {
		const UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(&Component);
		if (!Primitive || Primitive->IsEditorOnly()) {
			return;
		}
		const UStaticMeshComponent* MeshComponent = Cast<UStaticMeshComponent>(Primitive);
		if (!Primitive->IsA<UShapeComponent>() && !(MeshComponent && MeshComponent->GetStaticMesh())) {
			return;
		}
		Box += Primitive->CalcBounds(ComponentToActor).GetBox();
	}

	/** A Blueprint component and those under it. The actor's root (a Blueprint without a native root) is the actor's space itself */
	void AddNodeBounds(const USCS_Node& Node, UBlueprintGeneratedClass* ActualClass, const FTransform& ParentToActor, bool bActorRoot, FBox& Box) {
		const USceneComponent* Template = Cast<USceneComponent>(Node.GetActualComponentTemplate(ActualClass));
		// Parts placed in world space (an escalator's ramp, a gantry's cabinets) are only placed by the actor itself
		if (!Template || Template->IsUsingAbsoluteLocation()) {
			return;
		}
		const FTransform ToActor = bActorRoot ? FTransform::Identity : Template->GetRelativeTransform() * ParentToActor;
		AddPrimitiveBounds(*Template, ToActor, Box);
		for (const USCS_Node* Child : Node.GetChildNodes()) {
			if (Child) {
				AddNodeBounds(*Child, ActualClass, ToActor, false, Box);
			}
		}
	}

	/** Box around an actor class's default components (native and Blueprint), in actor space. Invalid when it has none. */
	FBox GetClassLocalBox(TSubclassOf<AActor> ActorClass) {
		FBox Box(ForceInit);
		const AActor* Default = ActorClass ? ActorClass->GetDefaultObject<AActor>() : nullptr;
		if (!Default) {
			return Box;
		}

		const USceneComponent* Root = Default->GetRootComponent();
		for (const UActorComponent* Component : Default->GetComponents()) {
			const USceneComponent* SceneComponent = Cast<USceneComponent>(Component);
			if (!SceneComponent) {
				continue;
			}
			// Up the attachment to the root, whose transform is the actor's own
			FTransform ToActor = FTransform::Identity;
			bool bInActorSpace = true;
			for (const USceneComponent* Part = SceneComponent; Part && Part != Root; Part = Part->GetAttachParent()) {
				if (Part->IsUsingAbsoluteLocation()) {
					bInActorSpace = false;
					break;
				}
				ToActor = ToActor * Part->GetRelativeTransform();
			}
			if (bInActorSpace) {
				AddPrimitiveBounds(*SceneComponent, ToActor, Box);
			}
		}

		UBlueprintGeneratedClass* ActualClass = Cast<UBlueprintGeneratedClass>(ActorClass.Get());
		if (ActualClass) {
			bool bRootTaken = Root != nullptr;
			UBlueprintGeneratedClass::ForEachGeneratedClassInHierarchy(ActualClass, [&](const UBlueprintGeneratedClass* Class) {
				if (const USimpleConstructionScript* Script = Class->SimpleConstructionScript) {
					for (const USCS_Node* Node : Script->GetRootNodes()) {
						if (Node) {
							AddNodeBounds(*Node, ActualClass, FTransform::Identity, !bRootTaken, Box);
							bRootTaken = true;
						}
					}
				}
				return true;
			});
		}
		return Box;
	}
}

FBox ULayoutEditorSystem::GetTypeLocalBounds(int32 TypeIndex) const {
	if (!ObjectTypes.IsValidIndex(TypeIndex)) {
		return FBox(ForceInit);
	}
	const FLayoutObjectType& Type = ObjectTypes[TypeIndex];
	if (Type.ActorClass) {
		return TypeLocalBounds::GetClassLocalBox(Type.ActorClass);
	}
	return Type.Mesh ? Type.Mesh->GetBoundingBox() : FBox(ForceInit);
}

double ULayoutEditorSystem::GetPivotHeightAboveBase(const AActor& Actor) {
	if (const ADensityArea* DensityArea = Cast<ADensityArea>(&Actor)) {
		return DensityArea->GetHalfHeight();
	}
	// The middle of its box (an escalator's pivot is its foot: 0), as SpawnObject lifts it
	if (const ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(&Actor)) {
		return Zone->GetHalfHeight();
	}
	if (const AThroughputTrigger* Gate = Cast<AThroughputTrigger>(&Actor)) {
		return Gate->GetPlaneHalfHeight() * Actor.GetActorScale3D().Z;
	}
	if (const AStaticMeshActor* Block = Cast<AStaticMeshActor>(&Actor)) {
		const UStaticMesh* Mesh = Block->GetStaticMeshComponent() ? Block->GetStaticMeshComponent()->GetStaticMesh() : nullptr;
		return Mesh ? GetPivotHeightAboveBottom(*Mesh, Actor.GetActorScale3D().Z) : 0.0;
	}
	return 0.0;
}

FVector ULayoutEditorSystem::GetBlockSize(const AStaticMeshActor& Block) {
	const UStaticMesh* Mesh = Block.GetStaticMeshComponent() ? Block.GetStaticMeshComponent()->GetStaticMesh() : nullptr;
	return Mesh ? GetMeshSize(*Mesh) * Block.GetActorScale3D().GetAbs() / 100.0 : FVector::ZeroVector;
}

void ULayoutEditorSystem::SetBlockSize(AStaticMeshActor& Block, const FVector& SizeMetres) {
	const UStaticMesh* Mesh = Block.GetStaticMeshComponent() ? Block.GetStaticMeshComponent()->GetStaticMesh() : nullptr;
	if (!Mesh) {
		return;
	}

	const FVector OldScale = Block.GetActorScale3D();
	const FVector Sign(OldScale.X < 0.0 ? -1.0 : 1.0, OldScale.Y < 0.0 ? -1.0 : 1.0, OldScale.Z < 0.0 ? -1.0 : 1.0);
	const FVector NewScale = SizeMetres.ComponentMax(FVector(MinBlockSize)) * 100.0 / GetMeshSize(*Mesh) * Sign;

	// Keep the bottom where it is: most pivots are in the middle, so a taller block would sink into the floor
	const double PivotHeightChange = GetPivotHeightAboveBottom(*Mesh, NewScale.Z) - GetPivotHeightAboveBottom(*Mesh, OldScale.Z);
	Block.SetActorScale3D(NewScale);
	Block.AddActorWorldOffset(Block.GetActorUpVector() * PivotHeightChange);
}

int32 ULayoutEditorSystem::GetWaypointCount() const {
	int32 Count = 0;
	for (const FLayoutObject& Object : Objects) {
		Count += IsWaypointType(Object.TypeIndex);
	}
	return Count;
}

FBox ULayoutEditorSystem::GetLayoutBounds() const {
	FBox Bounds(ForceInit);
	for (const FLayoutObject& Object : Objects) {
		const AActor* Actor = Object.Actor;
		if (!IsValid(Actor) || Object.TypeIndex == LevelObjectTypeIndex) {
			continue;
		}

		FBox ActorBounds = Actor->GetComponentsBoundingBox(true);
		if (!ActorBounds.IsValid) {
			ActorBounds = FBox(Actor->GetActorLocation(), Actor->GetActorLocation());
		}
		Bounds += ActorBounds;
	}
	return Bounds;
}

bool ULayoutEditorSystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void ULayoutEditorSystem::HandleObjectDestroyed(AActor* DestroyedActor) {
	Objects.RemoveAll([DestroyedActor](const FLayoutObject& Object) { return Object.Actor == DestroyedActor; });
}
