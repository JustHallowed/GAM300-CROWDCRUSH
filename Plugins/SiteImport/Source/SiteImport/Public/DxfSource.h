#pragma once

#include "CoreMinimal.h"
#include "FloorplanImage.h"
#include "DxfSource.generated.h"

/** One straight line of a drawing: model space, drawing units, block transforms applied. Curves are already chords. */
struct SITEIMPORT_API FDxfSegment {
	FVector2D A = FVector2D::ZeroVector;
	FVector2D B = FVector2D::ZeroVector;

	/** Index into FDxfDrawing::Layers */
	int32 Layer = 0;

	/**
	 * Length of the whole shape it's part of, in drawing units: the polyline's (a round column's outline, a curve's), or
	 * its own for a LINE. A short piece of a long shape isn't hatching, so BuildWallsFromDxf keeps it.
	 */
	double ShapeLength = 0.0;

	/**
	 * Index into FDxfDrawing::Blocks: the block inserted in model space it was drawn by, also for lines of blocks nested in
	 * it (a door made of a frame and a leaf block is one door; but a whole plan inserted as one block is one block, and
	 * the doors inside it can't be told apart). INDEX_NONE for a line drawn in model space itself
	 */
	int32 Block = INDEX_NONE;
};

/** A layer of a drawing that has lines, model-space inserts or texts (a labels layer may have only texts). */
struct SITEIMPORT_API FDxfLayer {
	FString Name;
	int32 NumSegments = 0;

	/** Closed outlines on it (FDxfDrawing::Shapes) */
	int32 NumShapes = 0;

	/** Blocks inserted in model space on it (FDxfDrawing::Inserts): columns, gantries, ... */
	int32 NumInserts = 0;

	/** Texts in model space on it (FDxfDrawing::Texts kept): labels, titles */
	int32 NumTexts = 0;
};

/**
 * A closed polyline of a drawing (a rectangle, a floor's outline): its corners in model space, drawing units, block
 * transforms applied, curves as chords, without the first corner repeated at the end. Its lines are in Segments too.
 */
struct SITEIMPORT_API FDxfShape {
	TArray<FVector2D> Points;

	/** Index into FDxfDrawing::Layers */
	int32 Layer = 0;

	/** Index into FDxfDrawing::Blocks, as FDxfSegment::Block */
	int32 Block = INDEX_NONE;

	/** Index into FDxfDrawing::Inserts of the model-space insert that drew it, INDEX_NONE for one drawn in model space itself */
	int32 Insert = INDEX_NONE;
};

/**
 * One block inserted in model space (each cell of an array its own): a column, a gantry, a door. Where it lies, as the
 * box round the lines it drew (blocks nested in it too) along its own turned axes, in drawing units.
 */
struct SITEIMPORT_API FDxfInsert {
	/** Index into FDxfDrawing::Blocks */
	int32 Block = INDEX_NONE;

	/** Index into FDxfDrawing::Layers: the INSERT's own layer (its lines on layer 0 take it too) */
	int32 Layer = 0;

	/** The middle of that box, and its size along the block's turned X axis and across it */
	FVector2D Centre = FVector2D::ZeroVector;
	FVector2D Size = FVector2D::ZeroVector;

	/** Which way the block's X axis points in the drawing, counter-clockwise from the drawing's +X (mirroring included) */
	double RotationDegrees = 0.0;

	/**
	 * Index into FDxfDrawing::Layers of the layer most of its lines are on (its own, Layer, for lines on layer 0): a column
	 * block drawn on S-COLS but inserted on layer 0 is a column by that layer
	 */
	int32 LineLayer = 0;

	/**
	 * Mirrored (flipped by a negative scale): its block's Y axis points along RotationDegrees - 90, not + 90 (a
	 * gantry block's way through may be its Y axis)
	 */
	bool bMirrored = false;
};

/** A block inserted in model space (a door, a window, furniture, ...): how often, and the lines it drew in all. */
struct SITEIMPORT_API FDxfBlock {
	FString Name;
	int32 NumInserts = 0;
	int32 NumSegments = 0;
};

/** A TEXT or MTEXT in model space (not inside blocks): a view's title ("SECTION A-A'"), a label. Never made into walls. */
struct SITEIMPORT_API FDxfText {
	/** Insertion point, drawing units */
	FVector2D Position = FVector2D::ZeroVector;

	/** Text height, drawing units (0 if not given) */
	double Height = 0.0;

	/** The text, MTEXT formatting codes removed */
	FString Text;

	/** Its layer's name (FDxfDrawing::Layers has it too, with its texts counted) */
	FString Layer;

	/** Which way it reads, counter-clockwise from the drawing's +X, degrees: for 6d's labels */
	double RotationDegrees = 0.0;
};

/** What a DXF file holds that walls can be made from: its lines by layer and block, and its units. */
struct SITEIMPORT_API FDxfDrawing {
	/** Layers with lines, model-space inserts or texts, in the order first met (layers with texts only last) */
	TArray<FDxfLayer> Layers;

	/** Blocks inserted in model space that drew at least one line, in the order first met */
	TArray<FDxfBlock> Blocks;

	TArray<FDxfSegment> Segments;

	/** Closed polylines and circles, at most SiteImport::MaxDxfShapes (more give no slab; their lines are kept) */
	TArray<FDxfShape> Shapes;

	/** Model-space inserts that drew at least one line, at most SiteImport::MaxDxfInserts (more give no object; their lines are kept) */
	TArray<FDxfInsert> Inserts;

	/** Texts in model space, at most SiteImport::MaxDxfTexts (titles for SiteImport::FindDxfViews, labels for SiteImport::BuildLabelPointsFromDxf) */
	TArray<FDxfText> Texts;

	/**
	 * The visible attributes (ATTRIB) of model-space inserts, at most SiteImport::MaxDxfTexts, apart from Texts so titles,
	 * labels and layers' text counts don't see them: a grid bubble drawn as a block with its letter an attribute
	 * (SiteImport::FindGridLabels). Their layers aren't listed for them
	 */
	TArray<FDxfText> Attributes;

	/** The header's $INSUNITS (0 unitless, 4 mm, 5 cm, 6 m, 1 inch, 2 foot, ...); 0 if it has none */
	int32 FileUnits = 0;

	/** Entities that aren't made into lines (text, dimensions, hatching, arcs and circles, ...) and lines with unreadable numbers */
	int32 EntitiesSkipped = 0;

	bool IsEmpty() const { return Segments.IsEmpty(); }
};

/**
 * One layer or one block of a drawing, to show where it is (SiteImport::FindHighlightParts: what it drew and where).
 * Layer and Block index FDxfDrawing::Layers and Blocks; one of them is set, or neither.
 */
struct SITEIMPORT_API FDxfHighlight {
	int32 Layer = INDEX_NONE;
	int32 Block = INDEX_NONE;

	static FDxfHighlight OfLayer(int32 LayerIndex) { FDxfHighlight Highlight; Highlight.Layer = LayerIndex; return Highlight; }
	static FDxfHighlight OfBlock(int32 BlockIndex) { FDxfHighlight Highlight; Highlight.Block = BlockIndex; return Highlight; }

	bool IsSet() const { return Layer != INDEX_NONE || Block != INDEX_NONE; }

	/**
	 * A line on the layer (the one it ended up on: a block's layer-0 lines are on its insert's), or drawn by the block
	 * (nested blocks too). A layer's inserts drawn on other layers are matched by the FDxfInsert overload
	 */
	bool Matches(const FDxfSegment& Segment) const {
		return Layer != INDEX_NONE ? Segment.Layer == Layer : Block != INDEX_NONE && Segment.Block == Block;
	}

	/** An insert placed on the layer (whatever layers its lines are on: the inserts object roles use), or of the block */
	bool Matches(const FDxfInsert& Insert) const {
		return Layer != INDEX_NONE ? Insert.Layer == Layer : Block != INDEX_NONE && Insert.Block == Block;
	}

	bool operator==(const FDxfHighlight& Other) const = default;
};

/** What a highlighted layer or block holds (SiteImport::FindHighlightParts), worked out once to be drawn often. */
struct SITEIMPORT_API FDxfHighlightParts {
	/** Indices into FDxfDrawing::Segments of its lines (FDxfHighlight::Matches) */
	TArray<int32> SegmentIndices;

	/** Its inserts' turned boxes (FDxfInsert's Centre, Size, way), four corners each, drawing units */
	TArray<FVector2D> InsertCorners;

	/** Indices into FDxfDrawing::Texts of a layer's texts (none for a block: texts inside blocks aren't kept) */
	TArray<int32> TextIndices;

	/** The box round all of them; invalid when it has none */
	FBox2D Bounds = FBox2D(ForceInit);
};

/** What a drawing's layer becomes. Saved by name: add new roles at the end, to SiteImport::AllLayerRoles, and raise the layout version. */
UENUM()
enum class EDxfLayerRole : uint8 {
	/** Left out */
	Ignore,
	/** Its lines become walls */
	Walls,
	/** Its closed shapes become the slabs (Floor objects) under the floors, at 0 m too */
	Floors,
	/** Its lines become Barriers (railings, partitions, screen doors): made as walls are, FDxfSettings::BarrierHeight high */
	Barriers,
	/** Its closed shapes and inserts become Boxes (equipment, kiosks), FDxfSettings::BoxHeight high */
	Boxes,
	/** Its inserts and closed shapes become Pillars (round) or Boxes (square), up to the floor above */
	Pillars,
	/** Its inserts (a gantry block: two cabinets) become Gantries, accessible ones when their passage is wide */
	Gantries,
	/** Its rectangles and inserts (an escalator's outline with its landings) become Escalators, between the floors at their ends */
	Escalators,
	/** Its texts become Spawners (SPAWN <name>, the rectangle beside it their spawn area) and Waypoints (any other text, on its mark) */
	Labels,
	/** Its rectangles (a flight's outline) become stairs: a sloping slab between the floors or landings at their ends */
	Stairs,
};

namespace SiteImport {
	/**
	 * Every role, in the order the panel offers them. Sanitize turns any other value in memory into Ignore; a layout file
	 * with a role name a build doesn't know can't be read at all (the JSON reader refuses it), so a new role needs the
	 * layout version raised (FLayoutSaveFile::Version 14 for Barriers, Boxes, Pillars; 15 for Gantries, Escalators; 16 for Labels; 17 for Stairs).
	 */
	inline constexpr EDxfLayerRole AllLayerRoles[] = { EDxfLayerRole::Walls, EDxfLayerRole::Floors, EDxfLayerRole::Barriers, EDxfLayerRole::Boxes,
		EDxfLayerRole::Pillars, EDxfLayerRole::Gantries, EDxfLayerRole::Escalators, EDxfLayerRole::Stairs, EDxfLayerRole::Labels, EDxfLayerRole::Ignore };
}

/** A layer's role (FDxfSettings::LayerRoles). */
USTRUCT()
struct SITEIMPORT_API FDxfLayerRole {
	GENERATED_BODY()

	UPROPERTY()
	FString Layer;

	UPROPERTY()
	EDxfLayerRole Role = EDxfLayerRole::Ignore;

	bool operator==(const FDxfLayerRole& Other) const = default;
};

/**
 * How a DXF drawing is turned into walls. Lengths are in metres. Saved with the layout (FLayoutSaveFloorplan) as it is;
 * the conversion uses a Sanitize()d copy.
 */
USTRUCT()
struct SITEIMPORT_API FDxfSettings {
	GENERATED_BODY()

	/**
	 * Layers whose lines are walls (e.g. A-WALL). Case doesn't matter, as in CAD. With bHasLayerRoles, made by Sanitize
	 * from the layers whose role is Walls (and saved too, so an older build still finds its walls); set straight instead
	 * (code from before roles), Sanitize gives its layers the Walls role and the other Walls layers Ignore
	 */
	UPROPERTY()
	TArray<FString> WallLayers;

	/** What each layer becomes (SiteImport::GetLayerRole): a layer not listed is ignored. Used only with bHasLayerRoles */
	UPROPERTY()
	TArray<FDxfLayerRole> LayerRoles;

	/**
	 * LayerRoles are set (SiteImport::InitLayerRoles, SetLayerRole). False in a layout saved before layers had roles (and
	 * in settings made in code with WallLayers only): WallLayers say which layers are walls, and no layer is a Floors layer
	 */
	UPROPERTY()
	bool bHasLayerRoles = false;

	/** Blocks (FDxfBlock::Name) whose lines are never walls, even on a wall layer: doors, furniture. Case ignored */
	UPROPERTY()
	TArray<FString> ExcludedBlocks;

	/** Only walls inside this box (drawing units) are made: a title block, tables, a legend beside the plan cut away. Not valid: everywhere */
	UPROPERTY()
	FBox2D KeepArea = FBox2D(ForceInit);

	/**
	 * Areas the user marked on the drawing (drawing units): its plans (top views, each a floor) and sections (side views),
	 * often side by side. With areas, KeepArea is the import area's box (SiteImport::SanitizeImportAreas): the main floor's
	 * picture on the floor shows only it
	 */
	UPROPERTY()
	TArray<FImportArea> Areas;

	/**
	 * Index into Areas of the main floor (a top view): it fixes the origin when chosen, has the main picture on the floor
	 * and takes the floor clicks. BuildWalls sets it on a copy of the settings to build each floor in turn. INDEX_NONE if
	 * there's no top view
	 */
	UPROPERTY()
	int32 ImportArea = INDEX_NONE;

	/** The drawing's units as an $INSUNITS code (SiteImport::GetSupportedUnits). Negative: the file's own (none given: mm) */
	UPROPERTY()
	int32 Units = -1;

	/**
	 * The drawing point (drawing units) placed at the world origin, so the walls and the drawing on the floor stay put when
	 * the wall layers change. Set once when a drawing is opened (SiteImport::GetDxfPlanBounds' centre); bHasOrigin false: that centre
	 */
	UPROPERTY()
	FVector2D Origin = FVector2D::ZeroVector;

	UPROPERTY()
	bool bHasOrigin = false;

	/**
	 * The drawing's own (0, 0) is the world origin, and stays so (choosing areas doesn't move it). For a drawing whose
	 * (0, 0) means something nearby: exported from a layout, or a CAD plan with its (0, 0) on the station (not a national
	 * grid's, kilometres away: walls further than MaxPlanSizeMetres from the origin are refused). Origin is then (0, 0)
	 */
	UPROPERTY()
	bool bUseDrawingOrigin = false;

	/** Two parallel lines closer than this are one wall drawn as its two faces, as thick as they're apart */
	UPROPERTY()
	double MaxPairGap = 0.6;

	/** A wall drawn as a single line gets this thick */
	UPROPERTY()
	double SingleLineThickness = 0.15;

	/** Shorter lines are ignored (hatching, ticks), unless part of a longer shape (FDxfSegment::ShapeLength) */
	UPROPERTY()
	double MinSegmentLength = 0.05;

	/** Height of the walls made */
	UPROPERTY()
	double WallHeight = 3.0;

	/** Height of the Barriers made (Barriers layers): a drawing has none of its own */
	UPROPERTY()
	double BarrierHeight = 1.2;

	/** Height of the Boxes made from Boxes layers */
	UPROPERTY()
	double BoxHeight = 1.0;

	/** Height of the pillars on the top floor (and with no areas); a floor with another above it: up to that floor's slab */
	UPROPERTY()
	double TopFloorPillarHeight = 4.5;

	/**
	 * How far up an escalator goes when its ends don't meet another floor and there's no floor above (the top floor, or no
	 * floors marked): SiteImport::ResolveEscalators
	 */
	UPROPERTY()
	double TopFloorEscalatorRise = 4.5;

	/**
	 * Clamps every field: units a supported code or -1, gaps and thickness 0 - 10 m, heights 0.05 - 100 m; an origin that
	 * isn't a number is none, and so is a keep area that isn't an area (SiteImport::IsUsableArea); the keep area follows
	 * the import area (SiteImport::SanitizeImportAreas). With bHasLayerRoles: roles without a layer name dropped, one per
	 * layer (case ignored, the last kept), and WallLayers made from the Walls roles.
	 */
	void Sanitize();

	bool operator==(const FDxfSettings& Other) const = default;
};

/** What BuildWallsFromDxf made, and figures for the UI. */
struct SITEIMPORT_API FDxfResult {
	TArray<FWallBox> Walls;

	/** More than MaxWalls walls: building stopped there, and Walls is incomplete (MaxWalls + 1 of them) */
	bool bTooManyWalls = false;

	/** The wall layers' lines lie too close together to compare (more than MaxDxfLinePairs near each other): nothing built */
	bool bTooDense = false;

	/** Walls made from two parallel lines, and from single lines */
	int32 PairedWalls = 0;
	int32 SingleLineWalls = 0;

	/** Size of the wall layers' lines in the station, in metres: X along the world X axis (drawing up), Y along Y (right) */
	FVector2D PlanSizeMetres = FVector2D::ZeroVector;
};

/**
 * An object made from a layer with an object role (SiteImport::BuildObjectsFromDxf), placed as walls are. Box is on world
 * axes, metres, as a wall's; for gantries and escalators its Yaw has a way (their own X points it), not only a line:
 * - a gantry's: its passage between the cabinets, its X the way through, Size.Z 0 (the gantry's own height);
 * - an escalator's: its whole outline with both landings, BottomCentre.Z its foot's height, Size.Z its rise, its X from its
 *   foot to its top (SiteImport::ResolveEscalators settles which end that is; SiteImport::GetEscalatorPlacement where it stands).
 */
struct SITEIMPORT_API FDxfObject {
	/** Barriers, Boxes, Pillars, Gantries, Escalators or Stairs */
	EDxfLayerRole Role = EDxfLayerRole::Ignore;

	FWallBox Box;

	/** A round pillar (a Pillar object; Box.Size.X = Y its diameter). False for a square pillar (a box) and every other object */
	bool bRound = false;

	/** A gantry whose passage is at least MinAccessibleGantryWidthMetres wide: a Gantry (accessible) */
	bool bAccessible = false;

	/** An escalator its text (beside or on it) says runs down (DN, DOWN) */
	bool bRunsDown = false;

	/** An escalator whose way (bRunsDown) a text gave, not the default: kept when a copy of it is left out */
	bool bRunsDownFromText = false;

	/** An escalator whose ends didn't tell which is its top: its direction (and rise) is a guess, to check. A stair: left flat (SiteImport::ResolveStairs) */
	bool bDirectionUnknown = false;

	/**
	 * An escalator settled by a floor its landing only comes near (SiteImport::ResolveEscalators, EscalatorLandingProbeMetres):
	 * how far (metres) that floor is from its landing's middle; 0 when it met it
	 */
	double SettledGapMetres = 0.0;

	/** A gantry or an escalator: Box.Yaw has a way (through, up), and it's placed as its actor, not a block */
	bool HasDirection() const { return Role == EDxfLayerRole::Gantries || Role == EDxfLayerRole::Escalators; }
};

/** What BuildObjectsFromDxf made. */
struct SITEIMPORT_API FDxfObjectsResult {
	TArray<FDxfObject> Objects;

	/** More than MaxObjects: building stopped there, and Objects is incomplete */
	bool bTooMany = false;

	/** The Barriers layers' lines lie too close together to compare (as FDxfResult::bTooDense): no barriers made */
	bool bTooDense = false;

	/** Indices into FDxfDrawing::Texts of the UP / DN texts that gave an escalator its way: never labels (BuildLabelPointsFromDxf) */
	TArray<int32> DirectionTextIndices;
};

namespace SiteImport {
	/** Largest DXF file read, in bytes: a station plan is a few MB to a few tens of MB. */
	constexpr int64 MaxDxfFileBytes = 300ll * 1024 * 1024;

	/** Most lines a drawing may have (after blocks are expanded): more is refused rather than filling memory. */
	constexpr int32 MaxDxfSegments = 2000000;

	/** The $INSUNITS code of metres. */
	constexpr int32 DxfUnitsMetres = 6;

	/** Most texts kept (FDxfDrawing::Texts); more are counted as skipped only. */
	constexpr int32 MaxDxfTexts = 20000;

	/** Most closed polylines kept (FDxfDrawing::Shapes); more give no slab (their lines are kept). */
	constexpr int32 MaxDxfShapes = 100000;

	/** Most model-space inserts kept (FDxfDrawing::Inserts); more give no object (their lines are kept). */
	constexpr int32 MaxDxfInserts = 100000;

	/** Most objects (barriers, boxes, pillars) one floor may get (BuildObjectsFromDxf): more refuses the Generate. */
	constexpr int32 MaxObjectsPerFloor = 5000;

	/** Most angle (degrees) a chord of a curve spans: a polyline's curved part (a bulge) and a CIRCLE become chords this far apart. */
	constexpr double MaxChordDegrees = 15.0;

	/** Corners a CIRCLE is read as: a closed polyline of chords MaxChordDegrees apart. */
	constexpr int32 CircleCorners = int32(360.0 / MaxChordDegrees);

	/**
	 * The smallest side (metres) an object may have, and the smallest circle read: smaller is a mark (a dot, a symbol), not
	 * a thing. The layout editor's smallest block (ULayoutEditorSystem::MinBlockSize) is the same
	 */
	constexpr double MinObjectSizeMetres = 0.05;

	/** A gantry's passage at least this wide (metres) is an accessible one (wheelchairs, prams). */
	constexpr double MinAccessibleGantryWidthMetres = 1.2;

	/** A gantry's passage narrower than this (metres) isn't one (a card reader, a ticket machine on a fare layer): no agent fits. */
	constexpr double MinGantryPassageMetres = 0.5;

	/**
	 * A gantry block's cabinets' width (metres), for a block whose cabinets aren't closed shapes: the layout editor's gantry's
	 * (ACrowdGantry::CabinetWidth; CrowdCrush.SiteImport.Contracts checks they agree)
	 */
	constexpr double GantryCabinetWidthMetres = 0.45;

	/** Most slabs one floor may get (BuildSlabsFromDxf): more refuses the Generate (a layer that isn't floors has the Floors role). */
	constexpr int32 MaxSlabsPerFloor = 500;

	/** Most pairs of nearby lines BuildWallsFromDxf compares: more (wrong units, dense hatching on a wall layer) is refused, not a freeze. */
	constexpr int64 MaxDxfLinePairs = 5000000;

	/** True if Path has the extension of a drawing the importer reads (.dxf). */
	SITEIMPORT_API bool IsDxfFile(const FString& Path);

	/** The $INSUNITS codes the importer knows (mm, cm, m, ...), for the panel's choice. 0 (unitless) isn't one. */
	SITEIMPORT_API TArray<int32> GetSupportedUnits();

	/** Metres per drawing unit for an $INSUNITS code. Unitless or unknown: millimetres, the usual unit of building plans. */
	SITEIMPORT_API double GetMetresPerUnit(int32 InsUnits);

	/** A short name for an $INSUNITS code ("mm", "m", "inch", ...; "none given, read as mm" for 0; "unit N, read as mm" for an unknown one). */
	SITEIMPORT_API FString GetUnitsName(int32 InsUnits);

	/** The units Settings uses for Drawing: Settings.Units, or the file's own when that's negative. */
	SITEIMPORT_API int32 GetEffectiveUnits(const FDxfDrawing& Drawing, const FDxfSettings& Settings);

	/**
	 * Reads ASCII DXF text: LINE, LWPOLYLINE and POLYLINE (curved parts become chords of at most MaxChordDegrees), CIRCLE (a
	 * closed polyline of CircleCorners; under MinObjectSizeMetres across in the file's units, skipped) and INSERTs of blocks (nested up to 8 deep; lines on layer 0 in a block take the
	 * INSERT's layer; each model-space insert also kept as an FDxfInsert), in model space only. Text, dimensions, hatching
	 * and arcs are skipped and counted, as are lines with unreadable numbers. False, with OutError, if it isn't DXF or has
	 * more than MaxDxfSegments lines.
	 */
	SITEIMPORT_API bool ParseDxf(const FString& Text, FDxfDrawing& OutDrawing, FString& OutError);

	/** Checks the file (CheckFloorplanFile, size, binary DXF), reads and parses it. False with OutError if not, or if it has no lines. */
	SITEIMPORT_API bool LoadDxf(const FString& Path, FDxfDrawing& OutDrawing, FString& OutError);

	/** Whether the layer is one of Settings.WallLayers (case ignored). */
	SITEIMPORT_API bool IsWallLayer(const FDxfSettings& Settings, const FString& Layer);

	/** The layers a new drawing's walls are likely on: names with WALL in them (A-WALL, WALLS, ...), or every layer if none has. */
	SITEIMPORT_API TArray<FString> GuessWallLayers(const FDxfDrawing& Drawing);

	/**
	 * What a layer becomes: with Settings.bHasLayerRoles its role in LayerRoles (case ignored; not listed: Ignore), else
	 * Walls if it's one of WallLayers and Ignore if not.
	 */
	SITEIMPORT_API EDxfLayerRole GetLayerRole(const FDxfSettings& Settings, const FString& Layer);

	/** Gives the layer that role (replacing the one it had), and turns roles on (bHasLayerRoles). WallLayers are updated at once. */
	SITEIMPORT_API void SetLayerRole(FDxfSettings& Settings, const FString& Layer, EDxfLayerRole Role);

	/**
	 * The roles a new drawing's layers likely have, one entry per layer, the first that fits:
	 * - object layers by name: BARRIER, HANDRAIL, RAILING, FENCE or a PSD part → Barriers (so A-WALL-BARRIER isn't a wall
	 *   layer); COLUMN, PILLAR or a COLS / COL part → Pillars; GANTRY, FARE, TURNSTILE → Gantries; ESCALATOR, or an ESCL /
	 *   ESC part → Escalators; EQPM or EQUIP → Boxes;
	 * - floors' outline layers → Floors: FLOOR or SLAB in the name, or FLOR as its last part or before OTLN (A-FLOR,
	 *   A-FLOR-OTLN, not A-FLOR-CASE);
	 * - a layer four in five of whose lines are drawn by blocks named COLUMN or PILLAR → Pillars, GANTRY, FARE or TURNSTILE
	 *   → Gantries, ESCALATOR or ESCL → Escalators;
	 * - the rest as GuessWallLayers says → Walls; every other layer Ignore.
	 */
	SITEIMPORT_API TArray<FDxfLayerRole> GuessLayerRoles(const FDxfDrawing& Drawing);

	/**
	 * Turns roles on for settings without them (a new drawing, or a layout saved before roles): its WallLayers become
	 * Walls when there are some (else GuessLayerRoles' walls), and the layers that aren't walls get GuessLayerRoles' other
	 * roles (Floors, Barriers, ...); then Sanitize. Settings that have roles are left as they are.
	 */
	SITEIMPORT_API void InitLayerRoles(const FDxfDrawing& Drawing, FDxfSettings& Settings);

	/** "Walls" / "Floors" / "Barriers" / "Boxes" / "Pillars" / "Gantries" / "Escalators" / "Ignore" */
	SITEIMPORT_API const TCHAR* GetLayerRoleName(EDxfLayerRole Role);

	/** Whether the block is one of Settings.ExcludedBlocks (case ignored). */
	SITEIMPORT_API bool IsExcludedBlock(const FDxfSettings& Settings, const FString& Block);

	/**
	 * The blocks a new drawing likely has that aren't walls: names with DOOR, FURN, CHAIR, DESK, TABLE, TITLE, NORTH or LOGO
	 * in them. Not windows: the window block draws the sill across the wall's opening, so it must stay.
	 */
	SITEIMPORT_API TArray<FString> GuessExcludedBlocks(const FDxfDrawing& Drawing);

	/** True if the line can be a wall: on a wall layer and not drawn by an excluded block (the keep area isn't checked). */
	SITEIMPORT_API bool IsWallSegment(const FDxfDrawing& Drawing, const FDxfSettings& Settings, const FDxfSegment& Segment);

	/**
	 * Box round the wall lines (IsWallSegment), in drawing units, cut to Settings.KeepArea if bWithKeepArea. Without a keep
	 * area, the whole drawing's when there's no wall line, so something is still shown; with one and no wall line in it,
	 * an empty (not valid) box.
	 */
	SITEIMPORT_API FBox2D GetDxfPlanBounds(const FDxfDrawing& Drawing, const FDxfSettings& Settings, bool bWithKeepArea = true);

	/** Whether going from Old to New settings changes the drawing's picture on the floor (RasterizeDxf), its size or place. */
	SITEIMPORT_API bool ChangesDrawingPicture(const FDxfSettings& Old, const FDxfSettings& New);

	/**
	 * The drawing point placed at the world origin: (0, 0) with bUseDrawingOrigin, else Settings.Origin, or
	 * GetDxfWallLayersCentre if it has none.
	 */
	SITEIMPORT_API FVector2D GetDxfOrigin(const FDxfDrawing& Drawing, const FDxfSettings& Settings);

	/** The middle of the box round the wall lines (GetDxfPlanBounds without the keep area), whatever the origin settings say. */
	SITEIMPORT_API FVector2D GetDxfWallLayersCentre(const FDxfDrawing& Drawing, const FDxfSettings& Settings);

	/**
	 * How far, in metres, the wall lines that become walls (GetDxfPlanBounds with the keep area) reach from the origin
	 * (GetDxfOrigin): the distance to their box's farthest corner. 0 without wall lines.
	 */
	SITEIMPORT_API double GetDxfReachMetres(const FDxfDrawing& Drawing, const FDxfSettings& Settings);

	/** GetDxfPlanBounds (with the keep area) in metres: X along the world X axis (the drawing's up), Y along Y (its right). */
	SITEIMPORT_API FVector2D GetDxfPlanSizeMetres(const FDxfDrawing& Drawing, const FDxfSettings& Settings);

	/**
	 * Turns the wall lines (IsWallSegment, cut to the keep area) into walls at their exact positions and angles. Collinear
	 * pieces that touch are joined (only when every piece lies on one straight line, so a curve drawn in fine pieces stays
	 * a curve); two parallel lines between 2 cm and MaxPairGap apart become one wall as thick as they're apart where they
	 * run side by side (a long line
	 * can pair with several shorter ones, e.g. between doorways; short ends left at corners and T-junctions go into the
	 * wall beside them); the rest become walls SingleLineThickness thick, half that longer at each end so corners close.
	 * Short lines across the end of a paired wall (its end cap) are dropped. GetDxfOrigin goes to the world origin, the
	 * drawing's up towards +X and its right towards +Y, as pictures are. No wall is thinner than MinWallThickness. Stops
	 * once there are more than MaxWalls, or with nothing if the lines are too dense (bTooDense). Role: whose layers' lines
	 * are used (Walls: WallLayers; Barriers for barriers, built the same way); PlanSizeMetres is always the wall layers'.
	 */
	SITEIMPORT_API FDxfResult BuildWallsFromDxf(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 MaxWalls = MAX_int32 - 1,
		double MinWallThickness = 0.05, EDxfLayerRole Role = EDxfLayerRole::Walls);

	/**
	 * The objects of the layers with an object role, not drawn by an excluded block, placed as BuildWallsFromDxf places
	 * walls, standing on Z = 0:
	 * - Barriers: their lines (cut to Settings.KeepArea) made into walls (BuildWallsFromDxf with that role), BarrierHeight high.
	 * - Boxes and pillars from inserts: each insert whose own layer, or else the layer most of its lines are on, has the
	 *   Boxes or Pillars role is one box or pillar, its box round its lines; unless it's a group (some of its closed shapes
	 *   lie apart from its largest: two columns in one block, a column grid): then its shapes count one by one, as loose ones.
	 * - Boxes and pillars from closed shapes on those layers that no such insert drew: a Boxes shape made as a slab is
	 *   (BuildSlabsFromDxf), a Pillars shape its box.
	 * - Gantries: each insert whose own layer, or else the layer most of its lines are on, has the Gantries role: its
	 *   cabinets (its closed shapes at least a third the size of its largest) side by side, a passage between each two
	 *   beside each other (a bank drawn as one block gives one gantry per passage); without two: the insert's box less two
	 *   cabinets of GantryCabinetWidthMetres across its X. The way through is the block's own axis along the passage, its
	 *   positive way. A passage under MinGantryPassageMetres isn't one.
	 * - Escalators: each rectangle on an Escalators layer that no insert with an object role drew, and each insert on such
	 *   a layer that isn't a group of things (its box): its outline, X along its length (from its first corner's end;
	 *   ResolveEscalators turns it), at least 2 x EscalatorLandingMetres + MinEscalatorRunMetres long; runs down when its text says DN or DOWN: texts
	 *   saying UP, DN or DOWN within EscalatorTextReachMetres, one per escalator and each for one only, paired as near as
	 *   can be in all (SiteImport::MatchByLeastCost: a label between two escalators side by side is often nearer the other one).
	 * Boxes are BoxHeight high, pillars PillarHeightMetres. A pillar is round (at least 8 corners all within 10 % of their
	 * mean distance from its middle; an insert: its largest shape) is a Pillar of that circle's diameter (2 x the mean
	 * distance), otherwise a box of its size. A box, pillar, gantry or escalator is this floor's when IsOnFloor says so of
	 * its centre (drawing units), or without it when its centre is in Settings.KeepArea (everywhere if that isn't valid).
	 * Nothing under MinObjectSize (metres) a side. Stops over MaxObjects (bTooMany).
	 */
	SITEIMPORT_API FDxfObjectsResult BuildObjectsFromDxf(const FDxfDrawing& Drawing, const FDxfSettings& Settings, double PillarHeightMetres,
		int32 MaxObjects = MaxObjectsPerFloor, double MinObjectSize = MinObjectSizeMetres, TFunction<bool(const FVector2D& Centre)> IsOnFloor = nullptr);

	/**
	 * The slabs under a floor from the closed shapes on Floors layers (GetLayerRole) whose centre lies in Settings.KeepArea
	 * (the floor's box; everywhere if it isn't valid), not drawn by an excluded block: a rectangle (four corners, right
	 * angles within a degree) one turned slab; any other shape filled on a grid of 10 cm cells along its longest side
	 * and covered with a few rectangles. SlabThicknessMetres thick, standing on Z = 0 (lowered and lifted to the floor by the caller),
	 * placed as BuildWallsFromDxf places walls. Stops over MaxSlabs, with OutTooMany set. OutShapeIndices, if given, gets
	 * the index into Drawing.Shapes each slab was made from (a shape covered with several rectangles gives each its index).
	 * IsShapeWanted, if given, leaves out the shapes (indices into Drawing.Shapes) it says no to, before they count towards MaxSlabs.
	 */
	SITEIMPORT_API TArray<FWallBox> BuildSlabsFromDxf(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 MaxSlabs, bool& OutTooMany,
		TArray<int32>* OutShapeIndices = nullptr, TFunction<bool(int32 ShapeIndex)> IsShapeWanted = nullptr);

	/** Least corners a round shape has (IsRoundShape): a square isn't round, a regular octagon (an octagonal column) is */
	constexpr int32 MinRoundCorners = 8;

	/** How far (a fraction of their mean) a round shape's corners may be from its middle, nearer or further (IsRoundShape) */
	constexpr double RoundTolerance = 0.1;

	/**
	 * Whether a closed shape (drawing units) is round: at least MinRoundCorners corners, each within RoundTolerance of
	 * their mean distance from its middle. OutRadiusUnits: that mean distance, its radius (0 if not round)
	 */
	SITEIMPORT_API bool IsRoundShape(TConstArrayView<FVector2D> Points, double& OutRadiusUnits);

	/** Whether a point (drawing units) lies in the keep area, or there is none (not a valid box) */
	SITEIMPORT_API bool IsInKeepArea(const FBox2D& KeepArea, const FVector2D& Point);

	/**
	 * The indices into Drawing.Shapes of those on a role's layers (GetLayerRole; Walls: WallLayers) with at least three
	 * corners, not drawn by an excluded block, wherever they are (the keep area isn't looked at). Settings as given: sanitise first
	 */
	SITEIMPORT_API TArray<int32> GetRoleShapeIndices(const FDxfDrawing& Drawing, const FDxfSettings& Settings, EDxfLayerRole Role);

	/** The indices into Drawing.Segments of the lines on a role's layers not drawn by an excluded block, as GetRoleShapeIndices */
	SITEIMPORT_API TArray<int32> GetRoleSegmentIndices(const FDxfDrawing& Drawing, const FDxfSettings& Settings, EDxfLayerRole Role);

	/**
	 * A closed shape (corners in drawing units) as one turned box, if it's a rectangle (four corners, right angles within a
	 * degree, corners on a straight edge not counted): metres about Origin on world axes, its X along its longer side,
	 * standing on Z = 0 with no height, as BuildSlabsFromDxf makes a rectangle's slab. False for any other shape.
	 */
	SITEIMPORT_API bool GetRectangleBox(TConstArrayView<FVector2D> Points, const FVector2D& Origin, double MetresPerUnit, FWallBox& OutBox);

	/**
	 * The closed shapes slabs are made from, wherever they are (the keep area isn't looked at): indices into Drawing.Shapes
	 * of those on Floors layers (GetLayerRole) with at least three corners, not drawn by an excluded block. None without
	 * layer roles.
	 */
	SITEIMPORT_API TArray<int32> GetFloorsShapeIndices(const FDxfDrawing& Drawing, const FDxfSettings& Settings);

	/**
	 * The drawing as a picture to show on the floor: the wall lines' box (without the keep area, so the rest can still be
	 * seen; with areas marked (FDxfSettings::Areas), the import area's box only) with a 5 % margin, made symmetric about
	 * GetDxfOrigin so the picture's centre is the world origin like the walls'; at most MaxSize pixels on its longer side
	 * and at least 1 cm per pixel. What becomes walls (wall lines'
	 * parts inside the keep area) black, everything else light grey. OutMetresPerPixel is its scale. Empty if the drawing is.
	 */
	SITEIMPORT_API FGrayImage RasterizeDxf(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 MaxSize, double& OutMetresPerPixel);

	/**
	 * RasterizeDxf for a floor other than the main one: the import area's box (Settings.KeepArea) with a 5 % margin,
	 * centred on that box rather than on the origin (it may be far from it). OutCentreMetres: the picture's centre from
	 * the world origin, on world axes (X the drawing's up, Y its right), before the floor's shift. Empty without a keep area.
	 */
	SITEIMPORT_API FGrayImage RasterizeDxfArea(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 MaxSize, double& OutMetresPerPixel,
		FVector2D& OutCentreMetres);

	/**
	 * Box round the whole drawing, every layer (drawing units), for choosing areas: lines far from all the rest (a stray
	 * block hundreds of metres away) left out, so the drawing isn't lost in a corner. Every line kept when there are few.
	 */
	SITEIMPORT_API FBox2D GetDxfOverviewBounds(const FDxfDrawing& Drawing);

	/**
	 * The whole drawing as a picture to choose areas on (every layer, dark lines on white), covering GetDxfOverviewBounds
	 * plus a small margin, its right the drawing's +X and its top +Y; at most MaxSize pixels on its longer side. OutBox:
	 * the drawing units the picture covers exactly (its top-left pixel at (Min.X, Max.Y)). Empty if the drawing is.
	 */
	SITEIMPORT_API FGrayImage RasterizeDxfOverview(const FDxfDrawing& Drawing, int32 MaxSize, FBox2D& OutBox);

	/**
	 * What Highlight shows: its lines and inserts (FDxfHighlight::Matches; a layer's inserts also when their lines are on
	 * other layers, as a gantry block placed on A-EQPM-FARE and drawn on A-EQPM-CAB), a layer's texts (FDxfText::Layer is
	 * a name: matched with the layer's, case ignored, as CAD names are) and the box round them all. Empty when nothing is
	 * highlighted or its index is out of range.
	 */
	SITEIMPORT_API FDxfHighlightParts FindHighlightParts(const FDxfDrawing& Drawing, const FDxfHighlight& Highlight);

	/**
	 * A TEXT's or MTEXT's value as plain text. Both: %%c %%d %%p become the diameter, degree and plus-minus signs, %%nnn
	 * the character with that code, %%u %%o %%k (underline, overline, strike) are dropped, %%% is %, \U+XXXX the
	 * character. MTEXT only (bMText): \P \X \~ become spaces, \\ \{ \} the character, codes with a value (\fArial|b0; \H2.5x;
	 * ...) dropped up to their ;, one-letter switches (\L \O \K ...) and braces dropped. Runs of spaces become one, the ends
	 * trimmed.
	 */
	SITEIMPORT_API FString DecodeDxfText(FStringView Raw, bool bMText);

	/**
	 * True when a drawing's plan of PlanSizeMetres in its units (EffectiveUnits) is under MinSizeMetres but would be
	 * MinSizeMetres - MaxSizeMetres in metres: drawn in metres with a header saying another unit (often mm).
	 */
	SITEIMPORT_API bool ShouldReadAsMetres(const FVector2D& PlanSizeMetres, int32 EffectiveUnits, double MinSizeMetres, double MaxSizeMetres);

	/**
	 * Whether the drawing's (0, 0) lies well inside its wall layers' box (not on or near its edge, where a plan drawn from
	 * a corner at (0, 0) has it): then it may have been put there on purpose, and bUseDrawingOrigin is worth suggesting.
	 * The box, not the walls: a (0, 0) in the gap between two views counts too.
	 */
	SITEIMPORT_API bool IsDrawingOriginInsideWallLayers(const FDxfDrawing& Drawing, const FDxfSettings& Settings);
}
