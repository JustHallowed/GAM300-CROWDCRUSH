#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FloorplanUnderlay.generated.h"

struct FGrayImage;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UProceduralMeshComponent;
class UTexture2D;

/**
 * The floorplan picture lying on the floor under the walls generated from it, so they can be checked and fixed by eye.
 * Spawned by USiteImportSubsystem; not a layout object (not selectable, not saved as an object, no collision, doesn't
 * affect the navmesh). Centred on the world origin with the top of the picture towards +X, like the walls.
 */
UCLASS(NotPlaceable, Transient)
class LAYOUTEDITOR_API AFloorplanUnderlay : public AActor {
	GENERATED_BODY()

public:
	AFloorplanUnderlay();

	/** Shows Image, shrunk to at most MaxTextureSize on its longer side. */
	void SetPicture(const FGrayImage& Image);

	/** Size on the floor in metres: X along the world X axis (the picture's height), Y along Y (its width). */
	void SetPlanSize(const FVector2D& SizeMetres);
	FVector2D GetPlanSize() const { return PlanSize; }

	/** 0 invisible .. 1 opaque */
	void SetOpacity(float Opacity);
	float GetOpacity() const { return CurrentOpacity; }

	/**
	 * A transient texture of Image (grey in RGB, opaque, sRGB, bilinear), shrunk to at most MaxSize on its longer side by
	 * averaging; null if the image is empty. Also the Import Floorplan panel's picture to choose areas on.
	 */
	static UTexture2D* CreatePictureTexture(const FGrayImage& Image, int32 MaxSize);

	/** The picture as a texture (for the tests), or null before SetPicture. */
	UTexture2D* GetTexture() const { return Texture; }

	/** Longest side of the texture: enough to see the plan by, and within every GPU's limits. */
	static constexpr int32 MaxTextureSize = 4096;

	/** Height above Z = 0 in cm, so it isn't hidden in the floor it lies on. */
	static constexpr double HeightAboveGround = 2.0;

private:
	/** Makes the quad PlanSize big, the picture's top-left corner at +X, -Y. */
	void RebuildQuad();

	UPROPERTY()
	TObjectPtr<UProceduralMeshComponent> Quad;

	/** Unlit, translucent, two-sided, showing a texture parameter: the engine's material for widgets in the world */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> BaseMaterial;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Material;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> Texture;

	FVector2D PlanSize = FVector2D(1.0, 1.0);
	float CurrentOpacity = 0.5f;
};
