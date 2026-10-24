// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "ImGuiSystem.generated.h"

class ULayoutEditorSystem;
class UMaterialInterface;
class UModelImportSubsystem;

/**
 * Draws the in-game ImGui panels every frame.
 * Exists automatically in every game/PIE world, so nothing needs to be placed in the level.
 */
UCLASS()
class GAM300_API UImGuiSystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	UImGuiSystem();

	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;	//Runs every frame
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableWhenPaused() const override { return true; }	//The editor panels keep working while the simulation is paused

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** Placing and selecting objects by clicking in the world (not on an ImGui window). */
	void HandleWorldInput(ULayoutEditorSystem& Layout);

	void DrawLayoutEditorWindow(ULayoutEditorSystem& Layout);

	/** Play / Pause button for the whole simulation (UCrowdSimulationSubsystem), at the top of the Layout Editor window. */
	void DrawSimulationSection();

	/** "Agents" section: sliders for the live crowd settings (UCrowdSettingsSubsystem). */
	void DrawAgentSettingsSection();

	/** Hides the transform gizmo if ShouldHide returns true for the actor it is on (or if that actor can't be read). */
	void HideGizmoIf(TFunctionRef<bool(const AActor* GizmoTarget)> ShouldHide);

	/** The user imported a model (UModelImportSubsystem::OnModelImported): start placing it. */
	void HandleModelImported(int32 TypeIndex);

	/** A type was removed from the palette (ULayoutEditorSystem::OnObjectTypeRemoved): stop placing it and take the gizmo off its objects. */
	void HandleObjectTypeRemoved(int32 TypeIndex);

	/** Asks before removing the imported model RemovingTypeIndex, and removes it. */
	void DrawRemoveModelPopup(ULayoutEditorSystem& Layout, UModelImportSubsystem& ModelImport);

	/** "Throughput" section: count and flow rate of every throughput gate in the layout, and a button to reset them. */
	void DrawThroughputSection(const ULayoutEditorSystem& Layout);

	/** The Save / Load part of the Layout Editor window. */
	void DrawSaveLoadSection(ULayoutEditorSystem& Layout);

	/** Draws the selected object's name above it on screen. The outline itself is drawn by M_SelectionOutline. */
	void DrawSelectionHighlight(const ULayoutEditorSystem& Layout) const;

	/** Moves the silhouette outline (Custom Depth) to the selected actor when the selection changes. */
	void UpdateSelectionOutline();

	/** Finds what is under the mouse cursor, looking through IgnoredActors. Falls back to the ground plane (Z = 0) if nothing is hit. */
	bool TraceUnderMouse(FVector& OutLocation, AActor*& OutActor, const TArray<AActor*>& IgnoredActors = {}) const;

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

	/** Imported model the "Remove model?" popup is asking about, or INDEX_NONE. */
	int32 RemovingTypeIndex = INDEX_NONE;

	/** Yaw in degrees given to newly placed objects. */
	float PlacementYaw = 0.f;

	TWeakObjectPtr<AActor> SelectedActor;

	/** Post-process material that outlines whatever is drawn into Custom Depth */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> SelectionOutlineMaterial;

	/** Actor currently drawn into Custom Depth, i.e. currently outlined */
	TWeakObjectPtr<AActor> OutlinedActor;

	/** Layout name typed in the Save / Load box (UTF-8, as ImGui uses) */
	char LayoutNameBuffer[64] = "layout";

	/** Layout files found on disk. Re-scanned when bSavedLayoutsDirty is set, not every frame. */
	TArray<FString> SavedLayouts;
	bool bSavedLayoutsDirty = true;

	/** Result of the last save or load, shown under the buttons */
	FString SaveLoadMessage;
	bool bSaveLoadFailed = false;
};
