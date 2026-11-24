// See-through tinted meshes drawn over the 3D view (the placement ghost, the heatmap's Show areas planes) with the engine's
// Widget3DPassThrough materials, and those materials' parameter names (also used by AFloorplanUnderlay).

#pragma once

#include "CoreMinimal.h"

class AActor;
class AStaticMeshActor;
class USceneComponent;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;
class UWorld;

namespace SeeThroughMesh {
	// Parameters of the engine's Widget3DPassThrough materials (as UWidgetComponent sets them)
	extern const FName TextureParameter;			// The picture (SlateUI)
	extern const FName TintParameter;				// Colour and opacity it's multiplied by (TintColorAndOpacity)
	extern const FName OpacityFromTextureParameter;	// 1: the opacity comes from the picture's alpha times the tint's

	/** A dynamic instance of PassThrough (a Widget3DPassThrough material) drawing a white pixel in Tint: one flat see-through colour. */
	UMaterialInstanceDynamic* MakeTintedMaterial(UMaterialInterface& PassThrough, UObject* Outer, const FLinearColor& Tint);

	/**
	 * Spawns a plain mesh actor showing Mesh in a MakeTintedMaterial of PassThrough: transient, movable, no collision (traces
	 * go through it), navmesh or shadow. Spawn it while the layout editor isn't adopting level actors (only at BeginPlay and
	 * on streaming), so it never becomes a layout object. Null if it couldn't be spawned.
	 */
	AStaticMeshActor* SpawnActor(UWorld& World, UStaticMesh& Mesh, UMaterialInterface& PassThrough, const FLinearColor& Tint, bool bHiddenInGame = false);

	/**
	 * Adds a component to Owner under Parent showing Mesh at RelativeTransform, set up as SpawnActor's (movable, no collision,
	 * navmesh or shadow), with Material (e.g. the root's tinted one) on every slot.
	 */
	UStaticMeshComponent* AddComponent(AActor& Owner, USceneComponent& Parent, UStaticMesh& Mesh, UMaterialInterface& Material, const FTransform& RelativeTransform);
}
