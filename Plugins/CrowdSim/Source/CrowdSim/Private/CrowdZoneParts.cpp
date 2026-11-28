#include "CrowdZoneParts.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

namespace CrowdZoneParts {
	UStaticMeshComponent* MakePart(AActor& Owner, USceneComponent* Parent, const TCHAR* Name) {
		UStaticMeshComponent* Part{ Owner.CreateDefaultSubobject<UStaticMeshComponent>(Name) };
		Part->SetupAttachment(Parent);
		Part->SetUsingAbsoluteLocation(true);
		Part->SetUsingAbsoluteRotation(true);
		Part->SetUsingAbsoluteScale(true);
		Part->SetMobility(EComponentMobility::Movable);
		return Part;
	}

	UStaticMeshComponent* MakeNavPart(AActor& Owner, USceneComponent* Parent, const TCHAR* Name, UStaticMesh* Mesh, bool bStaticTraces) {
		UStaticMeshComponent* Part{ MakePart(Owner, Parent, Name) };
		Part->SetStaticMesh(Mesh);
		Part->SetVisibility(false);
		Part->SetHiddenInGame(true);
		Part->SetCollisionResponseToAllChannels(ECR_Ignore);
		Part->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		if (bStaticTraces) Part->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
		return Part;
	}

	void FitPart(UStaticMeshComponent& Part, UStaticMesh* Mesh, const FVector& Centre, const FQuat& Rotation, const FVector& Size) {
		if (Part.GetStaticMesh() != Mesh) Part.SetStaticMesh(Mesh);
		if (!Mesh) return;
		const FBoxSphereBounds Bounds{ Mesh->GetBounds() };
		const FVector Scale{ Size / (Bounds.BoxExtent * 2.).ComponentMax(FVector(1.)) };
		Part.SetWorldTransform(FTransform(Rotation, Centre - Rotation.RotateVector(Bounds.Origin * Scale), Scale));
	}

	void SetPartMaterial(UStaticMeshComponent& Part, UMaterialInterface* Material) {
		if (!Material) {
			if (!Part.OverrideMaterials.IsEmpty()) Part.EmptyOverrideMaterials();
			return;
		}
		for (int32 Slot = 0; Slot < Part.GetNumMaterials(); ++Slot) {
			if (Part.GetMaterial(Slot) != Material) Part.SetMaterial(Slot, Material);
		}
	}
}
