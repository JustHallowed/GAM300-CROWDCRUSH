// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/GCObject.h"

class AActor;
class FPreviewScene;
class UPrimitiveComponent;
class USceneCaptureComponent2D;
class UStaticMesh;
class UMaterialInterface;
class UTexture2D;
class UTextureRenderTarget2D;
struct FLayoutObjectType;

/** A visible part of an object: its mesh, or a box (Mesh null: a CubeSize cube stretched by Transform), and where it is */
struct FLayoutObjectPart {
	/** Size of the cube a box part is drawn with (cm): the engine's cube */
	static constexpr double CubeSize = 100.0;

	TObjectPtr<UStaticMesh> Mesh = nullptr;
	FTransform Transform;
};

/**
 * Small preview pictures of the Add palette's types (built-in shapes, imported models, waypoints), shown on its buttons.
 * Each type is rendered once in a separate preview world with its own lights, so nothing is added to the game world
 * (no navmesh, heatmap or layout list changes) and the level's lighting doesn't matter. The picture is read back into
 * an ordinary texture with the background transparent, so it doesn't depend on post-processing or alpha settings.
 * Works in the packaged .exe: only runtime engine classes (FPreviewScene, scene capture) are used.
 * Its preview world also gives the placement ghost an actor type's parts as placed (GetParts).
 */
class LAYOUTEDITOR_API FLayoutThumbnails : public FGCObject {
public:
	FLayoutThumbnails();
	virtual ~FLayoutThumbnails() override;

	/**
	 * The picture of Type (index TypeIndex in ULayoutEditorSystem::GetObjectTypes()), rendering it if needed.
	 * Null while it isn't rendered yet: at most one is rendered per frame (each one waits for the GPU), and none
	 * while shaders are still compiling, which would give a grey picture. Null for good if the type can't be rendered.
	 * Re-renders when the type at that index changed (removed types' entries are reused for new imports).
	 */
	UTexture2D* FindOrRender(int32 TypeIndex, const FLayoutObjectType& Type);

	/** Drops the picture of a removed type. */
	void Remove(int32 TypeIndex);

	/**
	 * The visible parts of an ActorClass type's object spawned at SpawnTransform (its whole transform, root scale included, as
	 * ULayoutEditorSystem::GetSpawnTransform gives it), in world space, so they look as it will once
	 * placed (its OnConstruction lays parts out, e.g. an escalator's ramp and landings): meshes, instances and shown boxes.
	 * Spawned in the preview world, so nothing in the game world notices. Empty if it can't be spawned or shows nothing.
	 */
	TArray<FLayoutObjectPart> GetParts(const FLayoutObjectType& Type, const FTransform& SpawnTransform);

	/** A part that shows in the game: registered, visible, not hidden in game or editor-only (no editor icons or arrows) */
	static bool IsShownInGame(const UPrimitiveComponent& Primitive);

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("FLayoutThumbnails"); }

private:
	struct FThumbnail {
		/** What was rendered, to notice when the type at this index changes. Strong references, so a new mesh can't reuse the address. */
		TObjectPtr<UStaticMesh> Mesh = nullptr;
		TObjectPtr<UClass> ActorClass = nullptr;
		FVector Scale = FVector::OneVector;

		/** Null if the type couldn't be rendered; that isn't retried */
		TObjectPtr<UTexture2D> Texture = nullptr;
	};

	/** Creates the preview world and its lights the first time it's needed. False if it couldn't be. */
	bool InitScene();

	/** Creates the capture component and its render target (and the scene) the first time a picture is needed. */
	bool InitCapture();

	/** A transient object of Class in the preview world at Transform; bWholeTransform: Transform isn't multiplied by its root's default scale;
	 * PartsMaterial: a lane zone's PartsMaterial (escalator and gantry parts), set before it's constructed */
	AActor* SpawnPreviewActor(UClass& Class, const FTransform& Transform, bool bWholeTransform, UMaterialInterface* PartsMaterial = nullptr);

	/** Spawns Type's object in the preview world, captures it and returns the picture, or null if it can't be rendered. */
	UTexture2D* Render(const FLayoutObjectType& Type);

	TUniquePtr<FPreviewScene> Scene;
	TObjectPtr<USceneCaptureComponent2D> Capture = nullptr;

	/** Shared by every capture: each picture is copied out of it straight away */
	TObjectPtr<UTextureRenderTarget2D> CaptureTarget = nullptr;

	TMap<int32, FThumbnail> Thumbnails;

	/** GFrameCounter of the last render, for the one-per-frame limit */
	uint64 LastRenderFrame = 0;
};
