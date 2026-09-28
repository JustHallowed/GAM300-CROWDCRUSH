// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "ImGuiSystem.generated.h"

class ULayoutEditorSystem;

/**
 * Draws the in-game ImGui panels every frame.
 * Exists automatically in every game/PIE world, so nothing needs to be placed in the level.
 */
UCLASS()
class GAM300_API UImGuiSystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;	//Runs every frame
	virtual TStatId GetStatId() const override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** Placing and selecting objects by clicking in the world (not on an ImGui window). */
	void HandleWorldInput(ULayoutEditorSystem& Layout);

	void DrawLayoutEditorWindow(ULayoutEditorSystem& Layout);

	/** The Save / Load part of the Layout Editor window. */
	void DrawSaveLoadSection(ULayoutEditorSystem& Layout);

	/** Draws a box around the selected object on screen. */
	void DrawSelectionHighlight(const ULayoutEditorSystem& Layout) const;

	/** Finds what is under the mouse cursor. Falls back to the ground plane (Z = 0) if nothing is hit. */
	bool TraceUnderMouse(FVector& OutLocation, AActor*& OutActor) const;

	/** Selects Actor and moves the transform gizmo onto it (or hides the gizmo when Actor is null). */
	void SelectWithGizmo(AActor* Actor);

	/** Deletes Actor, first hiding the gizmo if it is attached to it. */
	void DeleteWithGizmo(ULayoutEditorSystem& Layout, AActor* Actor);

	void DeleteAllWithGizmo(ULayoutEditorSystem& Layout);

	/** Hides the gizmo if it is on any placed object. Call before those objects are destroyed. */
	void HideGizmoIfOnPlacedObject(const ULayoutEditorSystem& Layout);

	bool bShowDemoWindow = false;

	/** Type placed by left-clicking in the world, or INDEX_NONE when not placing. */
	int32 PlacingTypeIndex = INDEX_NONE;

	/** Yaw in degrees given to newly placed objects. */
	float PlacementYaw = 0.f;

	TWeakObjectPtr<AActor> SelectedActor;

	/** Layout name typed in the Save / Load box (UTF-8, as ImGui uses) */
	char LayoutNameBuffer[64] = "layout";

	/** Layout files found on disk. Re-scanned when bSavedLayoutsDirty is set, not every frame. */
	TArray<FString> SavedLayouts;
	bool bSavedLayoutsDirty = true;

	/** Result of the last save or load, shown under the buttons */
	FString SaveLoadMessage;
	bool bSaveLoadFailed = false;
};
