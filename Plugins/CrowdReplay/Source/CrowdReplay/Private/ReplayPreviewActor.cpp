#include "ReplayPreviewActor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

AReplayPreviewActor::AReplayPreviewActor() {
	PrimaryActorTick.bCanEverTick = false;

	Instances = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Instances"));
	Instances->SetMobility(EComponentMobility::Movable);
	Instances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Instances->SetCanEverAffectNavigation(false);
	Instances->SetCastShadow(false);
	SetRootComponent(Instances);
}

void AReplayPreviewActor::SetMesh(UStaticMesh* Mesh, const FTransform& LocalTransform, TConstArrayView<TObjectPtr<UMaterialInterface>> Materials, UMaterialInterface* OverrideMaterial) {
	MeshLocalTransform = LocalTransform;
	Instances->SetStaticMesh(Mesh);
	const int32 NumSlots = Mesh ? Mesh->GetStaticMaterials().Num() : 0;
	for (int32 Slot = 0; Slot < NumSlots; ++Slot) {
		UMaterialInterface* Material = OverrideMaterial ? OverrideMaterial : Materials.IsValidIndex(Slot) ? Materials[Slot].Get() : nullptr;
		if (Material) {
			Instances->SetMaterial(Slot, Material);
		}
	}
}

void AReplayPreviewActor::ShowAgents(const TArray<FTransform>& AgentTransforms) {
	InstanceTransforms.Reset(AgentTransforms.Num());
	for (const FTransform& Agent : AgentTransforms) {
		InstanceTransforms.Add(MeshLocalTransform * Agent);
	}

	// Rendered while the game is paused too: render state updates are sent outside the paused part of the world tick
	if (Instances->GetInstanceCount() == InstanceTransforms.Num()) {
		Instances->BatchUpdateInstancesTransforms(0, InstanceTransforms, true, true, true);
	} else {
		Instances->ClearInstances();
		Instances->AddInstances(InstanceTransforms, false, true, false);
	}
}
