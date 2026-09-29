// Fill out your copyright notice in the Description page of Project Settings.

#include "LayoutEditorSystem.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "UObject/ConstructorHelpers.h"

namespace {
	const FName LayoutObjectTag(TEXT("LayoutObject"));

	/** BP_CCPawn only activates the transform gizmo on actors with this tag */
	const FName GizmoSelectableTag(TEXT("Selectable"));
}

ULayoutEditorSystem::ULayoutEditorSystem() {
	// Loaded in the constructor so the meshes are always included in packaged builds
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));

	//Unreal buildin cube, ccylinder shapes
	AddObjectType(TEXT("Wall"), CubeMesh.Object, FVector(4.0, 0.2, 3.0));
	AddObjectType(TEXT("Pillar"), CylinderMesh.Object, FVector(0.6, 0.6, 3.0));
	AddObjectType(TEXT("Barrier"), CubeMesh.Object, FVector(2.0, 0.1, 1.0));
	AddObjectType(TEXT("Box"), CubeMesh.Object, FVector(1.0, 1.0, 1.0));
}

void ULayoutEditorSystem::AddObjectType(const TCHAR* Name, UStaticMesh* Mesh, const FVector& Scale) {
	FLayoutObjectType& Type = ObjectTypes.AddDefaulted_GetRef();
	Type.Name = Name;
	Type.Mesh = Mesh;
	Type.Scale = Scale;

	NextIdPerType.Add(0);
}

AActor* ULayoutEditorSystem::SpawnObject(int32 TypeIndex, const FVector& Location, float Yaw) {
	if (!ObjectTypes.IsValidIndex(TypeIndex) || !ObjectTypes[TypeIndex].Mesh) {
		return nullptr;
	}

	const FLayoutObjectType& Type = ObjectTypes[TypeIndex];

	// Basic shapes have their pivot at the centre, so lift by half the height to stand on Location, otherwise half of its body will be inside the ground
	const double HalfHeight = Type.Mesh->GetBounds().BoxExtent.Z * Type.Scale.Z;
	const FTransform Transform(FRotator(0.f, Yaw, 0.f), Location + FVector(0.0, 0.0, HalfHeight), Type.Scale);

	return SpawnObjectAt(TypeIndex, Transform);
}

AActor* ULayoutEditorSystem::SpawnObjectAt(int32 TypeIndex, const FTransform& Transform) {
	UWorld* World = GetWorld();
	if (!World || !ObjectTypes.IsValidIndex(TypeIndex) || !ObjectTypes[TypeIndex].Mesh) {
		return nullptr;
	}

	const FLayoutObjectType& Type = ObjectTypes[TypeIndex];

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
	Actor->GetStaticMeshComponent()->bFillCollisionUnderneathForNavmesh = true;
	Actor->Tags.Add(LayoutObjectTag);
	Actor->Tags.Add(GizmoSelectableTag);
	Actor->FinishSpawning(Transform);

	Actor->OnDestroyed.AddDynamic(this, &ULayoutEditorSystem::HandleObjectDestroyed);

	FLayoutObject& Object = Objects.AddDefaulted_GetRef();
	Object.Actor = Actor;
	Object.TypeIndex = TypeIndex;
	Object.Name = FString::Printf(TEXT("%s_%d"), *Type.Name, ++NextIdPerType[TypeIndex]);

	return Actor;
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
	for (const FLayoutObject& Object : Objects)
	{
		if (IsValid(Object.Actor))
		{
			// Unbind first so each Destroy() doesn't search the whole array again
			Object.Actor->OnDestroyed.RemoveDynamic(this, &ULayoutEditorSystem::HandleObjectDestroyed);
			Object.Actor->Destroy();
		}
	}

	Objects.Reset();

	// Start naming from Wall_1 again for the next layout
	for (int32& NextId : NextIdPerType) {
		NextId = 0;
	}
}

int32 ULayoutEditorSystem::FindObject(const AActor* Actor) const {
	if (!Actor)
	{
		return INDEX_NONE;
	}

	return Objects.IndexOfByPredicate([Actor](const FLayoutObject& Object) { return Object.Actor == Actor; });
}

int32 ULayoutEditorSystem::FindObjectType(const FString& TypeName) const {
	return ObjectTypes.IndexOfByPredicate([&TypeName](const FLayoutObjectType& Type) { return Type.Name == TypeName; });
}

bool ULayoutEditorSystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void ULayoutEditorSystem::HandleObjectDestroyed(AActor* DestroyedActor) {
	Objects.RemoveAll([DestroyedActor](const FLayoutObject& Object) { return Object.Actor == DestroyedActor; });
}
