#pragma once
#include "CoreMinimal.h"
// Not just forward-declared: UHT defines the destructor in the .gen.cpp, where TUniquePtr needs the full type
#include "LayoutThumbnails.h"
#include "Subsystems/WorldSubsystem.h"
#include "ImGuiSystem.generated.h"

class ACrowdSpawner;
class AThroughputTrigger;
class ULayoutEditorSystem;
class UMaterialInterface;
class UModelImportSubsystem;

/**
 * Draws the in-game ImGui editor every frame: a menu bar along the top and dockable panels around the edges.
 * The 3D view fills whatever space the panels leave in the middle, and resizes when the panels are moved or resized.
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

	/** True if this frame's left click was on the transform gizmo (starting a drag) rather than on an object. */
	bool IsGizmoClick();

	/** Notes the frame the gizmo moved to a different object. */
	void TrackGizmoTarget();

	/** Check if Ctrl is held. */
	bool IsCtrlDown() const;

	/**
	 * Debug window (not in Shipping): live space / reverb readout and a session-only override of the space-reverb
	 * tuning (UCrowdAudioSubsystem::SetSpaceOverride). Opened from the Window menu.
	 */
	void DrawCrowdAudioWindow();

	/** Hides the transform gizmo if ShouldHide returns true for the actor it is on (or if that actor can't be read). */
	void HideGizmoIf(TFunctionRef<bool(const AActor* GizmoTarget)> ShouldHide);

	/** The user imported a model (UModelImportSubsystem::OnModelImported): start placing it. */
	void HandleModelImported(int32 TypeIndex);

	/** A type was removed from the palette (ULayoutEditorSystem::OnObjectTypeRemoved): stop placing it and take the gizmo off its objects. */
	void HandleObjectTypeRemoved(int32 TypeIndex);

	/** Asks before removing the imported model RemovingTypeIndex, and removes it. */
	void DrawRemoveModelPopup(ULayoutEditorSystem& Layout, UModelImportSubsystem& ModelImport);

	/** "Throughput" section of the Objects panel: count and flow rate of every throughput gate in the layout, and a button to reset them. */
	void DrawThroughputSection(const ULayoutEditorSystem& Layout);

	/** Menu bar along the top: File / Create / Window menus, Play/Pause and Exit. */
	void DrawMainMenuBar(ULayoutEditorSystem& Layout);

	/** Docks the panels into their default places: Agents/Objects and Layouts/Place tabbed on the right, Performance floating top-left. */
	void BuildDefaultDockLayout(unsigned int DockspaceId);

	/** Makes the game draw the 3D view only inside the dockspace's empty middle area (the area no panel covers). */
	void FitGameViewToCentralNode(unsigned int DockspaceId);

	/** Sets the part of the game window the 3D view is drawn in, as fractions of the window (0..1). */
	void SetGameViewRect(const FVector2f& Origin, const FVector2f& Size);

	/** "Place" panel: pick an object type, then left-click in the world to place it. */
	void DrawPlaceWindow(ULayoutEditorSystem& Layout);

	/** "Objects" panel: every editable object, click one to select it. */
	void DrawObjectsWindow(ULayoutEditorSystem& Layout);

	/** Play / Pause button for the whole simulation (UCrowdSimulationSubsystem), in the menu bar. */
	void DrawPlayPauseButton();

	/** "Agents" panel: how many agents there are, and sliders for the live crowd settings (UCrowdSettingsSubsystem). */
	void DrawAgentSettingsWindow();

	/** "Performance" panel: frame rate. */
	void DrawPerformanceWindow();

	/** "Layouts" panel: save and load the layout. */
	void DrawLayoutsWindow(ULayoutEditorSystem& Layout);

	/** Asks before quitting, since anything not saved is lost. Opened from File > Exit and the Exit button. */
	void DrawExitPopup();

	/** Saves the layout under the name in the Layouts panel. */
	void SaveLayout(ULayoutEditorSystem& Layout);

	/**
	 * Draws each selected object's name above it on screen, and a selected crowd spawner's spawn radius as a circle.
	 * The outline itself is drawn by M_SelectionOutline.
	 */
	void DrawSelectionHighlight(const ULayoutEditorSystem& Layout) const;

	/** Moves the silhouette outline (Custom Depth) to the selected actors when the selection changes. */
	void UpdateSelectionOutline();

	/**
	 * Finds what is under the mouse cursor. Falls back to the ground plane (Z = 0) if nothing is hit.
	 * bIgnoreGates looks through throughput gates, so objects placed behind one land on the floor instead of on the gate.
	 */
	bool TraceUnderMouse(FVector& OutLocation, AActor*& OutActor, bool bIgnoreGates = false) const;

	/** Count, flow rate, size and direction of the selected throughput gate, in the Objects panel. */
	void DrawSelectedGateSettings(AThroughputTrigger& Gate);

	/** Agent count, spawn radius and Respawn for the selected crowd spawner, in the Objects panel. */
	void DrawSelectedSpawnerSettings(ACrowdSpawner& Spawner);

	/** Selects only Actor and moves the transform gizmo onto it (or clears the selection and hides the gizmo when Actor is null). */
	void SelectWithGizmo(AActor* Actor);

	/** Ctrl+click: adds Actor to the selection, or removes it if it is already selected. The gizmo goes to the last selected object. */
	void ToggleSelectWithGizmo(AActor* Actor);

	/** Puts the transform gizmo on Actor (or hides it when Actor is null) without changing the selection. */
	void MoveGizmoTo(AActor* Actor);

	/** The last selected object: the one the gizmo is on. Null when nothing is selected. */
	AActor* GetPrimarySelection() const;

	bool IsSelected(const AActor* Actor) const;

	/** Deletes Actor, first hiding the gizmo if it is attached to it. */
	void DeleteWithGizmo(ULayoutEditorSystem& Layout, AActor* Actor);

	/** Deletes every selected object (Delete selected button and the Delete key). */
	void DeleteSelectedWithGizmo(ULayoutEditorSystem& Layout);

	/**
	 * The gizmo only moves the last selected object. When several are selected, gives the others the same move and
	 * rotation (rotating around the gizmo's object) so the group keeps its shape. Scale is not copied.
	 */
	void MoveSelectionWithGizmoObject();

	void DeleteAllWithGizmo(ULayoutEditorSystem& Layout);

	/** Hides the gizmo if it is on any placed object. Call before those objects are destroyed. */
	void HideGizmoIfOnPlacedObject(const ULayoutEditorSystem& Layout);

	// Which panels are open (Window menu). Closing a panel gives its space to the 3D view.
	bool bShowPlaceWindow = true;
	bool bShowObjectsWindow = true;
	bool bShowAgentsWindow = true;
	bool bShowLayoutsWindow = true;
	bool bShowPerformanceWindow = true;
	bool bShowDemoWindow = false;
	bool bShowCrowdAudioWindow = false;

	/** Window > Reset Layout: put every panel back in its default place on the next frame. */
	bool bResetDockLayout = false;

	/** Set by the default layout: the Performance panel floats, so it is moved to its place when next drawn. */
	bool bPlacePerformanceWindow = false;

	/** Set from the menu bar; the popup is opened outside the menu bar so it has the same ID as DrawExitPopup. */
	bool bOpenExitPopup = false;

	/** Part of the game window the 3D view was last fitted to (fractions of the window), to only re-layout on change. */
	FVector2f GameViewOrigin = FVector2f::ZeroVector;
	FVector2f GameViewSize = FVector2f::UnitVector;

	/** Type placed by left-clicking in the world, or INDEX_NONE when not placing. */
	int32 PlacingTypeIndex = INDEX_NONE;

	/** Imported model the "Remove model?" popup is asking about, or INDEX_NONE. */
	int32 RemovingTypeIndex = INDEX_NONE;

	/** Preview pictures on the Add palette's buttons. Created at BeginPlay, so only in worlds that show the panel. */
	TUniquePtr<FLayoutThumbnails> Thumbnails;

	/** A palette tile's name in UTF-8 (as ImGui uses), and shortened with "..." to fit under the tile. */
	struct FTileLabel {
		FString Name;
		float MaxWidth = 0.f;
		TArray<char> FullText;
		TArray<char> ShortText;
		float ShortWidth = 0.f;
	};

	/** The label of the tile for TypeIndex, made again only when its name or the tile width changes. */
	const FTileLabel& GetTileLabel(int32 TypeIndex, const FString& Name, float MaxWidth);

	TMap<int32, FTileLabel> TileLabels;

	/** Yaw in degrees given to newly placed objects. */
	float PlacementYaw = 0.f;

	/** Selected objects in the order they were selected (Ctrl+click selects several). The last one has the gizmo. */
	TArray<TWeakObjectPtr<AActor>> SelectedActors;

	/** A Ctrl+click in the world changed the selection: put the gizmo back on the last selected object next frame,
	 *  after BP_CCPawn has moved it to whatever was clicked. */
	bool bSyncGizmoToSelection = false;

	/** Object the gizmo is on, and the frame (GFrameCounter) it last changed. A click on the gizmo leaves it unchanged,
	 *  a click on an object moves it, a frame or two before ImGui reports the click. See IsGizmoClick. */
	TWeakObjectPtr<const AActor> TrackedGizmoTarget;
	uint64 GizmoTargetChangedFrame = 0;

	/** The gizmo's object (last selected) and where it was last frame, to see how far the gizmo moved it. */
	TWeakObjectPtr<AActor> GroupPivotActor;
	FVector GroupPivotLocation = FVector::ZeroVector;
	FQuat GroupPivotRotation = FQuat::Identity;

	/** Post-process material that outlines whatever is drawn into Custom Depth */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> SelectionOutlineMaterial;

	/** Actors currently drawn into Custom Depth, i.e. currently outlined */
	TArray<TWeakObjectPtr<AActor>> OutlinedActors;

	/** Layout name typed in the Save / Load box (UTF-8, as ImGui uses) */
	char LayoutNameBuffer[64] = "layout";

	/** Layout files found on disk. Re-scanned when bSavedLayoutsDirty is set, not every frame. */
	TArray<FString> SavedLayouts;
	bool bSavedLayoutsDirty = true;

	/** Result of the last save or load, shown under the buttons */
	FString SaveLoadMessage;
	bool bSaveLoadFailed = false;
};
