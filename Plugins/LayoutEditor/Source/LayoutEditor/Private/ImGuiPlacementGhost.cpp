// The placement ghost of UImGuiSystem: a see-through copy of the type being placed, shown where a click would place it
// (its mesh for blocks and imported models, a box the size of the class's parts for actor types). Kept out of
// ImGuiSystem.cpp, which is long enough.

#include "ImGuiSystem.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "LayoutEditorSystem.h"
#include "Materials/MaterialInterface.h"
#include "SeeThroughMesh.h"

namespace PlacementGhostLook {
	/** Tint of the ghost: pale blue, mostly see-through */
	const FLinearColor Tint(0.55f, 0.8f, 1.f, 0.35f);

	/** Size of the engine cube the ghost of an actor type is drawn with (cm) */
	constexpr double CubeSize = 100.0;
}

AStaticMeshActor* UImGuiSystem::GetOrMakePlacementGhost() {
	if (AStaticMeshActor* Existing = PlacementGhost.Get()) {
		return Existing;
	}
	UWorld* World = GetWorld();
	if (!World || !PlacementGhostCube || !PlacementGhostMaterial) {
		return nullptr;
	}

	// Made after BeginPlay, so the layout editor never adopts it as a level object; traces (TraceUnderMouse included) go
	// through it. Hidden until UpdatePlacementGhost places it
	AStaticMeshActor* Ghost = SeeThroughMesh::SpawnActor(*World, *PlacementGhostCube, *PlacementGhostMaterial, PlacementGhostLook::Tint, true);
	if (!Ghost) {
		return nullptr;
	}
	PlacementGhost = Ghost;
	PlacementGhostTypeIndex = INDEX_NONE;
	return Ghost;
}

void UImGuiSystem::UpdatePlacementGhost(const ULayoutEditorSystem& Layout) {
	// Set again by HandleWorldInput every frame the mouse is over something to place on
	const TOptional<FVector> Location = PlacementGhostLocation;
	PlacementGhostLocation.Reset();

	const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();
	const bool bShow = Location.IsSet() && Layout.IsPlaceableType(PlacingTypeIndex)
		&& (Types[PlacingTypeIndex].ActorClass || Types[PlacingTypeIndex].Mesh);
	if (!bShow) {
		if (AStaticMeshActor* Ghost = PlacementGhost.Get(); Ghost && !Ghost->IsHidden()) {
			Ghost->SetActorHiddenInGame(true);
		}
		return;
	}

	AStaticMeshActor* Ghost = GetOrMakePlacementGhost();
	if (!Ghost) {
		return;
	}
	const FLayoutObjectType& Type = Types[PlacingTypeIndex];
	UStaticMeshComponent* MeshComponent = Ghost->GetStaticMeshComponent();
	if (PlacementGhostTypeIndex != PlacingTypeIndex) {
		PlacementGhostTypeIndex = PlacingTypeIndex;
		// Measured once per type: it walks the class's components
		PlacementGhostClassBox = Layout.GetTypeLocalBounds(PlacingTypeIndex);
		// The type's mesh (blocks, imported models) or a cube the size of the actor class; every slot see-through
		UMaterialInterface* GhostMaterial = MeshComponent->GetMaterial(0);
		MeshComponent->SetStaticMesh(Type.ActorClass ? PlacementGhostCube.Get() : Type.Mesh.Get());
		for (int32 Slot = 0; Slot < MeshComponent->GetNumMaterials(); ++Slot) {
			MeshComponent->SetMaterial(Slot, GhostMaterial);
		}
	}

	// Where and how big SpawnObject would make it (lifted to stand on Location, the placement size)
	FTransform GhostTransform = Layout.GetSpawnTransform(PlacingTypeIndex, *Location, 0.f, GetPlacementSizeMultiplier(Layout));
	if (Type.ActorClass) {
		using PlacementGhostLook::CubeSize;
		if (PlacementGhostClassBox.IsValid && PlacementGhostClassBox.GetSize().GetMax() > 1.0) {
			// The cube over the class's components, in the new actor's space
			const FTransform BoxToActor(FQuat::Identity, PlacementGhostClassBox.GetCenter(), (PlacementGhostClassBox.GetSize() / CubeSize).ComponentMax(FVector(0.01)));
			GhostTransform = BoxToActor * GhostTransform;
		} else {
			// Nothing to measure: a 1 m cube standing on Location
			GhostTransform = FTransform(FQuat::Identity, *Location + FVector(0.0, 0.0, CubeSize / 2.0));
		}
	}
	Ghost->SetActorTransform(GhostTransform);
	if (Ghost->IsHidden()) {
		Ghost->SetActorHiddenInGame(false);
	}
}
