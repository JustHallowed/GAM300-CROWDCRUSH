// The placement ghost of UImGuiSystem: a see-through copy of the type being placed, shown where a click would place it
// (its mesh for blocks and imported models, the meshes an actor type's object shows, e.g. an escalator's ramp). Kept out of
// ImGuiSystem.cpp, which is long enough.

#include "ImGuiSystem.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "LayoutEditorSystem.h"
#include "LayoutThumbnails.h"
#include "Materials/MaterialInterface.h"
#include "SeeThroughMesh.h"

namespace PlacementGhostLook {
	/** Tint of the ghost: pale blue, mostly see-through */
	const FLinearColor Tint(0.55f, 0.8f, 1.f, 0.35f);

	/** Size of the engine cube a box part, or an actor type showing nothing, is drawn with (cm) */
	constexpr double CubeSize = FLayoutObjectPart::CubeSize;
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

void UImGuiSystem::SetUpPlacementGhost(const ULayoutEditorSystem& Layout, AStaticMeshActor& Ghost) {
	const FLayoutObjectType& Type = Layout.GetObjectTypes()[PlacingTypeIndex];
	UStaticMeshComponent* Root = Ghost.GetStaticMeshComponent();
	// The see-through tint SeeThroughMesh gave the root, shared by every part
	UMaterialInterface* GhostMaterial = Root->GetMaterial(0);
	auto MakeSeeThrough = [GhostMaterial](UStaticMeshComponent& Component) {
		for (int32 Slot = 0; Slot < Component.GetNumMaterials(); ++Slot) {
			Component.SetMaterial(Slot, GhostMaterial);
		}
	};

	for (const TWeakObjectPtr<UStaticMeshComponent>& Part : PlacementGhostParts) {
		if (Part.IsValid()) {
			Part->DestroyComponent();
		}
	}
	PlacementGhostParts.Reset();
	PlacementGhostTypeBox = FBox(ForceInit);

	if (!Type.ActorClass) {
		// Blocks and imported models: their own mesh
		Root->SetStaticMesh(Type.Mesh);
		MakeSeeThrough(*Root);
		return;
	}

	// An actor type: the parts of one spawned where a click at the origin would place it (in the preview world), each a
	// see-through component placed as in it; the ghost is then moved by where the click is
	const FTransform OriginSpawnTransform = Layout.GetSpawnTransform(PlacingTypeIndex, FVector::ZeroVector, 0.f, FVector::OneVector);
	const TArray<FLayoutObjectPart> Parts = Thumbnails ? Thumbnails->GetParts(Type, OriginSpawnTransform) : TArray<FLayoutObjectPart>();
	Root->SetStaticMesh(Parts.IsEmpty() ? PlacementGhostCube.Get() : nullptr);
	for (const FLayoutObjectPart& Part : Parts) {
		UStaticMesh* PartMesh = Part.Mesh ? Part.Mesh.Get() : PlacementGhostCube.Get();
		if (PartMesh && GhostMaterial) {
			PlacementGhostParts.Add(SeeThroughMesh::AddComponent(Ghost, *Root, *PartMesh, *GhostMaterial, Part.Transform));
		}
	}
	if (Parts.IsEmpty()) {
		// Nothing shows (or it couldn't be spawned): a cube over its default components. Measured once per type: it walks the
		// class's components
		PlacementGhostTypeBox = Layout.GetTypeLocalBounds(PlacingTypeIndex);
		MakeSeeThrough(*Root);
	}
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
	if (PlacementGhostTypeIndex != PlacingTypeIndex) {
		PlacementGhostTypeIndex = PlacingTypeIndex;
		SetUpPlacementGhost(Layout, *Ghost);
	}

	// Where and how big SpawnObject would make it (lifted to stand on Location, the placement size and turn)
	FTransform GhostTransform = Layout.GetSpawnTransform(PlacingTypeIndex, *Location, PlacementYaw, GetPlacementSizeMultiplier(Layout));
	if (Types[PlacingTypeIndex].ActorClass) {
		using PlacementGhostLook::CubeSize;
		if (!PlacementGhostParts.IsEmpty()) {
			// The parts were taken for a click at the origin with no turn (lift and root offset included, and an actor type's
			// scale doesn't change with the click): turned by the placement's turn and moved to this click
			GhostTransform = FTransform(FRotator(0.0, PlacementYaw, 0.0), *Location);
		} else if (PlacementGhostTypeBox.IsValid && PlacementGhostTypeBox.GetSize().GetMax() > 1.0) {
			// The cube over the class's components, in the new actor's space
			const FTransform BoxToActor(FQuat::Identity, PlacementGhostTypeBox.GetCenter(), (PlacementGhostTypeBox.GetSize() / CubeSize).ComponentMax(FVector(0.01)));
			GhostTransform = BoxToActor * GhostTransform;
		} else {
			// Nothing to measure: a 1 m cube standing on Location
			GhostTransform = FTransform(FRotator(0.0, PlacementYaw, 0.0), *Location + FVector(0.0, 0.0, CubeSize / 2.0));
		}
	}
	Ghost->SetActorTransform(GhostTransform);
	if (Ghost->IsHidden()) {
		Ghost->SetActorHiddenInGame(false);
	}
}
