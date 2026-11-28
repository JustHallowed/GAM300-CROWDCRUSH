#pragma once

#include "CoreMinimal.h"

class AActor;
class UMaterialInterface;
class USceneComponent;
class UStaticMesh;
class UStaticMeshComponent;

// The parts of a lane zone that comes with its own geometry (ACrowdEscalator, ACrowdGantry): placed in the world by the
// object itself (absolute transforms: a turned part under a non-uniformly scaled root would shear), stretched to their sizes
namespace CrowdZoneParts {
	// A part: kept where its owner puts it in the world, solid for agents and the navmesh, movable with the gizmo
	UStaticMeshComponent* MakePart(AActor& Owner, USceneComponent* Parent, const TCHAR* Name);

	// A part for the navmesh only (Mesh: any solid, e.g. the engine's cube): hidden, blocking only Pawn (what makes it count
	// for the navmesh, UPrimitiveComponent::IsNavigationRelevant) and, if bStaticTraces, WorldStatic traces (nothing at run
	// time traces those: the tests find the escalator's edges by them); never clicks (Visibility), the camera or physics
	UStaticMeshComponent* MakeNavPart(AActor& Owner, USceneComponent* Parent, const TCHAR* Name, UStaticMesh* Mesh, bool bStaticTraces);

	// Mesh stretched to Size (cm) whatever its own size, its bounds' middle at Centre, turned by Rotation
	void FitPart(UStaticMeshComponent& Part, UStaticMesh* Mesh, const FVector& Centre, const FQuat& Rotation, const FVector& Size);

	// Material on every slot of a part (a mesh change can add slots); none: the mesh's own materials
	void SetPartMaterial(UStaticMeshComponent& Part, UMaterialInterface* Material);
}
