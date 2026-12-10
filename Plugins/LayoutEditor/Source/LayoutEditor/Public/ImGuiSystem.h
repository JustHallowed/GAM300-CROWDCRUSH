#pragma once
#include "CoreMinimal.h"
// Not just forward-declared: UHT defines the destructor in the .gen.cpp, where TUniquePtr needs the full type
#include "LayoutThumbnails.h"
#include "ProjectFiles.h"
#include "Subsystems/WorldSubsystem.h"
#include "ConfigStore.h"
#include "NavRefinementSettings.h"
#include "Avoidance/MassAvoidanceFragments.h"
#include "Templates/PimplPtr.h"
#include "ImGuiSystem.generated.h"

class ABaseWaypoint;
class ASpawnerWaypoint;
class AStaticMeshActor;
class AThroughputTrigger;
class ACrowdEscalator;
class ACrowdLift;
class ACrowdLaneZone;
class ADensityArea;
class UCrowdPersonalityLibrary;
class UCrowdPersonalityProfile;
class UCrowdReplaySubsystem;
struct FCameraFramingRequest;
struct FCameraFramingResult;
class FShortcutKeyFilter;
struct FReplayTimelineMarker;
class UCrowdSimulationSubsystem;
class ULayoutClipboard;
class ULayoutEditorSystem;
class ULayoutUndoRedoSystem;
class UMaterialInterface;
class UModelImportSubsystem;
class UProjectSystem;
class USiteImportSubsystem;
class UStaticMesh;

/**
 * A question UImGuiSystem asks in a popup before doing something that loses work. OnConfirm does it: false with a
 * reason keeps the popup open and shows the reason (e.g. a project that can't be opened).
 */
struct FLayoutConfirmRequest {
	FString Title;	// The popup's title, e.g. "Restart?"
	FString Text;	// What is lost
	FString ConfirmLabel;	// The button that does it, e.g. "Restart"
	bool bOfferSave = false;	// Also offer "Save and <ConfirmLabel>" (only UImGuiSystem::ConfirmLeave sets it)
	TFunction<bool(FString& OutError)> OnConfirm;

	/** A question with the one button that does it (and Cancel) */
	static FLayoutConfirmRequest Ask(FString InTitle, FString InText, FString InConfirmLabel, TFunction<bool(FString& OutError)> InOnConfirm) {
		return { MoveTemp(InTitle), MoveTemp(InText), MoveTemp(InConfirmLabel), false, MoveTemp(InOnConfirm) };
	}
};
struct FAreaPickerState;
struct FSiteImportFinding;

//Set up and handle things to be drawn on screen, and handle what happens next when click.
//Each of the looks like colours, fonts, icons, button styles are in ImguiTheme.h
UCLASS()
class LAYOUTEDITOR_API UImGuiSystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	UImGuiSystem();

	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;	//Runs every frame
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableWhenPaused() const override { return true; }	//The editor panels keep working while the simulation is paused

	/**
	 * Lets go of the gizmo and the selection. Call it before anything other than this UI deletes, re-creates or reloads
	 * placed objects (a replay seek or load, code outside the editor), so the gizmo isn't left on a destroyed actor.
	 */
	void ReleaseSelection();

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
	 * tuning (UCrowdAudioSubsystem::SetSpaceOverride). Opened from the View menu.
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

	/** Bar along the top: logo, File / Edit / Create menus, Save, Load, View and Help menus, the gizmo's mode, World / Local and the Snap menu, and Back to Menu / Exit on the right. Also the thin margins around the screen. */
	void DrawTopBar(ULayoutEditorSystem& Layout);

	/** File menu's items: New Project..., Open Recent, Save, Save As / Load..., Revert to team layout, Back to Menu, Exit. */
	void DrawFileMenu(ULayoutEditorSystem& Layout);

	/** Edit menu's items: Undo, Redo, Copy, Paste, Duplicate, Delete, Select all, Focus, Rotate and Personalities. */
	void DrawEditMenu(ULayoutEditorSystem& Layout);

	/** Help menu's items: Controls... and Getting started, both opening the Controls window. */
	void DrawHelpMenu();

	/** Help > Controls: every key and mouse control of the editor, and a short "first station" list (Getting started).
	 *  Floating; opens by itself the first time the editor is used (bShownControls in GameUserSettings.ini). */
	void DrawControlsWindow();

	/** Opens the Controls window the first time the editor is used on this computer, and notes that it was. */
	void ShowControlsOnFirstRun();

	bool bShowControlsWindow = false;

	/** Help > Getting started: the Controls window scrolls to its Getting started list when next drawn. */
	bool bScrollToGettingStarted = false;

	/** ShowControlsOnFirstRun has looked at the flag this session. */
	bool bCheckedFirstRun = false;

	/** A popup was open last frame: an Esc this frame closed it, so it doesn't also stop placing or deselect. */
	bool bPopupOpenLastFrame = false;

	// Focus, rotate and snapping, and which keys work when: down to SnapPlacement, in ImGuiEditTools.cpp

	/** True while typing in an ImGui text box or in Unreal's console. */
	bool IsTyping() const;

	/** True while the editor's shortcut keys mustn't work: typing, or a menu or popup is open. */
	bool AreShortcutsBlocked() const;

	/** F: focus, T / Shift+T: rotate, 1: gizmo World / Local, 2: snapping on / off. */
	void HandleEditKeys();

	/** Moves the camera pawn to the view FrameCameraOn finds for Request. Unset if there's no pawn to move. */
	TOptional<FCameraFramingResult> MoveCameraTo(const FCameraFramingRequest& Request);

	/** Moves the camera to see the selected objects (F, Edit > Focus, a double-click in the Objects list). */
	void FocusCameraOnSelection();

	/** Turns the object being placed, or else the selection (T, Edit > Rotate). */
	void RotateSelectionOrPlacement(double Degrees);

	/** Turns the selected objects about the vertical through the gizmo's object. One undo step. */
	void RotateSelection(double Degrees);

	/** Snap dropdown's items: on / off, and the steps. */
	void DrawSnapMenu();

	/** The Snap button's label, with the steps while snapping is on. */
	FString GetSnapLabel() const;

	/** Where an object placed at Location goes: on the snap grid while snapping is on, its height unchanged. */
	FVector SnapPlacement(const FVector& Location) const;

	/** Create menu's items: every type that can be placed, and Stop placing. */
	void DrawCreateMenu(ULayoutEditorSystem& Layout);

	/** True while the left mouse button is down (a gizmo drag, a placing click) or a box or slider in a panel is in use. */
	bool IsUserEditing() const;

	/**
	 * Undoes (or redoes) the last layout change (ULayoutUndoRedoSystem) and selects the objects it changed, unless there
	 * are more than MaxSelectedAfterUndo.
	 */
	void UndoOrRedo(bool bUndo);

	/** Above this many changed objects (e.g. undoing Delete all), undo selects nothing: a huge selection is slow every frame. */
	static constexpr int32 MaxSelectedAfterUndo = 50;

	/** Copies the selected objects (ULayoutClipboard). */
	void CopySelection();

	/** Pastes the copied objects and selects the copies, with the gizmo on the last one. */
	void PasteCopied();

	/** Ctrl+D: copies and pastes the selected objects in one go (ULayoutClipboard::Duplicate) and selects the copies.
	 *  What was copied with Ctrl+C stays on the clipboard. */
	void DuplicateSelection();

	/** Ctrl+A: selects every placed object (not level objects), at most MaxSelectAll. */
	void SelectAllPlaced(const ULayoutEditorSystem& Layout);

	/** Select all stops here (with a top-bar message): a huge selection is slow every frame. */
	static constexpr int32 MaxSelectAll = 500;

	/** Shows Message in the top bar for a few seconds (the save / load result line), green, or red when bFailed. */
	void ShowTopBarMessage(const FString& Message, bool bFailed);

	/** When Ctrl+C last copied nothing (only level objects selected), and how long the tooltip saying so stays. */
	double NothingCopiedTime = -1000.0;
	static constexpr double NothingCopiedSeconds = 2.0;

	/** The game instance's project list (start menu projects), or null. */
	UProjectSystem* GetProjectSystem() const;

	/** This world's undo / redo, or null. */
	ULayoutUndoRedoSystem* GetUndoRedoSystem() const;

	/** This world's clipboard, or null. */
	ULayoutClipboard* GetClipboard() const;

	/** Shows the Save / Load dialog in front. */
	void OpenSaveLoadWindow();

	/** Back to the start menu, asking first if the layout has unsaved changes (ConfirmLeave). */
	void ReturnToMenu();

	/** Exit (top bar, File): quits, asking first if the layout has unsaved changes (ConfirmLeave). */
	void RequestExit();

	/** Asks Request in a popup (DrawConfirmPopup, next frame, outside any menu). Replaces a question not answered yet */
	void Confirm(FLayoutConfirmRequest&& Request);

	/** Asks Request if bAsk, else does it at once, showing its error (if any) in the top bar */
	void ConfirmIf(bool bAsk, FLayoutConfirmRequest&& Request);

	/**
	 * Leaving the layout (Exit, Back to Menu, opening another project or layout): does Action at once if nothing is
	 * unsaved, else asks with Save and ... / Don't save / Cancel. bCanSave false leaves Save out: the dialog's Load,
	 * whose name box (what Save saves under) holds the layout being loaded. Action's error is shown in the top bar.
	 */
	void ConfirmLeave(const FString& Title, const FString& ConfirmLabel, TFunction<bool(FString& OutError)> Action, bool bCanSave = true);

	/** UCrowdReplaySubsystem::OnRecordingCut: says in the Simulation bar how much of the recording was dropped */
	void HandleRecordingCut(double OldEnd, double NewEnd);

	/** Seconds recorded so far, and whether that's enough to ask before throwing it away (Restart, loading a replay) */
	static double GetRecordedSeconds(const UCrowdReplaySubsystem& Replay);
	static bool IsRecordingWorthAsking(const UCrowdReplaySubsystem& Replay) { return GetRecordedSeconds(Replay) >= MinRecordedSecondsToAsk; }

	/** Less than this recorded: nothing worth a question before throwing it away */
	static constexpr double MinRecordedSecondsToAsk = 1.0;

	/** Has the layout changed since it was saved or loaded (ULayoutUndoRedoSystem::HasUnsavedChanges) */
	bool HasUnsavedChanges() const;

	/**
	 * Saves the open project (UProjectSystem::SaveCurrentProject). With none open (a level started directly), saves under
	 * the current name, or opens the Save / Load dialog to ask for one when there is none.
	 */
	void SaveOrAskForName(ULayoutEditorSystem& Layout);

	/** Docks the panels into their default places: Place / Edit, Crowd & Ambient Settings and Objects tabbed on the right, Simulation under the 3D view. */
	void BuildDefaultDockLayout(unsigned int DockspaceId);

	/** Makes the game draw the 3D view only inside the dockspace's empty middle area (the area no panel covers). */
	void FitGameViewToCentralNode(unsigned int DockspaceId);

	/** Sets the part of the game window the 3D view is drawn in, as fractions of the window (0..1). */
	void SetGameViewRect(const FVector2f& Origin, const FVector2f& Size);

	/** "Place / Edit" panel: the block palette, the selected block and the crowd points, in that order. */
	void DrawPlaceEditWindow(ULayoutEditorSystem& Layout);

	/** Block tiles (pick one, then left-click in the world), the size of new blocks, and model import. */
	void DrawBlockPalette(ULayoutEditorSystem& Layout);

	/** "Edit Selected Block": position and rotation of the selected object if it isn't a crowd point, and its size or gate settings. */
	void DrawSelectedBlockSection(const ULayoutEditorSystem& Layout);

	/**
	 * "Crowd Points": Add Start Point (spawner) / Add End Point (waypoint), the list of points and the selected point,
	 * with a spawner's steps. Returns the point whose bin was clicked, deleted by the caller once the panel is drawn.
	 */
	AActor* DrawCrowdPointsSection(ULayoutEditorSystem& Layout);

	/** Start and end points listed in a box, each with select (pencil) and delete (bin) buttons. Returns the point to delete, if any. */
	AActor* DrawCrowdPointList(const ULayoutEditorSystem& Layout);

	/** Actor's name in the layout (greyed), or NothingSelectedHint when it is null. */
	void DrawSelectionName(const ULayoutEditorSystem& Layout, const AActor* Actor, const char* NothingSelectedHint) const;

	/** Position (m) and rotation (degrees) boxes for Actor, or empty disabled boxes when Actor is null. Applied when a box is left. */
	void DrawTransformEditor(AActor* Actor);

	/** Width / Length / Height boxes for a block, in metres (ULayoutEditorSystem::SetBlockSize). Applied when a box is left. */
	void DrawBlockSizeEditor(AStaticMeshActor& Block);

	/** Starts placing TypeIndex (or stops, with INDEX_NONE). Its turn goes back to 0, a block type's size boxes to its own size. */
	void StartPlacing(const ULayoutEditorSystem& Layout, int32 TypeIndex);

	/** Multiplier of the placing type's own size (ULayoutEditorSystem::SpawnObject) that gives the size typed in the panel. */
	FVector GetPlacementSizeMultiplier(const ULayoutEditorSystem& Layout) const;

	/**
	 * Shows the placement ghost where a click would place the placing type (PlacementGhostLocation, set by HandleWorldInput
	 * this frame), sized as it would be placed; hides it when not placing, over a panel or when nothing is under the mouse.
	 * Called every frame after HandleWorldInput.
	 */
	void UpdatePlacementGhost(const ULayoutEditorSystem& Layout);

	/** The see-through placement ghost, made the first time it's needed (not at BeginPlay, when the layout editor adopts the level's mesh actors). */
	AStaticMeshActor* GetOrMakePlacementGhost();

	/** Sets the ghost up for the placing type: its mesh, its parts (actor types) or a cube; every material see-through. */
	void SetUpPlacementGhost(const ULayoutEditorSystem& Layout, AStaticMeshActor& Ghost);

	/** A click on an object in a list: selects only it, or with Ctrl adds or removes it. */
	void SelectFromList(AActor* Actor);

	/** "Objects" panel: every editable object, click one to select it. */
	void DrawObjectsWindow(ULayoutEditorSystem& Layout);

	/** Bar docked under the 3D view: Run Simulation / Pause, Restart (UCrowdSimulationSubsystem), and the replay timeline. */
	void DrawSimulationBar();

	/** Simulation speed slider (0.25x-8x steps) in the Simulation bar: the live simulation and replay playback */
	void DrawSimulationSpeed(UCrowdSimulationSubsystem& Simulation);

	// The replay's parts of the Simulation bar and the Replays dialog, down to DrawReplayWindow: in ImGuiReplay.cpp

	/**
	 * The replay timeline (UCrowdReplaySubsystem): the recorded stretch, the head, and the time under the mouse. Clicking
	 * or dragging pauses and shows that moment; the bar's Run from Here then resumes from it, Live goes back to the end.
	 */
	void DrawReplayTimeline(UCrowdReplaySubsystem& Replay);

	/**
	 * The tooltip of a timeline marker's band under the pointer (Source: who set the marker): its label and span, the
	 * picture of its moment once the pointer has rested on it (UReplaySnapshotSubsystem), and what a click shows
	 * (MouseTime, the time under the pointer).
	 */
	void DrawMarkerTooltip(FName Source, const FReplayTimelineMarker& Marker, double MouseTime);

	/**
	 * Congestion controls in the Simulation bar (UCongestionMarkerSubsystem): the level that counts as congestion, and
	 * buttons jumping to the previous / next congestion marker.
	 */
	void DrawCongestionControls(UCrowdReplaySubsystem& Replay);

	/** Shows a timeline marker: seeks to Time (pausing) and, if the marker has one, looks at its focus */
	void JumpToMarker(UCrowdReplaySubsystem& Replay, double Time, const TOptional<FVector>& Focus);

	/**
	 * Moves the camera pawn to a clear view of Point (FrameCameraOn: near its heading, nothing in the way) and looks at it.
	 * Unset if there's no pawn to move.
	 */
	TOptional<FCameraFramingResult> FocusCameraOn(const FVector& Point);

	/** Seconds before a marker's start that the previous / next buttons show, to see what led to it */
	static constexpr double MarkerLeadSeconds = 3.0;

	/** Seconds the pointer rests on a marker's band before its picture is rendered and shown */
	static constexpr double SnapshotHoverDelay = 0.4;

	/** "Replays" dialog (File > Save / Load Replay...): save the recording under a name, or load a saved one. */
	void OpenReplayWindow();
	void DrawReplayWindow();

	/**
	 * "Pedestrian Flow Analysis Report" window (File > Analysis Report..., the Simulation bar's Report button): the report
	 * built from the replay recording (UCrowdReportSubsystem), its written sections, pictures and charts, Rebuild and
	 * Export HTML. Clicking a problem area shows it like clicking its congestion band (JumpToMarker). In ImGuiReport.cpp
	 */
	void OpenReportWindow();
	void DrawReportWindow();

	/** "Crowd & Ambient Settings" panel: how many agents there are, and sliders for the live crowd settings (UCrowdSettingsSubsystem). */
	void DrawCrowdSettingsWindow();

	/** "Navmesh" section of the Crowd & Ambient Settings panel: slope cap and obstacle tolerances, applied together by the Apply button. */
	void DrawNavRefinementSection();

	/** "Performance" panel: frame rate. */
	void DrawPerformanceWindow();

	/** "Save / Load" dialog (opened from the top bar): save under a new name or load a saved layout. */
	void DrawSaveLoadWindow(ULayoutEditorSystem& Layout);

	/** File > Import floorplan: picks a floorplan picture or DXF drawing and turns it into walls (USiteImportSubsystem). In ImGuiSiteImport.cpp */
	void OpenSiteImportWindow();
	void DrawSiteImportWindow();

	/** View > Heatmap: the density heatmap's levels, Fruin tables per kind of area and display (UHeatmapLayoutSubsystem,
	 *  saved with the layout). In ImGuiHeatmap.cpp */
	void DrawHeatmapWindow();

	/** Edit > Personalities...: the personalities every station shares (UCrowdPersonalityLibrary, in their own file), opened on
	 *  Select if given. In ImGuiPersonalities.cpp */
	void OpenPersonalitiesWindow(UCrowdPersonalityProfile* Select);
	void DrawPersonalitiesWindow();
	void DrawPersonalityDetails(UCrowdPersonalityLibrary& Library, UCrowdPersonalityProfile& Profile);
	void DrawDeletePersonalityPopup(UCrowdPersonalityLibrary& Library);
	/** Deletes a personality, giving its spawners Replacement (here, and other stations' when next opened): not undoable,
	 *  and not an undo step */
	void DeletePersonality(UCrowdPersonalityLibrary& Library, UCrowdPersonalityProfile& Profile, UCrowdPersonalityProfile* Replacement);

	/**
	 * The Import Floorplan panel's steps (ImGuiSiteImport.cpp): 1 choosing the areas on the whole floorplan (the picture in
	 * the panel: DrawAreaPicker), 2 a drawing's units and wall layers or a picture's scale, 3 the filters, 4 the preview
	 * and Generate
	 */
	void DrawAreaStep(USiteImportSubsystem& Importer);
	void DrawAreaPicker(USiteImportSubsystem& Importer);

	/**
	 * Read as metres, beside what's before it, for a drawing that's too small in its file's units (steps 1 and 2). True
	 * when pressed: the units changed, so a copy of the settings taken before is out of date
	 */
	bool DrawReadAsMetres(USiteImportSubsystem& Importer);
	void DrawDrawingLayers(USiteImportSubsystem& Importer);
	void DrawDrawingFilters(USiteImportSubsystem& Importer);
	void DrawPictureScale(USiteImportSubsystem& Importer);
	void DrawPictureFilters(USiteImportSubsystem& Importer);
	void DrawGenerateStep(USiteImportSubsystem& Importer);

	/**
	 * The Import Floorplan panel's two views (ImGuiSiteImport.cpp): Simple (DrawSimpleSiteImport: open, set up by itself, what
	 * was found with a Fix for each doubt, Make the layout) and All settings (DrawSiteImportSteps: the four steps). Both end in
	 * the Next steps once something was made (DrawSiteImportNextSteps)
	 */
	void DrawSiteImportModeSwitch();
	void DrawSimpleSiteImport(USiteImportSubsystem& Importer);
	void DrawSiteImportSteps(USiteImportSubsystem& Importer);
	void DrawSiteImportNextSteps(USiteImportSubsystem& Importer);

	/** A drawing not set up yet in the Simple view (opened in All settings, or a layout's with no areas): only Set up for me is shown, no preview */
	bool IsWaitingForSiteImportSetUp(const USiteImportSubsystem& Importer) const;

	/** The floorplan's name with Show on the floor, Opacity and Remove; or why it couldn't be read; or what can be opened */
	void DrawFloorplanInfo(USiteImportSubsystem& Importer);

	/** The Open dialog, then the floorplan read (in the Simple view a drawing is set up by itself: USiteImportSubsystem::AutoSetUp) */
	void OpenFloorplanFromDialog(USiteImportSubsystem& Importer);

	/**
	 * Sets a drawing up by itself: RequestSiteImportAutoSetUp runs RunSiteImportAutoSetUp (USiteImportSubsystem::AutoSetUp)
	 * at once, or asks first (bConfirmSiteImportAutoSetUp, the popup DrawSiteImportAutoSetUpConfirmation draws) when it
	 * would replace areas already marked
	 */
	void RequestSiteImportAutoSetUp(USiteImportSubsystem& Importer);
	void RunSiteImportAutoSetUp(USiteImportSubsystem& Importer);
	void DrawSiteImportAutoSetUpConfirmation(USiteImportSubsystem& Importer);

	/** Generate from either view: the gizmo taken off generated objects first, the result in the message line. True if placed */
	bool GenerateSiteImportFromPanel(USiteImportSubsystem& Importer);

	/** Takes the gizmo off a generated object before Generate or Clear deletes it (the selection drops deleted objects by itself) */
	void HideGizmoOnGeneratedObjects(const USiteImportSubsystem& Importer);

	/** The replay timeline shows a past moment: Generate and Clear are off (Live would undo them, as it puts the past layout back) */
	bool IsTimelineShowingPast() const;

	/** A Fix in the Simple view: All settings, opened at the control that fixes it, with its area selected and what to do said */
	void ApplySiteImportFix(USiteImportSubsystem& Importer, const FSiteImportFinding& Finding);

	/** The Import Floorplan panel's result line (green, or red when bFailed) */
	void SetSiteImportMessage(const FString& Message, bool bFailed);
	void DrawSiteImportMessage() const;

	/**
	 * While measuring the scale or drawing the keep area on the floorplan, takes the world clicks: returns true if it did.
	 * Called by HandleWorldInput
	 */
	bool HandleFloorplanClick();

	/** Stops measuring the scale, drawing the keep area, and the picker's level picking or aligning (Esc, closing the panel, another floorplan) */
	void StopFloorplanClicks();

	/** The point on the floorplan picture's plane under the mouse. False if the mouse ray doesn't go down to it */
	bool GetFloorPointUnderMouse(FVector& OutPoint) const;

	/** Draws over the 3D view: the line being measured, the keep area (or the one being drawn), the previewed walls */
	void DrawFloorplanOverlay() const;

	/** Where a point in the world appears in ImGui's coordinates. False if it isn't in front of the camera */
	bool ProjectToImGui(const FVector& WorldLocation, FVector2D& OutPoint) const;

	/** The popup of the question Confirm asked. */
	void DrawConfirmPopup();

	/** File > New Project...: asks for a name, then switches level (saying unsaved changes are lost if there are any). */
	void DrawProjectPopups();

	/** Saves the layout under the name in the Save / Load dialog. */
	void SaveLayout(ULayoutEditorSystem& Layout);

	/**
	 * Draws each selected object's name above it on screen.
	 * The outline itself is drawn by M_SelectionOutline.
	 */
	void DrawSelectionHighlight(const ULayoutEditorSystem& Layout) const;

	/** Outlines on the floor of each selected point's arrival area and arrival tolerance (ImGui, so also in Shipping). */
	void DrawArrivalAreas(const ULayoutEditorSystem& Layout) const;

	/** Moves the silhouette outline (Custom Depth) to the selected actors when the selection changes. */
	void UpdateSelectionOutline();

	/**
	 * Finds what is under the mouse cursor. Falls back to the ground plane (Z = 0) if nothing is hit.
	 * bIgnoreOverlays looks through throughput gates and lane zones (clickable while editing), so objects placed behind or in
	 * one land on the floor instead of on it. Otherwise a click in a lane zone picks an object standing inside it over the zone.
	 */
	bool TraceUnderMouse(FVector& OutLocation, AActor*& OutActor, bool bIgnoreOverlays = false) const;

	/** Count, flow rate, size and direction of the selected throughput gate, in the Place / Edit panel. */
	void DrawSelectedGateSettings(AThroughputTrigger& Gate);

	/** Flow (two-way, one-way, alternating), belt speed and direction of the selected lane zone, in the Place / Edit panel. */
	void DrawSelectedLaneZoneSettings(ACrowdLaneZone& Zone);
	// An escalator's own settings (which way it runs), above its lane zone settings
	void DrawSelectedEscalatorSettings(ACrowdEscalator& Escalator);
	// A lift's floors, their spacing and its speed, and what its cabin holds, in the Place / Edit panel
	void DrawSelectedLiftSettings(ACrowdLift& Lift);

	/** The selected Density Area's kind of area (walkway, stairway, queuing), in the Place / Edit panel. In ImGuiHeatmap.cpp */
	void DrawSelectedDensityAreaSettings(ADensityArea& DensityArea);

	/** Batch size, spawn delay and the list of steps its agents go through, for the selected spawner in the Place / Edit panel. */
	void DrawSelectedSpawnerSettings(const ULayoutEditorSystem& Layout, ASpawnerWaypoint& Spawner);

	/** "Sets" box of the selected point (waypoint or spawner): the sets it's in, comma-separated, which SET steps pick a random member of.
	 *  With several points selected it shows and edits the sets they all share, keeping each one's other sets. */
	void DrawSelectedPointSets(const ABaseWaypoint& Point);

	/** "Name" box of the only selected point, above its Sets box. A rename is one undo step that also points every spawner
	 *  step going to the point by name at the new name; a name another point of its class holds is refused. */
	void DrawSelectedPointName(ABaseWaypoint& Point);

	/** Arrival area (where agents walking here pick their spot, and despawn after a last step) and arrival tolerance of the
	 *  selected point. The value changed goes to every selected point; their other values stay. */
	void DrawSelectedPointArrival(ABaseWaypoint& Point);

	/** Selects only Actor and moves the transform gizmo onto it (or clears the selection and hides the gizmo when Actor is null). */
	void SelectWithGizmo(AActor* Actor);

	/** Stops replay playback before the selection or the layout changes: its next seek would undo the change */
	void StopReplayPlayback();

	/** Restart Simulation (the Simulation bar's, the Personalities panel's): the crowd removed and spawning started again */
	void RestartSimulation();

	/** Ctrl+click: adds Actor to the selection, or removes it if it is already selected. The gizmo goes to the last selected object. */
	void ToggleSelectWithGizmo(AActor* Actor);

	/** Adds Actors to the selection and puts the gizmo on the last selected object, for objects just made or changed in code (paste, undo). */
	void AddToSelectionWithGizmo(TConstArrayView<AActor*> Actors);

	/** Keeps the gizmo's move and rotate in World or Local space (bLocalGizmoSpace), and scale always Local. */
	void ApplyGizmoSpace();

	/** Gives the gizmo the snapping chosen in the top bar. */
	void ApplyGizmoSnap();

	/** Puts the transform gizmo on Actor (or hides it when Actor is null) without changing the selection. */
	void MoveGizmoTo(AActor* Actor);

	/** The selected objects that still exist, in selection order. */
	TArray<AActor*> GetSelectedActors() const;

	/** The last selected object: the one the gizmo is on. Null when nothing is selected. */
	AActor* GetPrimarySelection() const;

	bool IsSelected(const AActor* Actor) const;

	/** Deletes Actor (one undo step), first hiding the gizmo if it is attached to it. */
	void DeleteWithGizmo(ULayoutEditorSystem& Layout, AActor* Actor);

	/** Deletes Actors as one undo step, hiding the gizmo first if it is on one of them. */
	void DeleteObjectsWithGizmo(ULayoutEditorSystem& Layout, TConstArrayView<AActor*> Actors);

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

	// Which panels are open (View menu). Closing a panel gives its space to the 3D view.
	bool bShowPlaceEditWindow = true;
	bool bShowObjectsWindow = true;
	bool bShowCrowdSettingsWindow = true;
	bool bShowSaveLoadWindow = false;
	bool bShowPerformanceWindow = false;
	bool bShowDemoWindow = false;
	bool bShowCrowdAudioWindow = false;
	bool bShowSiteImportWindow = false;
	bool bShowHeatmapWindow = false;
	bool bShowPersonalitiesWindow = false;
	/** The panel was opened to show why the personality file couldn't be read (once) */
	bool bShownPersonalityLoadWarning = false;

	/** The Personalities panel: the personality shown, the one its Delete asks about and what its spawners get instead */
	TWeakObjectPtr<UCrowdPersonalityProfile> SelectedPersonality;
	TWeakObjectPtr<UCrowdPersonalityProfile> PendingDelete;
	TWeakObjectPtr<UCrowdPersonalityProfile> DeleteReplacement;
	/** Its Name field (UCrowdPersonalityLibrary::MaxNameLength characters in UTF-8), and the personality it was filled
	 *  from (filled again when the selection changes) */
	char PersonalityNameBuffer[257] = {};
	TWeakObjectPtr<UCrowdPersonalityProfile> NameBufferOwner;
	/** Why the shared personality file couldn't be saved last time; empty: saved */
	FString PersonalitySaveError;

	/** The Heatmap panel's last warning (Detect levels found nothing); empty: none */
	FString HeatmapMessage;

	/** View > Reset Layout: put every panel back in its default place on the next frame. */
	bool bResetDockLayout = false;

	/** Set by the default layout: makes Place / Edit the open tab of the right-hand panel. */
	bool bFocusPlaceEditWindow = false;

	/** Set by the default layout: the Performance panel floats, so it is moved to its place when next drawn. */
	bool bPlacePerformanceWindow = false;

	/** The question Confirm asked, until it is answered; bOpenConfirmPopup opens its popup outside the menu it came from. */
	TOptional<FLayoutConfirmRequest> PendingConfirm;
	bool bOpenConfirmPopup = false;

	/** Why the confirmed action failed, shown in the popup. */
	FString ConfirmError;

	/** Set from the File menu, opened in DrawProjectPopups so the popup has the same ID stack. */
	bool bOpenNewProjectPopup = false;

	/** Projects listed in File > Open Recent, read when the File menu opens. */
	TArray<FProjectInfo> RecentProjects;

	/** Name typed for File > New Project (UTF-8) */
	char NewProjectNameBuffer[64] = "";

	/** Why the last New Project failed, shown in its popup. Empty if it didn't. */
	FString ProjectError;

	/** Part of the game window the 3D view was last fitted to (fractions of the window), to only re-layout on change. */
	FVector2f GameViewOrigin = FVector2f::ZeroVector;
	FVector2f GameViewSize = FVector2f::UnitVector;

	/** Type placed by left-clicking in the world, or INDEX_NONE when not placing. */
	int32 PlacingTypeIndex = INDEX_NONE;

	/** Type of the last object placed, placed again by the 3 key. INDEX_NONE until something is placed or after that type is removed. */
	int32 LastPlacedTypeIndex = INDEX_NONE;

	/** PlacementSize the last object was placed at, given back by the 3 key. */
	FVector LastPlacedSize = FVector::OneVector;

	/** Where a click would place the placing type this frame (on what is under the mouse), unset over a panel or when nothing is hit. */
	TOptional<FVector> PlacementGhostLocation;

	/**
	 * See-through copy of the object about to be placed, following the mouse while placing (transient, no collision, so
	 * traces never hit it). Not a layout object. Destroyed in Deinitialize.
	 */
	TWeakObjectPtr<AStaticMeshActor> PlacementGhost;

	/**
	 * Type the ghost is set up for. For an actor class, the ghost's parts (FLayoutThumbnails::GetParts, one see-through
	 * component each) were taken from one placed by a click at the origin; with none, its default components' box
	 * (PlacementGhostTypeBox) is shown as a cube.
	 */
	int32 PlacementGhostTypeIndex = INDEX_NONE;
	TArray<TWeakObjectPtr<UStaticMeshComponent>> PlacementGhostParts;
	FBox PlacementGhostTypeBox = FBox(ForceInit);

	/** Cube and see-through material of the ghost, loaded in the constructor so they're cooked into the .exe */
	UPROPERTY()
	TObjectPtr<UStaticMesh> PlacementGhostCube;
	UPROPERTY()
	TObjectPtr<UMaterialInterface> PlacementGhostMaterial;
	/** Turn given to the object about to be placed (T), degrees. Reset when a type is picked. */
	float PlacementYaw = 0.f;

	/** PlacementYaw the last object was placed at, given back by the 3 key. */
	float LastPlacedYaw = 0.f;

	/** Imported model the "Remove model?" popup is asking about, or INDEX_NONE. */
	int32 RemovingTypeIndex = INDEX_NONE;

	/** Size in metres (X = length, Y = width, Z = height) given to new blocks. Reset to the type's own size when a block type is picked. */
	FVector PlacementSize = FVector::OneVector;

	/** Preview pictures on the block palette's tiles, and the placement ghost's parts. Created at BeginPlay, so only in worlds that show the panel. */
	TUniquePtr<FLayoutThumbnails> Thumbnails;

	/** Keeps Ctrl shortcuts' letters (Ctrl+D, Ctrl+A) from moving the camera too. Registered at BeginPlay, removed in Deinitialize. */
	TSharedPtr<FShortcutKeyFilter> ShortcutKeyFilter;

	/** Selected objects in the order they were selected (Ctrl+click selects several). The last one has the gizmo. */
	TArray<TWeakObjectPtr<AActor>> SelectedActors;

	/** A click in the world changed the selection: put the gizmo on the last selected object next frame, after
	 *  BP_CCPawn has moved it to whatever was clicked. */
	bool bSyncGizmoToSelection = false;

	/** Object the gizmo is on, and the frame (GFrameCounter) it last changed. A click on the gizmo leaves it unchanged,
	 *  a click on an object moves it, a frame or two before ImGui reports the click. See IsGizmoClick. */
	TWeakObjectPtr<const AActor> TrackedGizmoTarget;
	uint64 GizmoTargetChangedFrame = 0;

	/** The gizmo's object (last selected) and where it was last frame, to see how far the gizmo moved it. */
	TWeakObjectPtr<AActor> GroupPivotActor;
	FVector GroupPivotLocation = FVector::ZeroVector;
	FQuat GroupPivotRotation = FQuat::Identity;

	/** Gizmo moves and rotates along the object's own axes (Local) instead of the world's. Key 1 or the top bar button. */
	bool bLocalGizmoSpace = false;

	/** The gizmo shows its scale handles, which are always Local, so the World / Local button is greyed out. */
	bool bGizmoScaling = false;

	/** The gizmo's mode as the top bar shows it ("Move", "Rotate" or "Scale"; R switches), read by ApplyGizmoSpace. Empty if unknown. */
	FString GizmoModeLabel;
	/** Gizmo moves and rotates in steps, and objects are placed on the grid. Key 2 or the top bar's Snap menu. */
	bool bSnapEnabled = true;
	double MoveStepMetres = 0.5;

	/** Also how far T turns, with snapping on or off. */
	double RotateStepDegrees = 10.0;

	/** True once the "snapping doesn't work" warning has been logged. */
	bool bWarnedGizmoSnap = false;

	/** True once the "World / Local doesn't work" warning has been logged, so it's only logged once, not every frame. */
	bool bWarnedGizmoSpace = false;

	/** Post-process material that outlines whatever is drawn into Custom Depth */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> SelectionOutlineMaterial;

	// Agent Configs
	TMap<FString, FMassMovingAvoidanceParameters> LiveAvoidance;
	FConfigStore ConfigStore;
	int32 SelectedConfigIndex{ INDEX_NONE };
	bool bConfigsLoaded{};

	// Navmesh refinement (UNavRefinementSubsystem): edited here, and only applied to the world when Apply is pressed
	FNavRefinementSettings PendingNavSettings;
	// What was applied when PendingNavSettings was last taken from it (unset until the panel is first drawn)
	TOptional<FNavRefinementSettings> LastAppliedNavSettings;

	/** Actors currently drawn into Custom Depth, i.e. currently outlined */
	TArray<TWeakObjectPtr<AActor>> OutlinedActors;

	/** Text of the selected point's Sets box (UTF-8). Filled from the point while it isn't being typed in, so a new selection or an undo shows */
	char PointSetsBuffer[1024] = "";

	/** The Sets box has keyboard focus: PointSetsBuffer keeps the typed text instead of being refilled from the point */
	bool bTypingPointSets = false;

	/** Text of the selected point's Name box (UTF-8), the point it was filled from, and whether it is being typed in (as the Sets box) */
	char PointNameBuffer[128] = "";
	TWeakObjectPtr<const AActor> PointNameBufferFor;
	bool bTypingPointName = false;

	/** Why the last rename of PointNameErrorFor was refused (name in use, empty), shown under its Name box until it is typed in again */
	FString PointNameError;
	TWeakObjectPtr<const AActor> PointNameErrorFor;

	/** Layout name typed in the Save / Load box (UTF-8, as ImGui uses) */
	char LayoutNameBuffer[64] = "layout";

	/** Layout files found on disk. Re-scanned when bSavedLayoutsDirty is set, not every frame. */
	TArray<FString> SavedLayouts;
	bool bSavedLayoutsDirty = true;

	/** Result of the last save or load, shown in the Save / Load dialog and for a few seconds in the top bar */
	FString SaveLoadMessage;
	bool bSaveLoadFailed = false;
	double SaveLoadMessageTime = 0.0;

	/** Import Floorplan panel: the result of the last open, Generate or Clear (the settings are USiteImportSubsystem's) */
	FString SiteImportMessage;
	bool bSiteImportFailed = false;

	/**
	 * Import Floorplan panel, choosing areas: the picture's zoom and pan, a box being drawn or a corner being dragged,
	 * the suggestions shown (ImGuiSiteImport.cpp)
	 */
	TPimplPtr<FAreaPickerState> AreaPicker;

	/** Import Floorplan panel: the previewed walls are drawn in the picture and on the floor */
	bool bShowWallPreview = true;

	/** Import Floorplan panel: the Simple view (else All settings, the four steps), for the session */
	bool bSimpleSiteImport = true;

	/** Import Floorplan panel: the last Generate placed something: the Next steps are shown (until another floorplan or set-up) */
	bool bShowSiteImportNextSteps = false;

	/** Import Floorplan panel: Set up for me or Start again was asked over areas already marked: the confirmation opens */
	bool bConfirmSiteImportAutoSetUp = false;

	/** Measuring the scale on the picture: waiting for clicks, the points clicked so far (2 when done), and the result */
	bool bMeasuringScale = false;
	TArray<FVector, TInlineAllocator<2>> MeasurePoints;
	double MeasuredPixels = 0.0;
	double MeasuredMetres = 10.0;

	/** Drawing the keep area on the floorplan: waiting for its two corners, the first one once clicked */
	bool bPickingKeepArea = false;
	TOptional<FVector> KeepAreaFirstCorner;

	/** Measuring the scale or drawing the keep area: the floorplan takes the world clicks (HandleFloorplanClick), Esc stops it */
	bool IsTakingFloorplanClicks() const { return bMeasuringScale || bPickingKeepArea; }

	/** Replays dialog: open, the name typed (UTF-8), the files found (re-scanned when dirty) */
	bool bShowReplayWindow = false;
	char ReplayNameBuffer[64] = "replay";
	TArray<FString> SavedReplays;
	bool bSavedReplaysDirty = true;

	/** Analysis report window: open, and the result of the last export */
	bool bShowReportWindow = false;
	FString ReportMessage;
	bool bReportFailed = false;

	/** Result of the last replay action (resume, save, load), shown under the timeline */
	FString ReplayMessage;
	bool bReplayFailed = false;

	/** Said for a while after the recording was cut (UCrowdReplaySubsystem::OnRecordingCut), and when */
	FString RecordingCutMessage;
	double RecordingCutMessageTime = 0.0;

	/** A timeline marker the mouse went down on: shown when let go without dragging (a drag scrubs as usual) */
	bool bMarkerPressed = false;
	double PressedMarkerTime = 0.0;	// Where on the marker it was clicked
	TOptional<FVector> PressedMarkerFocus;

	/**
	 * The marker whose band the pointer is on (none: unset), by its source and start (which stay while a live
	 * congestion's band grows), and since when (real seconds), for SnapshotHoverDelay
	 */
	TOptional<TPair<FName, double>> HoveredMarkerKey;
	double HoverMarkerSince = 0.0;

	// Opening and loading (ImGuiLayoutFiles.cpp), the selection labels' limit and the Objects list's search

	/** True once this frame (or an earlier one) asked to open a level: OpenLevel travels at the start of the next frame */
	bool IsLevelOpening() const;

	/** Over everything while a level is being opened: "Opening <name>..." for a project or station, else "Loading..." */
	void DrawLevelOpeningOverlay() const;

	/** Shows the result of loading the open project's layout once it's in, in the top bar (a failure in red) */
	void ShowPendingLayoutLoadResult();

	/** Above this many selected objects, their names aren't drawn over them (DrawSelectionHighlight) */
	static constexpr int32 MaxSelectionLabels = 50;

	/** The Objects panel's search by name and type filter (INDEX_NONE: all types) */
	char ObjectSearchBuffer[64] = "";
	int32 ObjectFilterTypeIndex = INDEX_NONE;
};
