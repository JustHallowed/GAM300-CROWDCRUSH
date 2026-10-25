// Fill out your copyright notice in the Description page of Project Settings.

#include "LayoutEditorSystem.h"

#include "Components/StaticMeshComponent.h"
#include "CrowdSpawner.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "ThroughputTrigger.h"
#include "UObject/ConstructorHelpers.h"
#include "Waypoint.h"

namespace {
	const FName LayoutObjectTag(TEXT("LayoutObject"));

	/** BP_CCPawn only activates the transform gizmo on actors with this tag */
	const FName GizmoSelectableTag(TEXT("Selectable"));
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

	//Unreal buildin cube, ccylinder shapes
	AddObjectType(TEXT("Wall"), CubeMesh.Object, FVector(4.0, 0.2, 3.0));
	AddObjectType(TEXT("Pillar"), CylinderMesh.Object, FVector(0.6, 0.6, 3.0));
	AddObjectType(TEXT("Barrier"), CubeMesh.Object, FVector(2.0, 0.1, 1.0));
	AddObjectType(TEXT("Box"), CubeMesh.Object, FVector(1.0, 1.0, 1.0));
	AddObjectType(TEXT("Floor"), TemplateFloorMesh.Object, FVector(1.0, 1.0, 0.4), GridMaterial.Object);	// 10 x 10 m slab, 20 cm thick
	AddObjectType(TEXT("Waypoint"), WaypointClass.Class ? TSubclassOf<AActor>(WaypointClass.Class) : TSubclassOf<AActor>(AWaypoint::StaticClass()));
	// The gate's plane is centred on its pivot, so lift it by half its height to stand it on the floor
	AddObjectType(TEXT("Throughput Gate"), AThroughputTrigger::StaticClass(), 0.5 * GetDefault<AThroughputTrigger>()->PlaneSize.Y);
	AddObjectType(TEXT("Crowd Spawner"), ACrowdSpawner::StaticClass());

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

	bAddStreamedLevels = true;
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

	const int32 GateTypeIndex = FindObjectType(TEXT("Throughput Gate"));
	for (AActor* Actor : Level.Actors) {
		if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(Actor); IsValid(Gate) && FindObject(Gate) == INDEX_NONE) {
			AddObject(Gate, GateTypeIndex);
		}
	}

	const int32 SpawnerTypeIndex = FindObjectType(TEXT("Crowd Spawner"));
	for (AActor* Actor : Level.Actors) {
		if (ACrowdSpawner* Spawner = Cast<ACrowdSpawner>(Actor); IsValid(Spawner) && FindObject(Spawner) == INDEX_NONE) {
			AddObject(Spawner, SpawnerTypeIndex);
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

void ULayoutEditorSystem::AddObjectType(const TCHAR* Name, UStaticMesh* Mesh, const FVector& Scale, UMaterialInterface* Material) {
	FLayoutObjectType& Type = ObjectTypes.AddDefaulted_GetRef();
	Type.Name = Name;
	Type.Mesh = Mesh;
	Type.Scale = Scale;
	Type.Material = Material;

	NextIdPerType.Add(0);
}

void ULayoutEditorSystem::AddObjectType(const TCHAR* Name, TSubclassOf<AActor> ActorClass, double SpawnHeight) {
	FLayoutObjectType& Type = ObjectTypes.AddDefaulted_GetRef();
	Type.Name = Name;
	Type.ActorClass = ActorClass;
	Type.SpawnHeight = SpawnHeight;

	NextIdPerType.Add(0);
}

AActor* ULayoutEditorSystem::SpawnObject(int32 TypeIndex, const FVector& Location, float Yaw) {
	if (!ObjectTypes.IsValidIndex(TypeIndex)) {
		return nullptr;
	}

	const FLayoutObjectType& Type = ObjectTypes[TypeIndex];

	// Lift the object so it stands on Location, otherwise part of its body will be inside the ground.
	// Basic shapes have their pivot in the middle, so they're lifted by half their height.
	// The floor's pivot is on top, so it's lifted by its whole thickness. Actor classes use their SpawnHeight instead.
	double Lift = Type.SpawnHeight;
	if (!Type.ActorClass && Type.Mesh) {
		const FBoxSphereBounds Bounds = Type.Mesh->GetBounds();
		Lift = (Bounds.BoxExtent.Z - Bounds.Origin.Z) * Type.Scale.Z;
	}
	const FTransform Transform(FRotator(0.f, Yaw, 0.f), Location + FVector(0.0, 0.0, Lift), Type.Scale);

	return SpawnObjectAt(TypeIndex, Transform);
}

AActor* ULayoutEditorSystem::SpawnObjectAt(int32 TypeIndex, const FTransform& Transform, TFunction<void(AActor&)> BeforeBeginPlay) {
	UWorld* World = GetWorld();
	if (!World || !ObjectTypes.IsValidIndex(TypeIndex)) {
		return nullptr;
	}

	const FLayoutObjectType& Type = ObjectTypes[TypeIndex];

	if (Type.ActorClass) {
		// Deferred so BeforeBeginPlay runs before BeginPlay (in FinishSpawning)
		AActor* Actor = World->SpawnActorDeferred<AActor>(Type.ActorClass, Transform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Actor) {
			return nullptr;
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
	Actor->GetStaticMeshComponent()->bFillCollisionUnderneathForNavmesh = true;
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

	// The gate's outline and arrow are hidden in the game by default; while editing the layout they show where it counts
	if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(Actor)) {
		Gate->SetShowPlaneInGame(true);
	}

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

void ULayoutEditorSystem::DeleteAllObjects(bool bIncludeWaypoints, bool bIncludeGates, bool bIncludeSpawners) {
	auto ShouldDelete = [this, bIncludeWaypoints, bIncludeGates, bIncludeSpawners](int32 TypeIndex) {
		return !ObjectTypes[TypeIndex].bLevelObject
			&& (bIncludeWaypoints || !IsWaypointType(TypeIndex))
			&& (bIncludeGates || !IsGateType(TypeIndex))
			&& (bIncludeSpawners || !IsSpawnerType(TypeIndex));
	};

	for (const FLayoutObject& Object : Objects)
	{
		if (ShouldDelete(Object.TypeIndex) && IsValid(Object.Actor))
		{
			// Unbind first so each Destroy() doesn't search the whole array again
			Object.Actor->OnDestroyed.RemoveDynamic(this, &ULayoutEditorSystem::HandleObjectDestroyed);
			Object.Actor->Destroy();
		}
	}

	Objects.RemoveAll([&ShouldDelete](const FLayoutObject& Object) { return ShouldDelete(Object.TypeIndex); });

	// Start naming from Wall_1 again for the next layout
	for (int32 TypeIndex = 0; TypeIndex < NextIdPerType.Num(); ++TypeIndex) {
		if (ShouldDelete(TypeIndex)) {
			NextIdPerType[TypeIndex] = 0;
		}
	}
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
	return ObjectTypes.IndexOfByPredicate([&TypeName](const FLayoutObjectType& Type) { return Type.Name == TypeName; });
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
		&& ObjectTypes[TypeIndex].ActorClass->IsChildOf<ACrowdSpawner>();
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
		// A spawner puts agents anywhere within its radius
		if (const ACrowdSpawner* Spawner = Cast<ACrowdSpawner>(Actor)) {
			ActorBounds = ActorBounds.ExpandBy(FVector(Spawner->WanderRadius, Spawner->WanderRadius, 0.0));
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
