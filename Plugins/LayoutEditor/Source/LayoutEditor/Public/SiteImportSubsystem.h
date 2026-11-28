#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"
#include "DxfSource.h"
#include "DxfViews.h"
#include "Escalators.h"
#include "FloorAlignment.h"
#include "FloorplanImage.h"
#include "Labels.h"
#include "SectionFit.h"
#include "SectionLines.h"
#include "Stairs.h"
#include "Subsystems/WorldSubsystem.h"
#include "SiteImportSubsystem.generated.h"

class AFloorplanUnderlay;
class ASpawnerWaypoint;
class ULayoutEditorSystem;
class ULayoutUndoRedoSystem;
class UTexture2D;

/**
 * What a drawing's object (FDxfObject) is placed as: the layout editor's Barrier, Pillar (round pillars), Box (boxes,
 * square pillars), Gantry / Gantry (accessible), Escalator (2 lanes) / Escalator (1 lane), or a Box tipped up as a stair.
 */
enum class ESiteImportObjectKind : uint8 {
	Barrier,
	Pillar,
	Box,
	Gantry,
	AccessibleGantry,
	Escalator,
	SingleLaneEscalator,
	Stair,
};

/** How many objects of each kind (ESiteImportObjectKind): gantries and escalators of both kinds together. */
struct FSiteImportObjectCounts {
	int32 Barriers = 0;
	int32 Pillars = 0;
	int32 Boxes = 0;
	int32 Gantries = 0;
	int32 Escalators = 0;
	int32 Stairs = 0;

	void Add(ESiteImportObjectKind Kind) {
		switch (Kind) {
		case ESiteImportObjectKind::Barrier: ++Barriers; break;
		case ESiteImportObjectKind::Pillar: ++Pillars; break;
		case ESiteImportObjectKind::Box: ++Boxes; break;
		case ESiteImportObjectKind::Gantry: case ESiteImportObjectKind::AccessibleGantry: ++Gantries; break;
		case ESiteImportObjectKind::Escalator: case ESiteImportObjectKind::SingleLaneEscalator: ++Escalators; break;
		case ESiteImportObjectKind::Stair: ++Stairs; break;
		}
	}

	int32 GetTotal() const { return Barriers + Pillars + Boxes + Gantries + Escalators + Stairs; }
};

/** What one floor of a floorplan gave (USiteImportSubsystem::BuildFloors), for the panel's step 4. */
struct FSiteImportFloor {
	/** Its area's name when built (a rename doesn't rebuild the preview: the panel shows the area's name now), and index; empty and INDEX_NONE without areas */
	FString Name;
	int32 AreaIndex = INDEX_NONE;
	double FloorHeight = 0.0;
	int32 WallCount = 0;
	int32 SlabCount = 0;

	/** Objects from its object layers (drawings only), by the kind they're placed as */
	FSiteImportObjectCounts ObjectCounts;

	/** Spawners and waypoints from its Labels layers' texts (drawings only) */
	int32 SpawnerCount = 0;
	int32 WaypointCount = 0;

	/** Some of its slabs came from Floors-layer shapes */
	bool bSlabsFromDrawing = false;

	/** One of its slabs is a box under its walls (a raised floor with no slab drawn at its own height) */
	bool bSlabUnderWalls = false;

	/** How many of its slabs are at another height than the floor's (their shapes' levels in a section), and those heights, lowest first */
	int32 OtherHeightSlabCount = 0;
	TArray<double> OtherSlabHeights;
};

/**
 * Text over the preview in the picker: a slab at another height than its floor's (that height), an escalator whose
 * direction is a guess ("direction?") or that reaches its floor only across a gap (how far: "0.35 m off").
 */
struct FSiteImportPreviewLabel {
	/** Its middle in the overview picture (0 - 1) */
	FVector2D OverviewCentre = FVector2D::ZeroVector;
	FString Text;
};

/** Walls, slabs and objects built from a floorplan, ready to place (Generate) or to show (the preview), and what the message says about them. */
struct FSiteImportBuild {
	/** Every floor's walls, at their heights and shifts (world axes, metres) */
	TArray<FWallBox> Walls;

	/** The slabs under the floors (Floor objects): their Floors-layer shapes (at 0 m too), or one under a raised floor's walls */
	TArray<FWallBox> Slabs;

	/**
	 * Barriers, boxes, pillars, gantries and escalators from the drawing's object layers (FDxfObject), placed as the walls
	 * (gantries and escalators as their actors); none for a picture
	 */
	TArray<FDxfObject> Objects;

	/** What settling the escalators across the floors (SiteImport::ResolveEscalators) left out, guessed or settled across a gap */
	FEscalatorResolveCounts EscalatorResolveCounts;

	/** What settling the stairs across the floors (SiteImport::ResolveStairs) couldn't settle */
	FStairResolveCounts StairResolveCounts;

	/**
	 * The floor (its area's name) every escalator settled across a gap misses, when they all miss one; empty if several,
	 * none or no areas
	 */
	FString EscalatorGapFloorName;

	/** Escalators whose wells were cut out of the slabs over them (SiteImport::CutEscalatorWells) */
	int32 EscalatorWellsCut = 0;

	/**
	 * Per slab, once wells are cut out of them: the index of the slab it is a piece of (pieces of one slab follow each
	 * other); empty if no well cut a slab
	 */
	TArray<int32> SlabSourceIndices;

	/**
	 * Spawners and waypoints from the Labels layers' texts (FDxfLabelPoint), on their floors: Location at the top of the slab
	 * under them (world axes, metres); none for a picture
	 */
	TArray<FDxfLabelPoint> LabelPoints;

	/** Names two or more label points of one kind share (SiteImport::FindDuplicateLabelNames): all but the first placed get another name */
	TArray<FString> DuplicateLabelNames;

	/** Labels layers' texts left out as views' titles (FDxfLabelPointsResult::TitlesLeftOut), every floor's */
	int32 LabelTitlesLeftOut = 0;

	/** Indices into the drawing's texts of the UP / DN texts that gave an escalator its way, every floor's: never labels */
	TArray<int32> DirectionTextIndices;

	/** Index into the areas of the floor each wall, slab and object is on (INDEX_NONE without areas): the picker shows them on its plan */
	TArray<int32> WallAreaIndices;
	TArray<int32> SlabAreaIndices;
	TArray<int32> ObjectAreaIndices;
	TArray<int32> LabelPointAreaIndices;

	/** Per slab: at another height than its floor's (a landing at its shape's level), labelled in the picker */
	TArray<bool> SlabAtOtherHeightFlags;

	/** One per floor, in area order (one without areas) */
	TArray<FSiteImportFloor> Floors;

	FVector2D PlanSize = FVector2D::ZeroVector;
	FString Summary;

	/** What to change for fewer walls, and what to check when the plan is too large: the source's own settings */
	const TCHAR* FewerWallsHint = TEXT("");
	const TCHAR* ScaleSetting = TEXT("");

	/**
	 * How far the walls reach from the world centre, in metres: a drawing's (SiteImport::GetDxfReachMetres), or a shifted
	 * floor's from where its shift puts it; 0 for an unshifted picture
	 */
	double ReachMetres = 0.0;
};

/** What the pictures of the floors other than the main one are drawn from: their heights and shifts only move them. */
struct FFloorUnderlaysKey {
	TArray<int32> AreaIndices;
	TArray<FBox2D> AreaBoxes;
	int32 MainAreaIndex = INDEX_NONE;

	/** A picture's scale (it sizes the parts); 0 for a drawing */
	double MetresPerPixel = 0.0;

	bool operator==(const FFloorUnderlaysKey& Other) const = default;
};

/** A floor's geometry to align it by (USiteImportSubsystem::GetAlignmentGeometry), and the floorplan revision and units it's for (the box is in the geometry). */
struct FAlignmentGeometryCache {
	FFloorAlignmentGeometry Geometry;
	int32 FloorplanRevision = INDEX_NONE;
	double MetresPerUnit = 0.0;
};

/** How sure the importer is of one thing it set up (FSiteImportFinding). */
enum class ESiteImportFindingState : uint8 {
	/** Found, nothing to do */
	Ok,
	/** Guessed: worth a look */
	Check,
	/** Not found: the layout comes out wrong without it */
	Missing,
};

/** What a finding is about, so it can be put right (the panel opens the setting for it). */
enum class ESiteImportFix : uint8 {
	None,
	/** The plans and sections marked on the floorplan */
	Areas,
	/** A side view's levels (AreaIndex: the side view) */
	Levels,
	/** A floor's height (AreaIndex: the floor) */
	FloorHeight,
	/** Where a floor sits over the others, its shift (AreaIndex: the floor) */
	FloorShift,
	/** What each layer of a drawing holds (its role) */
	Layers,
	/** The drawing's units */
	Units,
};

/** One thing the importer set up, in plain words for the Simple view (USiteImportSubsystem::GetSetUpFindings). */
struct FSiteImportFinding {
	ESiteImportFindingState State = ESiteImportFindingState::Ok;
	FString Text;
	ESiteImportFix Fix = ESiteImportFix::None;
	int32 AreaIndex = INDEX_NONE;
};

/**
 * Builds a station's walls from a floorplan, a picture or a DXF drawing (SiteImport plugin does the conversion), and
 * places them as ordinary Wall objects, so they can be edited, saved, copied and undone like hand-placed ones. Shows the
 * floorplan on the floor under them (AFloorplanUnderlay; a drawing as a picture made from its lines). Contains no ImGui
 * code (the Import Floorplan panel calls these) and no file code for layouts: FLayoutSaveLoad reads the floorplan,
 * settings and generated walls from here and saves them, next to the layout file.
 */
UCLASS()
class LAYOUTEDITOR_API USiteImportSubsystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	/**
	 * Shows the Windows Open dialog for floorplans, starting in GetFloorplanDirectory (Windows may start in the folder last
	 * picked instead). Returns false if the user cancelled or it failed (OutError says why).
	 */
	bool OpenFileDialog(FString& OutPath, FString& OutError) const;

	/**
	 * The team's floorplans and drawings (Floorplans/ in the project, in git and staged with the .exe), where the Open
	 * dialog starts. Only a starting place: a floorplan saved with a layout is copied to the layout's _Reference folder.
	 */
	static FString GetFloorplanDirectory();

	/**
	 * Reads the floorplan at Path, a picture or a DXF drawing (by its extension), replacing the one loaded before. Keeps
	 * the previous one if it can't be read.
	 */
	bool LoadFloorplan(const FString& Path, FString& OutError);

	/**
	 * Uses Image as the floorplan and shows it on the floor. DisplayName is for the UI; SourceFile is the file it came
	 * from, copied when the layout is saved (empty: the picture is written as a PNG instead). For the tests and the loaders.
	 */
	void SetFloorplan(FGrayImage&& Image, const FString& DisplayName, const FString& SourceFile = FString());

	/**
	 * Uses a DXF drawing as the floorplan and shows its lines on the floor. SourceFile is the .dxf, copied when the layout
	 * is saved (a drawing without one can't be saved with a layout). InSettings: the drawing settings to use (a layout's);
	 * null keeps the current ones but uses the file's own units. Either way, settings without layer roles get them
	 * (SiteImport::InitLayerRoles: a new drawing's guessed, an older layout's from its wall layers), and no origin means
	 * the centre of its wall layers, fixed from then on.
	 */
	void SetDrawing(FDxfDrawing&& InDrawing, const FString& DisplayName, const FString& SourceFile, const FDxfSettings* InSettings = nullptr);

	/** Forgets the floorplan (and its file: the next save leaves it out) and takes it off the floor. The walls made from it stay. */
	void ClearFloorplan();

	bool HasFloorplan() const { return !Floorplan.IsEmpty(); }

	/** Goes up whenever the floorplan is replaced or removed (opened, loaded with a layout, cleared): the panel resets its own state then. */
	int32 GetFloorplanRevision() const { return FloorplanRevision; }

	/** The floorplan is a DXF drawing (GetDrawing), not a picture. */
	bool IsDrawing() const { return bIsDrawing; }

	const FString& GetFloorplanName() const { return FloorplanName; }
	FIntPoint GetFloorplanSize() const { return FIntPoint(Floorplan.Width, Floorplan.Height); }

	/**
	 * The picture itself, or for a drawing the picture of it on the floor (empty if there's none), and the file it came
	 * from (empty if it was made in memory).
	 */
	const FGrayImage& GetFloorplan() const { return Floorplan; }
	const FString& GetSourceFile() const { return SourceFile; }

	/** The loaded drawing (empty unless IsDrawing). */
	const FDxfDrawing& GetDrawing() const { return Drawing; }

	/**
	 * What Generate uses for a drawing. Saved with the layout. SetDrawingSettings clamps them (FDxfSettings::Sanitize) and
	 * redraws the drawing on the floor when that changes it (SiteImport::ChangesDrawingPicture).
	 */
	const FDxfSettings& GetDrawingSettings() const { return DrawingSettings; }
	void SetDrawingSettings(const FDxfSettings& NewSettings);

	/**
	 * Puts the centre of the wall layers' lines (with areas, only the import area's wall lines; choosing an area centres
	 * on its box instead) at the world origin (FDxfSettings::Origin), and stops using the drawing's own (0, 0). A drawing's origin is fixed when it's opened, so
	 * changing the wall layers doesn't move it; this moves it, and walls generated again with it.
	 */
	void CentreDrawingOnWallLayers();

	/**
	 * The drawing's own (0, 0) as the world origin (FDxfSettings::bUseDrawingOrigin), kept while areas are chosen; off
	 * goes back to the middle of the wall layers (CentreDrawingOnWallLayers). Walls move when generated again.
	 */
	void SetUseDrawingOrigin(bool bUse);

	/** Size of the drawing's wall layers in metres (SiteImport::GetDxfPlanSizeMetres, kept up to date): X along the world X axis, Y along Y. */
	FVector2D GetDrawingPlanSizeMetres() const { return DrawingPlanSize; }

	/** How far the drawing's walls reach from the world centre, metres (SiteImport::GetDxfReachMetres, kept up to date). */
	double GetDrawingReachMetres() const { return DrawingReach; }

	/** SiteImport::IsDrawingOriginInsideWallLayers, kept up to date (the panel asks every frame). */
	bool IsDrawingOriginInsideWallLayers() const { return bDrawingOriginInsideWallLayers; }

	// --- Keep area: only walls inside it are made (a title block, tables, a legend beside the plan cut away)
	/**
	 * Sets the keep area to the rectangle with these two opposite corners on the floor (world, cm), stored in the
	 * floorplan's own coordinates (FFloorplanSettings::KeepArea, FDxfSettings::KeepArea), so it stays on the same part of
	 * it when the scale or wall layers change. False, changing nothing (the keep area there was stays), without a
	 * floorplan, for corners closer than MinKeepAreaCm or in a line, or for an area wholly off the picture (a drawing: off
	 * its wall lines, where no wall could come from). Opening
	 * another picture or drawing starts without one. Generate again for the walls.
	 */
	bool SetKeepAreaFromWorld(const FVector& CornerA, const FVector& CornerB);

	/** Back to the whole floorplan. */
	void ClearKeepArea();

	bool HasKeepArea() const;

	/** The keep area's four corners on the floor (world, cm, at the picture's height), to draw it. False if there's none. */
	bool GetKeepAreaWorldCorners(TArray<FVector>& OutCorners) const;

	/** Two clicks closer than this (cm) aren't an area. */
	static constexpr double MinKeepAreaCm = 10.0;

	// --- Areas: the parts of the floorplan the user marked, top views (plans, each a floor) and side views (sections).
	// The import area is the main floor (it is the keep area: SiteImport::SanitizeImportAreas): the main picture on the
	// floor shows only it. A main floor that doesn't contain the drawing's origin moves the origin to the middle of its
	// box (walls move when generated again); one still round it keeps it, and changing layer roles never moves it. Chosen
	// in the panel on the whole floorplan (GetOverviewTexture)
	/** The floorplan's areas, in its own coordinates (a picture's fractions, a drawing's units). */
	const TArray<FImportArea>& GetAreas() const;

	/** Index into GetAreas of the main floor (a top view); INDEX_NONE if there's none. */
	int32 GetImportArea() const;

	/**
	 * Adds the area with these opposite corners (source coordinates), named "Plan 2", "Section 1", ... if Name is empty.
	 * The first top view becomes the import area. Returns its index, or INDEX_NONE, changing nothing, without a floorplan,
	 * for a box that isn't an area (or is wholly off a picture), or past SiteImport::MaxImportAreas.
	 */
	int32 AddArea(const FVector2D& CornerA, const FVector2D& CornerB, EImportAreaKind Kind, const FString& Name = FString());

	/** Replaces an area (box, name, kind). False, changing nothing, if there's no such area or its box isn't an area. */
	bool SetArea(int32 Index, const FImportArea& Area);

	/** Removes an area; removing the last one makes the whole floorplan count again. */
	void RemoveArea(int32 Index);

	/** Makes this area the main floor (nothing changes if it isn't a top view). */
	void SetImportArea(int32 Index);

	/**
	 * A top area's floor height (metres, its walking surface) and shift (metres along the floorplan's right and up: plans
	 * drawn side by side stacked). Clamped (SiteImport::SanitizeImportAreas). False, changing nothing, if there's no such area.
	 * Typing a height undoes the floor's link to a section level.
	 */
	bool SetFloorHeight(int32 Index, double Metres);
	bool SetFloorShift(int32 Index, const FVector2D& Metres);

	// --- Floors aligned by clicks (5c): a point clicked on one plan and the same point on another give the first its
	// shift, set once as if typed (SiteImport::GetAlignedShift)
	/**
	 * The plan's metres per floorplan unit along its right and up (SiteImport::GetDrawingMetresPerSourceUnit,
	 * GetPictureMetresPerSourceUnit); zero without a floorplan.
	 */
	FVector2D GetPlanMetresPerSourceUnit() const;

	/**
	 * A drawing's top area's lines and snap points (SiteImport::FindAlignmentGeometry); none for a picture or anything
	 * else. Kept per area until its box, the units or the drawing change (the mouse goes between two plans while aligning).
	 */
	const FFloorAlignmentGeometry& GetAlignmentGeometry(int32 TopAreaIndex) const;

	/** The point a click at Point (drawing units) on a top area aligns by (SiteImport::SnapToAlignmentPoint). False if none is within ToleranceUnits. */
	bool SnapToAlignmentPoint(int32 TopAreaIndex, const FVector2D& Point, double ToleranceUnits, FVector2D& OutPoint) const;

	/**
	 * Shifts a floor so PointOnFloor (floorplan units) lands where the reference floor's PointOnReference does. False,
	 * changing nothing, with OutMessage saying why: either isn't a top view, they're the same, a point isn't inside its
	 * floor's box, or the shift would be more than SiteImport::MaxFloorShiftMetres. OutMessage says what changed otherwise.
	 */
	bool AlignFloor(int32 FloorIndex, const FVector2D& PointOnFloor, int32 ReferenceFloorIndex, const FVector2D& PointOnReference, FString& OutMessage);

	/**
	 * How far (floorplan units) a top area's plan is drawn from where it lands on another's (SiteImport::
	 * GetShiftOffsetInSourceUnits); zero for anything else.
	 */
	FVector2D GetFloorOffsetOntoPlan(int32 FloorIndex, int32 ReferenceFloorIndex) const;

	// --- Section levels: floor heights picked on a drawing's side views (sections). A floor whose height is from a section
	// level takes it whenever the settings change (SiteImport::ApplySectionLevelHeights), so moving the datum or changing
	// the units moves it. Pictures have no lines to pick: their floors' heights are typed
	/**
	 * A drawing's side area's horizontal lines (SiteImport::FindSectionLines), to pick section levels on; none for anything
	 * else. Kept until the area's box or the drawing changes.
	 */
	TConstArrayView<FSectionLine> GetSectionLines(int32 SideAreaIndex) const;

	/** The height (drawing Y) a click at Point (drawing units) on a side area would pick (SiteImport::SnapToSectionLine). False if no line is within ToleranceUnits. */
	bool SnapToSectionLine(int32 SideAreaIndex, const FVector2D& Point, double ToleranceUnits, double& OutY) const;

	/**
	 * Adds a section level drawn at Y (drawing units) to a drawing's side area (SiteImport::AddSectionLevel: its first is
	 * its datum, at 0 m). Returns its index, or INDEX_NONE, changing nothing: not a drawing's side area, one within
	 * SiteImport::SameSectionLevelMetres there already, or SiteImport::MaxSectionLevels of them. Floors with no height then
	 * get their levels (LinkFloorsToShapeLevels): OutLinkedFloors, if given, gets their area indices.
	 */
	int32 AddSectionLevel(int32 SideAreaIndex, double Y, TArray<int32>* OutLinkedFloors = nullptr);

	/** Removes a side area's section level (SiteImport::RemoveSectionLevel: floors whose height it gave keep it, typed). */
	void RemoveSectionLevel(int32 SideAreaIndex, int32 LevelIndex);

	/** Makes a side area's section level its datum, Metres above 0 m: the others follow. False, changing nothing, if there's no such level. */
	bool SetSectionDatum(int32 SideAreaIndex, int32 LevelIndex, double Metres);

	/**
	 * Takes a top area's height from a side area's section level (SideAreaIndex INDEX_NONE: typed again, at the height it
	 * has). False, changing nothing, if TopAreaIndex isn't a top view or the level isn't a drawing's side view's.
	 */
	bool SetFloorHeightFromLevel(int32 TopAreaIndex, int32 SideAreaIndex, int32 LevelIndex);

	/** A side area's section level's height above 0 m, metres (SiteImport::GetSectionLevelHeight in the drawing's units). */
	double GetSectionLevelHeight(int32 SideAreaIndex, int32 LevelIndex) const;

	// --- Heights per Floors shape (6b-2): each side view is fitted to the plans (SiteImport::FitSectionDirection), and a
	// Floors shape whose ends meet a level's line gets that level's height as its slab's
	/**
	 * How a drawing's side area lies against the plans (not found for anything else). Kept until what the fit reads
	 * changes (GetSectionFitKey: not floors' heights or the datum) or the drawing does.
	 */
	FSectionFit GetSectionFit(int32 SideAreaIndex) const;

	/**
	 * Which way of the plans a side area runs along (Auto: found by itself). False, changing nothing, if it isn't a
	 * drawing's side area. Floors with no height then get their levels (LinkFloorsToShapeLevels): OutLinkedFloors, if
	 * given, gets their area indices.
	 */
	bool SetSectionDirection(int32 SideAreaIndex, ESectionDirection Direction, TArray<int32>* OutLinkedFloors = nullptr);

	/** Metres per drawing unit, at the units used now (0 for a picture). */
	double GetDrawingMetresPerUnit() const;

	/** Where a top area's floor is from where its plan is drawn (SiteImport::GetFloorOffsetMetres), in cm. Zero for anything else. */
	FVector GetFloorOffsetCm(int32 AreaIndex) const;

	/** Height (cm) of the main floor's picture on the floor, where floor clicks land. */
	double GetMainPictureZ() const;

	/** One floor as the panel and messages put it: "Concourse 6 m: 14 walls, 3 slabs (Floors layers)". */
	static FString DescribeFloor(const FSiteImportFloor& Floor);

	/** "1 slab", "3 slabs": a count with the word for it, as the panel and messages put it. */
	static FString CountOf(int32 Count, const TCHAR* One, const TCHAR* Many);

	/**
	 * What an object is placed as: a Barrier, a Pillar (a round pillar), a Box (a box, a square pillar), a Gantry (an
	 * accessible one when its passage is wide) or an Escalator (one lane when narrow)
	 */
	static ESiteImportObjectKind GetObjectKind(const FDxfObject& Object);

	/** The layout editor type of a kind: "Barrier", "Pillar", "Box", "Gantry", "Gantry (accessible)", "Escalator (2 lanes)", "Escalator (1 lane)" */
	static const TCHAR* GetObjectTypeName(ESiteImportObjectKind Kind);

	/** How many of the objects are of each kind */
	static FSiteImportObjectCounts CountObjectsByKind(TConstArrayView<FDxfObject> Objects);

	/** Removes every area: the whole floorplan is one floor again, all of it is shown on the floor, and a drawing is
	 * centred on its wall layers again. Removing the last area one by one does the same. */
	void ClearAreas();

	// --- Set up by itself (the panel's Simple view, its Set up for me), in SiteImportAutoSetUp.cpp
	/**
	 * Fills in a drawing's settings from what it holds, as a user would in steps 1 and 2: Read as metres if its units
	 * can only be wrong (ShouldSuggestMetres), every view SuggestAreas finds as an area (titles as names), the floors
	 * lined up over each other (LineUpFloors), each side view's floor levels (SiteImport::FindSectionFloorLevels), every
	 * floor given its level (LinkFloorsToShapeLevels), the lowest floor the main one at 0 m (its level the datum, and
	 * the floors lined up with it moved so it has no shift: RebaseFloorShifts), and the drawing's own (0, 0) when it's
	 * on the main floor (a drawing exported from a layout), else the main floor's walls centred. Replaces the areas and
	 * levels there were (not layer roles or filters). False, changing nothing, without a drawing.
	 */
	bool AutoSetUp();

	/**
	 * Lines a drawing's floors (top areas) up over each other by themselves, as Align floors would by hand: each floor onto
	 * one already lined up, starting from the import area (else the first floor), which keeps its shift. Structural-grid
	 * labels on both plans (SiteImport::FindGridLabels, FindShiftFromGridLabels) are tried for every floor and every
	 * floor lined up before escalators drawn on both (FindShiftFromOutlineCopies of the outlines BuildDrawingObjects
	 * makes) are tried for any. A floor is lined up when the votes settle on one place and its plan, so moved, overlaps
	 * the other's (stacked floors do: a match elsewhere is a coincidence). Its shift is set (SetFloorShift); floors
	 * nothing lines up keep theirs. GetSetUpFindings says how each was lined up while it and the floor it was lined up
	 * onto keep those shifts. Returns how many floors were lined up; OutMessage says which and how. Nothing for a picture
	 * or fewer than two floors.
	 */
	int32 LineUpFloors(FString* OutMessage = nullptr);

	/** AutoSetUp has run on this floorplan (since it was opened or loaded): its areas are what it found, even none */
	bool HasAutoSetUpRun() const { return AutoSetUpRevision == FloorplanRevision; }

	/**
	 * What the settings are now, in plain words, each with how sure it is and what fixes it (the Simple view's What I
	 * found): units, wall layers, the floors and their heights (one plan alone in a drawing to check), each side view's
	 * levels (to check when AutoSetUp took them from single lines and they're unchanged, the fit is uncertain, or no shape
	 * ties them to the other sections' heights), a floor with no height found, floors drawn beside the main one with no
	 * shift. Worked out from the settings on every call (a layout reopened, or settings changed by hand, too).
	 */
	TArray<FSiteImportFinding> GetSetUpFindings() const;

	/**
	 * Views the drawing seems to hold (SiteImport::FindDxfViews), for the panel to offer as areas; none for a picture. In
	 * metres when ShouldSuggestMetres (its units would make every line one view).
	 */
	TArray<FDxfViewGuess> SuggestAreas() const;

	/**
	 * True for a drawing smaller than MinDrawingSizeMetres in its units that would be MinDrawingSizeMetres to
	 * MaxPlanSizeMetres in metres: probably drawn in metres with a header saying mm. The panel offers Read as metres.
	 */
	bool ShouldSuggestMetres() const;

	// --- The whole floorplan as a picture in the panel, to choose areas on
	/** Null without a floorplan. A drawing: every layer (SiteImport::RasterizeDxfOverview); a picture: itself. */
	UTexture2D* GetOverviewTexture() const { return OverviewTexture; }

	/** A point in the floorplan's own coordinates as a fraction of the overview picture (0 - 1, X right, Y down), and back. */
	FVector2D SourceToOverview(const FVector2D& Source) const;
	FVector2D OverviewToSource(const FVector2D& Fraction) const;

	/** Longest side of the overview picture. */
	static constexpr int32 OverviewSize = 2048;

	// --- Preview: the walls Generate would place, built with the same code but placing nothing
	/**
	 * Builds the preview again when the floorplan or its settings changed at least PreviewDelaySeconds ago (now, if
	 * bNow). The panel calls it every frame while it's open; Generate places the previewed walls when it's up to date.
	 */
	void UpdatePreview(bool bNow = false);

	/**
	 * The floorplan or what its walls depend on changed since the preview was built (renaming an area or changing a
	 * side view without section levels doesn't count).
	 */
	bool IsPreviewPending() const { return bPreviewDirty; }

	/** Whether Generate would place walls, how many, and what it would say (why not, when it wouldn't). */
	bool IsPreviewOk() const { return bPreviewOk; }
	int32 GetPreviewWallCount() const { return Preview.Walls.Num(); }
	int32 GetPreviewSlabCount() const { return Preview.Slabs.Num(); }
	int32 GetPreviewObjectCount() const { return Preview.Objects.Num(); }

	/** "13 walls, 7 barriers, 13 pillars, 14 boxes, 12 gantries, 8 escalators and 6 slabs": what the preview would place (kinds with none left out) */
	FString GetPreviewCountsText() const;

	/** Most objects (barriers, boxes, pillars, gantries, escalators) all the floors may make together: more refuses the Generate. */
	static constexpr int32 MaxObjects = 10000;

	/** Most spawners and waypoints all the floors may make together (SiteImport::MaxLabelPointsPerFloor is one floor's): more refuses the Generate. */
	static constexpr int32 MaxLabelPoints = 5000;
	const FString& GetPreviewMessage() const { return PreviewMessage; }

	/** What each floor would get (empty when the preview isn't OK). */
	const TArray<FSiteImportFloor>& GetPreviewFloors() const { return Preview.Floors; }

	/** The previewed walls' outlines: four corners each, on their floors (world, cm, just above each floor). */
	const TArray<FVector>& GetPreviewCorners() const { return PreviewCorners; }

	/** The same corners as fractions of the overview picture (SourceToOverview, on the plan each floor is drawn on), to draw them in the panel. */
	const TArray<FVector2D>& GetPreviewOverviewCorners() const { return PreviewOverviewCorners; }

	/** The previewed slabs' outlines, as the walls' (world, cm, at their tops), and in the overview picture. */
	const TArray<FVector>& GetPreviewSlabCorners() const { return PreviewSlabCorners; }
	const TArray<FVector2D>& GetPreviewSlabOverviewCorners() const { return PreviewSlabOverviewCorners; }

	/**
	 * The previewed objects (barriers, boxes, pillars, gantries, escalators), and their outlines as the walls' (world, cm,
	 * just above their floors; an escalator's at its foot), and in the overview picture. A gantry's and an escalator's
	 * corners 0 and 3 are its back edge, 1 and 2 its front (the way through, the way up)
	 */
	const TArray<FDxfObject>& GetPreviewObjects() const { return Preview.Objects; }
	const TArray<FVector>& GetPreviewObjectCorners() const { return PreviewObjectCorners; }
	const TArray<FVector2D>& GetPreviewObjectOverviewCorners() const { return PreviewObjectOverviewCorners; }

	/** The preview's slabs at other heights than their floors', with those heights, to label in the picker */
	const TArray<FSiteImportPreviewLabel>& GetPreviewSlabLabels() const { return PreviewSlabLabels; }

	/** The preview's escalators whose direction is a guess, to label in the picker */
	const TArray<FSiteImportPreviewLabel>& GetPreviewObjectLabels() const { return PreviewObjectLabels; }

	/**
	 * The previewed spawners and waypoints (FDxfLabelPoint), and four corners each as the walls' (world, cm, just above where
	 * they stand), and in the overview picture: a spawner's spawn area, else a small square round the point
	 */
	const TArray<FDxfLabelPoint>& GetPreviewLabelPoints() const { return Preview.LabelPoints; }
	const TArray<FVector>& GetPreviewLabelPointCorners() const { return PreviewLabelPointCorners; }
	const TArray<FVector2D>& GetPreviewLabelPointOverviewCorners() const { return PreviewLabelPointOverviewCorners; }

	/** Side of the square the preview draws round a waypoint, or a spawner without a spawn area (metres) */
	static constexpr double PreviewLabelPointSquareMetres = 0.5;

	/** How long after the last change the preview waits: dragging a setting doesn't rebuild it every frame. */
	static constexpr double PreviewDelaySeconds = 0.3;

	/**
	 * A layout's saved picture or drawing that couldn't be read (damaged, too large): nothing is shown, but the file is
	 * remembered as the source, so saving the layout keeps it instead of dropping it. Opening another floorplan or
	 * ClearFloorplan forgets it.
	 */
	void KeepUnreadableFloorplan(const FString& Path);

	/** The automatic threshold for the loaded floorplan (what Generate uses when the settings' Threshold is negative). */
	uint8 GetAutomaticThreshold() const { return AutomaticThreshold; }

	/** What Generate uses. Saved with the layout. SetSettings clamps them (FFloorplanSettings::Sanitize) and resizes the picture to the scale. */
	const FFloorplanSettings& GetSettings() const { return Settings; }
	void SetSettings(const FFloorplanSettings& NewSettings);

	/**
	 * The loaded floorplan's size on the floor in metres: X along the world X axis (picture height), Y along Y (width). A
	 * picture's at the current scale; a drawing's picture with its margin.
	 */
	FVector2D GetPlanSizeMetres() const { return SiteImport::GetPlanSizeMetres(Floorplan, bIsDrawing ? DrawingMetresPerPixel : Settings.MetresPerPixel); }

	/** The direction the loaded plan's walls run in (SiteImport::FindWallAngle with the current threshold and invert), in degrees. */
	double DetectWallAngle() const;

	// --- The picture on the floor
	/** Shows or hides the picture (it's kept either way). */
	void SetShowPicture(bool bShow);
	bool IsShowingPicture() const { return bShowPicture; }

	/** 0 invisible .. 1 opaque. */
	void SetPictureOpacity(float Opacity);
	float GetPictureOpacity() const { return PictureOpacity; }

	/** Opacity of a newly opened picture. */
	static constexpr float DefaultPictureOpacity = 0.5f;

	/** The actor showing the picture (hidden while IsShowingPicture is false), or null when there's no picture. */
	AFloorplanUnderlay* GetUnderlay() const { return Underlay; }

	/**
	 * The pictures of the floors other than the main one, at their heights and shifts (a drawing's: each its own area's;
	 * a picture's: the part in its area), in area order. Empty with fewer than two floors.
	 */
	TArray<AFloorplanUnderlay*> GetFloorUnderlays() const;

	// --- Measuring the scale on the picture
	/** How many of the picture's pixels lie between two points on the floor (their distance on X and Y), at the current scale. */
	double GetPixelsBetween(const FVector& From, const FVector& To) const;

	/** Sets the scale so that Pixels pixels are Metres long. False, changing nothing, if either isn't positive or the result is out of range. */
	bool SetScaleFromMeasurement(double Pixels, double Metres);

	/** Smallest and largest metres per pixel the panel and SetScaleFromMeasurement accept. */
	static constexpr double MinMetresPerPixel = 0.0005;
	static constexpr double MaxMetresPerPixel = 10.0;

	// --- Walls
	/**
	 * Makes walls from the loaded floorplan (picture or drawing) and places them, replacing the generated walls still in
	 * the layout: one undo step either way. Every top area is a floor: its walls at its height and shift, and under it slabs
	 * (Floor objects) from its Floors-layer shapes (at 0 m too), or, a floor not at 0 m without them, one under its walls. Refuses, changing nothing, if
	 * there's no floorplan, a floor gives no wall, a plan is over MaxPlanSizeMetres, or it would make more than MaxWalls
	 * walls in all. OutMessage describes the result for the UI.
	 */
	bool Generate(FString& OutMessage);

	/** Deletes the generated walls and slabs still in the layout (one undo step). Returns how many. */
	int32 ClearGenerated();

	/**
	 * The generated walls in the layout now: the layout objects flagged FLayoutObjectState::FromFloorplanTag. Generate and
	 * loading a layout that saved them as such set it; undo, redo and replay seeks, which re-make walls as new actors, keep it
	 * (it's in FLayoutObjectState); a paste doesn't.
	 */
	TArray<AActor*> GetGeneratedActors() const;

	/** GetGeneratedActors().Num() without building the array, for the panel's button every frame. */
	int32 GetGeneratedCount() const;

	/** The generated spawners in the layout, for the panel's Next steps. */
	TArray<ASpawnerWaypoint*> GetGeneratedSpawners() const;

	/** Whether a spawner has a step walking to a waypoint: without one it spawns nothing. */
	static bool HasWalkStep(const ASpawnerWaypoint& Spawner);

	// --- Limits
	/** More walls than this and Generate refuses: the settings are probably wrong (scale, threshold) and it would freeze. */
	static constexpr int32 MaxWalls = 10000;

	/** More than this and Generate still places them, but warns: navmesh rebuilds and saving get slow. */
	static constexpr int32 WarnWalls = 2000;

	/**
	 * A plan longer than this on a side is refused: the scale is wrong. The runtime navmesh only ever grows, so one plan
	 * kilometres wide would make every navmesh rebuild slow for the rest of the session.
	 */
	static constexpr double MaxPlanSizeMetres = 2000.0;

	/** A drawing whose wall layers are smaller than this is refused: its units are wrong (metres read as mm). */
	static constexpr double MinDrawingSizeMetres = 2.0;

	/**
	 * The empty level's floor is this big (/Game/CrowdCrush/EmptyStationOpenWorldNoPartition, 300 x 300 m: update this if it
	 * changes); a larger plan is placed, with a warning that it goes past it.
	 */
	static constexpr double FloorSizeMetres = 300.0;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	ULayoutEditorSystem* GetLayout() const;
	ULayoutUndoRedoSystem* GetUndoRedo() const;

	// Tells undo the layout has changed (for the unsaved-changes prompts)
	void MarkLayoutChanged() const;

	/** Puts the current picture on the floor (spawning the actor if needed, uploading the picture), or removes the actor if there's no picture. */
	void RebuildUnderlay();

	/** Makes the picture on the floor match the scale, opacity, shown, and the floors' places. Cheap when nothing changed. */
	void UpdateUnderlay();

	/** Draws the pictures of the floors other than the main one again (their areas or the drawing settings changed), or removes them */
	void RebuildFloorUnderlays();

	/** What those pictures are drawn from now; no areas when there are fewer than two floors */
	FFloorUnderlaysKey GetFloorUnderlaysKey() const;

	/** A point on the floor (world, cm) in the floorplan's own coordinates without any floor's shift: as WorldToSource for an unshifted main floor */
	FVector2D WorldToSourceUnshifted(const FVector& World) const;

	/** Draws the drawing's lines into Floorplan (SiteImport::RasterizeDxf), measures its plan size, and puts it on the floor. */
	void RasterizeDrawing();

	/**
	 * A point on the floor (world, cm) in the floorplan's own coordinates, and back: a picture's fractions (X right, Y
	 * down) at the current scale, a drawing's units about its origin. SourceToWorld gives the picture's height as Z
	 */
	FVector2D WorldToSource(const FVector& World) const;
	FVector SourceToWorld(const FVector2D& Source) const;

	/** The keep area of the floorplan there is (the picture's or the drawing's settings), and setting it: sanitised on a
	 * copy first, so false, changing nothing, if it isn't an area on the floorplan. An invalid box clears it */
	const FBox2D& GetKeepArea() const;
	bool SetKeepArea(const FBox2D& Area);

	/**
	 * Changes the areas of the floorplan there is, on a copy of its settings handed back sanitised. The one place for
	 * what follows: no areas left clears the keep area (and centres a drawing on its wall layers again); a drawing's
	 * import area away from its origin moves the origin to the middle of its box
	 */
	void EditAreas(TFunctionRef<void(TArray<FImportArea>& Areas, int32& ImportArea)> Edit);

	/** Whether Edit, applied to a sanitised copy of the settings, keeps every area it leaves (none dropped as not an area) */
	bool KeepsEveryArea(TFunctionRef<void(TArray<FImportArea>& Areas, int32& ImportArea)> Edit) const;

	/** Builds every floor's walls, slabs and objects of the floorplan there is (as Generate would). False, with OutMessage, if they can't or shouldn't be placed */
	bool BuildFloors(FString& OutMessage, FSiteImportBuild& Out) const;

	/**
	 * One floor (an area index; INDEX_NONE: the whole floorplan) built as the import area of a copy of the settings, its
	 * walls, slabs and objects (in OutFloorBuild) moved to where the floor is. A drawing's floor with objects but no wall
	 * lines builds too. False, with OutFloorMessage, if it can't be placed
	 */
	bool BuildFloor(int32 AreaIndex, const FShapeLevelMatches& ShapeLevelMatches, FSiteImportBuild& OutFloorBuild, FSiteImportFloor& OutFloor,
		FString& OutFloorMessage) const;

	/**
	 * A drawing's floor's slabs from its Floors-layer shapes (each at its shape's level in a section, else the floor's
	 * height), into OutFloorBuild's Slabs and SlabAtOtherHeightFlags; OutSlabRises: each one's top above the floor's
	 * height. False, with OutFloorMessage, if there are too many
	 */
	bool BuildDrawingSlabs(int32 AreaIndex, const FDxfSettings& FloorSettings, const FShapeLevelMatches& ShapeLevelMatches, FSiteImportBuild& OutFloorBuild,
		FSiteImportFloor& OutFloor, TArray<double>& OutSlabRises, FString& OutFloorMessage) const;

	/**
	 * A drawing's floor's barriers, boxes and pillars (SiteImport::BuildObjectsFromDxf; pillars up to the floor above,
	 * boxes and pillars on the floor SiteImport::FindFloorAt gives), into OutFloorBuild.Objects. False, with
	 * OutFloorMessage, if they can't be built
	 */
	bool BuildDrawingObjects(int32 AreaIndex, const FDxfSettings& FloorSettings, FSiteImportBuild& OutFloorBuild, FSiteImportFloor& OutFloor,
		FString& OutFloorMessage) const;

	/** The drawing settings a floor is built with: the import area there (INDEX_NONE: the settings as they are) */
	FDxfSettings MakeFloorDrawingSettings(int32 AreaIndex) const;

	/**
	 * A drawing's spawners and waypoints (SiteImport::BuildLabelPointsFromDxf, per floor, never the texts in
	 * Out.DirectionTextIndices) into Out.LabelPoints, each moved to its floor and standing on what's under it
	 * (SiteImport::GetStandingHeight); counted in Out.Floors. Called once every floor's slabs and objects are in Out. False,
	 * with OutMessage, if there are too many
	 */
	bool BuildDrawingLabelPoints(FSiteImportBuild& Out, FString& OutMessage) const;

	/** The levels each Floors shape meets, under every side area's fit (SiteImport::MatchShapesToLevels); none for a picture */
	FShapeLevelMatches MatchShapesToLevels() const;

	/**
	 * Gives every floor with no height yet (not from a level, within SiteImport::MinSlabFloorHeightMetres of 0 m: on the
	 * level's floor) the level its largest Floors shape meets (SiteImport::FindLargestShapeLevel), as if chosen in its
	 * Height; never a level another floor has (linked, or at its height). Called when a level is picked or a side area's
	 * direction changes: a typed height other than 0 m is never replaced. Returns the floors linked (area indices)
	 */
	TArray<int32> LinkFloorsToShapeLevels();

	/** The section lines inside a box of the drawing (SiteImport::FindSectionLines), kept for the last box asked for */
	TConstArrayView<FSectionLine> GetSectionLinesInBox(const FBox2D& Box) const;

	/** The floorplan or its settings changed: the preview is out of date */
	void MarkPreviewDirty();

	/** Makes the overview picture of the floorplan there is (none without one) */
	void RebuildOverview();

	/** What PlaceGenerated placed of each kind (fewer than built: the layout has no such type, or it couldn't be spawned). */
	struct FPlacedCounts {
		int32 Walls = 0;
		int32 Slabs = 0;
		FSiteImportObjectCounts Objects;
		int32 Spawners = 0;
		int32 Waypoints = 0;
		/** Generated objects taken away first */
		int32 Removed = 0;
		/** Spawners and waypoints given back the settings of the generated one of that name they replaced (steps, sets, ...) */
		int32 KeptSettings = 0;
		/** Spawners placed with no step walking to a waypoint: they spawn nothing until given steps */
		int32 SpawnersWithoutSteps = 0;
		/**
		 * Generated spawners with steps and waypoints in sets that no label point of their kind and name replaced (its
		 * label gone or renamed, unnamed, or a second of one name): what users gave them is gone (Ctrl+Z brings it back)
		 */
		int32 SettingsLost = 0;
		/** "ExitDD (now waypointbp_C_3)": label points whose name another object of their kind already had */
		TArray<FString> Renamed;
	};

	/** The settings of the generated spawners and waypoints in the layout now, by registered name, to give back (PlaceLabelPoints) */
	struct FKeptLabelPointStates;
	FKeptLabelPointStates GetGeneratedLabelPointStates() const;

	/**
	 * Places Built's spawners and waypoints (PlaceGenerated): named before they begin play, as loading does, each given the
	 * state Kept has of its kind and name (taken out of Kept) and then the drawing's spawn area; added to Placed and Counts
	 */
	void PlaceLabelPoints(const FSiteImportBuild& Built, FKeptLabelPointStates& Kept, TArray<AActor*>& Placed, FPlacedCounts& Counts);

	/**
	 * Replaces the generated walls, slabs, objects, spawners and waypoints with Built's in one undo step (checks done:
	 * there are walls, no more than MaxWalls). Slabs need a Floor type, objects their kind's type (GetObjectTypeName).
	 * Gantries and escalators are their actors, at their sizes (their scale) and an escalator running down already when it
	 * begins play. A spawner or waypoint gets its name before it begins play, and the settings (steps, personality, batch,
	 * delay, sets, arrival area) of the generated one of its kind and name it replaces; its place and spawn area are the
	 * drawing's. A generated one with no label point of its kind and name this time (unnamed, renamed for a taken name, a
	 * second of one name, its label gone) loses them: counted in SettingsLost.
	 */
	FPlacedCounts PlaceGenerated(const FSiteImportBuild& Built, int32 WallType, const FVector& WallDefaultSize);

	FGrayImage Floorplan;
	FString FloorplanName;
	FString SourceFile;
	uint8 AutomaticThreshold = 0;
	FFloorplanSettings Settings;

	bool bIsDrawing = false;
	FDxfDrawing Drawing;
	FDxfSettings DrawingSettings;

	/** Scale of the drawing's picture on the floor (RasterizeDxf) */
	double DrawingMetresPerPixel = 0.0;

	/** GetDrawingPlanSizeMetres: measured over every line when the drawing or its wall layers or units change, not every frame */
	FVector2D DrawingPlanSize = FVector2D::ZeroVector;

	/** GetDrawingReachMetres and IsDrawingOriginInsideWallLayers, measured with DrawingPlanSize */
	double DrawingReach = 0.0;
	bool bDrawingOriginInsideWallLayers = false;

	/** The overview picture (GetOverviewTexture) and what it covers: a drawing's units; a picture's (0, 0) - (1, 1) */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> OverviewTexture;
	FBox2D OverviewBox = FBox2D(ForceInit);

	/** The preview (UpdatePreview): the walls, whether they'd be placed, Generate's message, their outlines */
	FSiteImportBuild Preview;
	bool bPreviewOk = false;
	bool bPreviewDirty = false;
	double LastChangeSeconds = 0.0;
	FString PreviewMessage;
	TArray<FVector> PreviewCorners;
	TArray<FVector2D> PreviewOverviewCorners;
	TArray<FVector> PreviewSlabCorners;
	TArray<FVector2D> PreviewSlabOverviewCorners;
	TArray<FSiteImportPreviewLabel> PreviewSlabLabels;
	TArray<FSiteImportPreviewLabel> PreviewObjectLabels;
	TArray<FVector> PreviewObjectCorners;
	TArray<FVector2D> PreviewObjectOverviewCorners;
	TArray<FVector> PreviewLabelPointCorners;
	TArray<FVector2D> PreviewLabelPointOverviewCorners;

	/** GetFloorplanRevision */
	int32 FloorplanRevision = 0;

	/**
	 * The levels AutoSetUp took from single lines (no slab drawn as two lines met a floor: a wall's top may be among
	 * them): the side view's box and the levels' Ys, lowest first. GetSetUpFindings flags a side view only while its box
	 * and levels are still these, so levels changed by hand, or areas removed before it, don't keep (or move) the doubt.
	 * Not saved (a reopened layout's levels count as checked). AutoSetUpRevision: the floorplan revision AutoSetUp last
	 * ran for (HasAutoSetUpRun); the guesses are for it only
	 */
	struct FSingleLineLevelGuess {
		FBox2D SideAreaBox = FBox2D(ForceInit);
		TArray<double> Ys;
	};
	TArray<FSingleLineLevelGuess> SingleLineLevelGuesses;
	int32 AutoSetUpRevision = INDEX_NONE;

	/** How a floor was lined up over another by itself (LineUpFloors) */
	enum class EFloorLineUpMethod : uint8 {
		/** Structural-grid labels (A, 1) drawn on both plans (SiteImport::FindShiftFromGridLabels) */
		GridLabels,
		/** Escalators drawn on both plans, the same flight (SiteImport::FindShiftFromOutlineCopies) */
		EscalatorCopies,
	};

	/**
	 * The floors LineUpFloors lined up: the floor's box and the shift it was given, how and by how many labels or
	 * escalators, and the box and shift of the floor it was lined up onto. GetSetUpFindings describes a floor so only
	 * while both still have those boxes and shifts (a shift typed or aligned by hand is the user's) and
	 * AutoFloorShiftsRevision is the floorplan's. Not saved (a reopened layout's shifts are as set up)
	 */
	struct FAutoFloorShift {
		FBox2D FloorBox = FBox2D(ForceInit);
		FVector2D Shift = FVector2D::ZeroVector;
		EFloorLineUpMethod Method = EFloorLineUpMethod::GridLabels;
		int32 NumAgreeingGroups = 0;
		FBox2D ReferenceBox = FBox2D(ForceInit);
		FVector2D ReferenceShift = FVector2D::ZeroVector;
	};
	TArray<FAutoFloorShift> AutoFloorShifts;
	int32 AutoFloorShiftsRevision = INDEX_NONE;

	/** The line-up LineUpFloors gave a floor, while it still holds (AutoFloorShifts): its index there, INDEX_NONE if none */
	int32 FindAutoFloorShiftIndex(const FImportArea& Floor) const;

	/** The same, the line-up itself; null if none */
	const FAutoFloorShift* FindAutoFloorShift(const FImportArea& Floor) const;

	/** A drawing floor's escalators' outlines as the build makes them (BuildDrawingObjects), before the floor is moved; none if they can't be built */
	TArray<FWallBox> GetEscalatorOutlines(int32 AreaIndex) const;

	/**
	 * Moves the main floor (MainFloorIndex) and the floors lined up with it (LineUpFloors: its reference and every floor
	 * with a line-up) by the same amount, so the main one has no shift: they stay over each other, and the main floor
	 * stays where the origin puts it. Floors nothing lined up keep their shift (still to be set). The line-ups move with
	 * them, and those from the main floor to its reference are reversed (each floor on the way then lined up onto the
	 * next, towards the main one). Nothing moves if the main floor isn't lined up with the others or a shift would
	 * pass SiteImport::MaxFloorShiftMetres. Section levels' fits find their own offset, so they hold
	 */
	void RebaseFloorShifts(int32 MainFloorIndex);

	/** Whether a side area's levels are still single-line ones AutoSetUp guessed (SingleLineLevelGuesses) */
	bool IsSingleLineLevelGuess(const FImportArea& SideArea) const;

	/**
	 * Gives every side view but the main floor's (MainSideAreaIndex) the datum that puts its levels on the main one's: a
	 * Floors shape meeting a level of both (SiteImport::MatchShapesToLevels) gets the main one's height. Each section's
	 * own datum is otherwise its lowest level at 0 m, which needn't be the main floor's. One no shape meets with the main
	 * one keeps its own (FindUnalignedSections then says so)
	 */
	void AlignSectionDatums(int32 MainSideAreaIndex);

	/**
	 * The side views (indices) with levels not tied, directly or through other sections, to the main floor's section (or
	 * the first with levels): tied by a Floors shape meeting a level of each at the same height. Their heights may be
	 * from another zero. None with fewer than two such side views. Kept (UnalignedSections) until the settings or the
	 * drawing change: the Simple view asks every frame
	 */
	TArray<int32> FindUnalignedSections() const;
	mutable TArray<int32> UnalignedSections;
	mutable FDxfSettings UnalignedSectionsKey;
	mutable int32 UnalignedSectionsRevision = INDEX_NONE;

	/** GetSectionFit's fits (by area index; unset: not worked out yet), and the fit key (GetSectionFitKey) and floorplan revision they're for */
	mutable TArray<TOptional<FSectionFit>> SectionFits;
	mutable FDxfSettings SectionFitsKey;
	mutable int32 SectionFitsRevision = INDEX_NONE;

	/** GetSectionLinesInBox's lines, and the box and floorplan revision they're for */
	mutable TArray<FSectionLine> SectionLines;
	mutable FBox2D SectionLinesBox = FBox2D(ForceInit);
	mutable int32 SectionLinesRevision = INDEX_NONE;

	/**
	 * GetAlignmentGeometry's geometry by area index (areas are at most SiteImport::MaxImportAreas: never reallocated, so a
	 * reference it returns stays good); cleared with the floorplan (ResetAlignmentGeometryCaches)
	 */
	mutable TStaticArray<FAlignmentGeometryCache, SiteImport::MaxImportAreas> AlignmentGeometryCaches;

	/** Forgets every floor's alignment geometry: the floorplan was replaced or removed */
	void ResetAlignmentGeometryCaches();

	bool bShowPicture = true;
	float PictureOpacity = DefaultPictureOpacity;

	UPROPERTY(Transient)
	TObjectPtr<AFloorplanUnderlay> Underlay;

	/**
	 * GetFloorUnderlays (a UPROPERTY, so they aren't collected), and for each the index of the area it shows and where its
	 * picture's centre is (world, cm, before its floor's shift); what they were drawn from
	 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<AFloorplanUnderlay>> FloorUnderlays;
	TArray<int32> FloorUnderlayAreaIndices;
	TArray<FVector2D> FloorUnderlayCentresCm;
	FFloorUnderlaysKey FloorUnderlaysKey;
};
