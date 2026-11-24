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

/** A layer of a drawing that has lines. */
struct SITEIMPORT_API FDxfLayer {
	FString Name;
	int32 NumSegments = 0;
};

/** A block inserted in model space (a door, a window, furniture, ...): how often, and the lines it drew in all. */
struct SITEIMPORT_API FDxfBlock {
	FString Name;
	int32 NumInserts = 0;
	int32 NumSegments = 0;
};

/** What a DXF file holds that walls can be made from: its lines by layer and block, and its units. */
struct SITEIMPORT_API FDxfDrawing {
	/** Layers that have at least one line, in the order first met */
	TArray<FDxfLayer> Layers;

	/** Blocks inserted in model space that drew at least one line, in the order first met */
	TArray<FDxfBlock> Blocks;

	TArray<FDxfSegment> Segments;

	/** The header's $INSUNITS (0 unitless, 4 mm, 5 cm, 6 m, 1 inch, 2 foot, ...); 0 if it has none */
	int32 FileUnits = 0;

	/** Entities that aren't made into lines (text, dimensions, hatching, arcs and circles, ...) and lines with unreadable numbers */
	int32 EntitiesSkipped = 0;

	bool IsEmpty() const { return Segments.IsEmpty(); }
};

/**
 * How a DXF drawing is turned into walls. Lengths are in metres. Saved with the layout (FLayoutSaveFloorplan) as it is;
 * the conversion uses a Sanitize()d copy.
 */
USTRUCT()
struct SITEIMPORT_API FDxfSettings {
	GENERATED_BODY()

	/** Layers whose lines are walls (e.g. A-WALL). Case doesn't matter, as in CAD */
	UPROPERTY()
	TArray<FString> WallLayers;

	/** Blocks (FDxfBlock::Name) whose lines are never walls, even on a wall layer: doors, furniture. Case ignored */
	UPROPERTY()
	TArray<FString> ExcludedBlocks;

	/** Only walls inside this box (drawing units) are made: a title block, tables, a legend beside the plan cut away. Not valid: everywhere */
	UPROPERTY()
	FBox2D KeepArea = FBox2D(ForceInit);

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

	/**
	 * Clamps every field: units a supported code or -1, gaps and thickness 0 - 10 m, height 0.05 - 100 m; an origin that
	 * isn't a number is none, and so is a keep area that isn't an area (SiteImport::IsUsableArea).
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

namespace SiteImport {
	/** Largest DXF file read, in bytes: a station plan is a few MB to a few tens of MB. */
	constexpr int64 MaxDxfFileBytes = 300ll * 1024 * 1024;

	/** Most lines a drawing may have (after blocks are expanded): more is refused rather than filling memory. */
	constexpr int32 MaxDxfSegments = 2000000;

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
	 * Reads ASCII DXF text: LINE, LWPOLYLINE and POLYLINE (curved parts become chords of at most 15 degrees) and INSERTs
	 * of blocks (nested up to 8 deep; lines on layer 0 in a block take the INSERT's layer), in model space only. Text,
	 * dimensions, hatching, arcs and circles are skipped and counted, as are lines with unreadable numbers. False, with
	 * OutError, if it isn't DXF or has more than MaxDxfSegments lines.
	 */
	SITEIMPORT_API bool ParseDxf(const FString& Text, FDxfDrawing& OutDrawing, FString& OutError);

	/** Checks the file (CheckFloorplanFile, size, binary DXF), reads and parses it. False with OutError if not, or if it has no lines. */
	SITEIMPORT_API bool LoadDxf(const FString& Path, FDxfDrawing& OutDrawing, FString& OutError);

	/** Whether the layer is one of Settings.WallLayers (case ignored). */
	SITEIMPORT_API bool IsWallLayer(const FDxfSettings& Settings, const FString& Layer);

	/** The layers a new drawing's walls are likely on: names with WALL in them (A-WALL, WALLS, ...), or every layer if none has. */
	SITEIMPORT_API TArray<FString> GuessWallLayers(const FDxfDrawing& Drawing);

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

	/** The drawing point placed at the world origin: Settings.Origin, or GetDxfPlanBounds' centre (without the keep area) if it has none. */
	SITEIMPORT_API FVector2D GetDxfOrigin(const FDxfDrawing& Drawing, const FDxfSettings& Settings);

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
	 * once there are more than MaxWalls, or with nothing if the lines are too dense (bTooDense).
	 */
	SITEIMPORT_API FDxfResult BuildWallsFromDxf(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 MaxWalls = MAX_int32 - 1,
		double MinWallThickness = 0.05);

	/**
	 * The drawing as a picture to show on the floor: the wall lines' box (without the keep area, so the rest can still be
	 * seen) with a 5 % margin, made symmetric about GetDxfOrigin so the picture's centre is the world origin like the
	 * walls'; at most MaxSize pixels on its longer side and at least 1 cm per pixel. What becomes walls (wall lines'
	 * parts inside the keep area) black, everything else light grey. OutMetresPerPixel is its scale. Empty if the drawing is.
	 */
	SITEIMPORT_API FGrayImage RasterizeDxf(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 MaxSize, double& OutMetresPerPixel);
}
