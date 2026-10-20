// Fill out your copyright notice in the Description page of Project Settings.

#include "LayoutEditorSystem.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "UObject/ConstructorHelpers.h"
#include "Waypoint.h"

DEFINE_LOG_CATEGORY_STATIC(LogLayoutEditor, Log, All);

namespace {
	const FName LayoutObjectTag(TEXT("LayoutObject"));

	/** BP_CCPawn only activates the transform gizmo on actors with this tag */
	const FName GizmoSelectableTag(TEXT("Selectable"));
}

ULayoutEditorSystem::ULayoutEditorSystem() {
	// Loaded in the constructor so the meshes are always included in packaged builds
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	// The same waypoint Blueprint as placed in the levels: an AWaypoint with a visible, clickable cylinder
	static ConstructorHelpers::FClassFinder<AWaypoint> WaypointClass(TEXT("/Game/CustomBlueprints/waypointbp"));

	//Unreal buildin cube, ccylinder shapes
	AddObjectType(TEXT("Wall"), CubeMesh.Object, FVector(4.0, 0.2, 3.0));
	AddObjectType(TEXT("Pillar"), CylinderMesh.Object, FVector(0.6, 0.6, 3.0));
	AddObjectType(TEXT("Barrier"), CubeMesh.Object, FVector(2.0, 0.1, 1.0));
	AddObjectType(TEXT("Box"), CubeMesh.Object, FVector(1.0, 1.0, 1.0));
	AddObjectType(TEXT("Waypoint"), WaypointClass.Class ? TSubclassOf<AActor>(WaypointClass.Class) : TSubclassOf<AActor>(AWaypoint::StaticClass()));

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
}

void ULayoutEditorSystem::Deinitialize() {
	FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
	FWorldDelegates::LevelRemovedFromWorld.RemoveAll(this);

	Super::Deinitialize();
}

void ULayoutEditorSystem::OnWorldBeginPlay(UWorld& InWorld) {
	Super::OnWorldBeginPlay(InWorld);

	for (const ULevel* Level : InWorld.GetLevels()) {
		if (Level && Level->bIsVisible) {
			AddLevelActors(*Level);
		}
	}
}

void ULayoutEditorSystem::AddLevelActors(const ULevel& Level) {
	const int32 WaypointTypeIndex = FindObjectType(TEXT("Waypoint"));
	for (AActor* Actor : Level.Actors) {
		if (AWaypoint* Waypoint = Cast<AWaypoint>(Actor); IsValid(Waypoint) && FindObject(Waypoint) == INDEX_NONE) {
			AddObject(Waypoint, WaypointTypeIndex);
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
	// Before BeginPlay, OnWorldBeginPlay adds every loaded level at once
	if (Level && World == GetWorld() && World->HasBegunPlay()) {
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

int32 ULayoutEditorSystem::AddObjectType(const FString& Name, UStaticMesh* Mesh, const FVector& Scale, bool bSolidUnderneath) {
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
	return TypeIndex;
}

void ULayoutEditorSystem::AddObjectType(const FString& Name, TSubclassOf<AActor> ActorClass) {
	FLayoutObjectType& Type = ObjectTypes[AddTypeSlot()];
	Type.Name = Name;
	Type.ActorClass = ActorClass;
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

AActor* ULayoutEditorSystem::SpawnObject(int32 TypeIndex, const FVector& Location, float Yaw) {
	if (!ObjectTypes.IsValidIndex(TypeIndex)) {
		return nullptr;
	}

	const FLayoutObjectType& Type = ObjectTypes[TypeIndex];

	// Basic shapes have their pivot at the centre, so lift by half the height to stand on Location, otherwise half of its body will be inside the ground.
	// Actor classes (waypoints) already have their pivot at their feet.
	const double HalfHeight = Type.Mesh && !Type.ActorClass ? Type.Mesh->GetBounds().BoxExtent.Z * Type.Scale.Z : 0.0;
	const FTransform Transform(FRotator(0.f, Yaw, 0.f), Location + FVector(0.0, 0.0, HalfHeight), Type.Scale);

	return SpawnObjectAt(TypeIndex, Transform);
}

AActor* ULayoutEditorSystem::SpawnObjectAt(int32 TypeIndex, const FTransform& Transform) {
	UWorld* World = GetWorld();
	if (!World || !ObjectTypes.IsValidIndex(TypeIndex)) {
		return nullptr;
	}

	const FLayoutObjectType& Type = ObjectTypes[TypeIndex];
	if (Type.bRemoved) {
		return nullptr;
	}

	if (Type.ActorClass) {
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AActor* Actor = World->SpawnActor<AActor>(Type.ActorClass, Transform, SpawnParams);
		if (!Actor) {
			return nullptr;
		}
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
	// Treat the inside of the object as solid for navigation. Without this, a box taller than an agent
	// (e.g. a Box scaled up with the gizmo) gets walkable navmesh inside it, trapping agents there.
	// Off for imported models, which may have openings agents walk under (see FLayoutObjectType::bSolidUnderneath).
	Actor->GetStaticMeshComponent()->bFillCollisionUnderneathForNavmesh = Type.bSolidUnderneath;
	Actor->FinishSpawning(Transform);

	AddObject(Actor, TypeIndex);
	return Actor;
}

void ULayoutEditorSystem::AddObject(AActor* Actor, int32 TypeIndex, const FString& BaseName) {
	Actor->Tags.AddUnique(LayoutObjectTag);
	// BP_CCPawn puts the gizmo on Selectable actors clicked in the world. Level objects are left out so clicking
	// the ground doesn't grab the floor; they are selected from the list instead.
	if (!ObjectTypes[TypeIndex].bLevelObject) {
		Actor->Tags.AddUnique(GizmoSelectableTag);
	}
	Actor->OnDestroyed.AddUniqueDynamic(this, &ULayoutEditorSystem::HandleObjectDestroyed);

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

void ULayoutEditorSystem::DeleteAllObjects(bool bIncludeWaypoints) {
	auto ShouldDelete = [this, bIncludeWaypoints](int32 TypeIndex) {
		return !ObjectTypes[TypeIndex].bLevelObject && (bIncludeWaypoints || !IsWaypointType(TypeIndex));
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

int32 ULayoutEditorSystem::GetPlacedObjectCount() const {
	int32 Count = 0;
	for (const FLayoutObject& Object : Objects) {
		Count += !ObjectTypes[Object.TypeIndex].bLevelObject;
	}
	return Count;
}

int32 ULayoutEditorSystem::FindObjectType(const FString& TypeName) const {
	return ObjectTypes.IndexOfByPredicate([&TypeName](const FLayoutObjectType& Type) { return !Type.bRemoved && Type.Name == TypeName; });
}

bool ULayoutEditorSystem::IsWaypointType(int32 TypeIndex) const {
	return ObjectTypes.IsValidIndex(TypeIndex) && ObjectTypes[TypeIndex].ActorClass
		&& ObjectTypes[TypeIndex].ActorClass->IsChildOf<AWaypoint>();
}

int32 ULayoutEditorSystem::GetWaypointCount() const {
	int32 Count = 0;
	for (const FLayoutObject& Object : Objects) {
		Count += IsWaypointType(Object.TypeIndex);
	}
	return Count;
}

bool ULayoutEditorSystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void ULayoutEditorSystem::HandleObjectDestroyed(AActor* DestroyedActor) {
	Objects.RemoveAll([DestroyedActor](const FLayoutObject& Object) { return Object.Actor == DestroyedActor; });
}
