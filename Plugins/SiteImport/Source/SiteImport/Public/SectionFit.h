#pragma once

#include "CoreMinimal.h"
#include "ImportArea.h"

struct FDxfDrawing;
struct FDxfSettings;
struct FDxfShape;
struct FSectionLine;

/**
 * How a side area (a section) lies against the plans: which way of them it runs along, left to right, and where. A plan
 * point, on its floor's true place (its Shift applied), at distance P along Direction (its X for right, -X for left, Y
 * for up, -Y for down; drawing units) is drawn in the section at X = P + Offset. Found from the Floors shapes whose ends
 * meet a picked level's line (SiteImport::FitSectionDirection).
 */
struct SITEIMPORT_API FSectionFit {
	/** Auto: not found */
	ESectionDirection Direction = ESectionDirection::Auto;

	/** Drawing units */
	double Offset = 0.0;

	/** Floors shapes in the top areas, and how many of them meet a level's line at both ends */
	int32 NumShapes = 0;
	int32 NumMatched = 0;

	/** Too many shape and line pairs to vote on (SiteImport::MaxSectionFitPairs): not fitted. A wrong layer has the Floors role */
	bool bTooManyPairs = false;

	/**
	 * Found by itself (Auto) but not clearly: another direction fits as many shapes, or only one shape of several meets
	 * a level (a coincidence fits that too). Its heights are used; the panel says to check them
	 */
	bool bAmbiguous = false;

	bool IsFound() const { return Direction != ESectionDirection::Auto; }
};

/** The floor levels a side area's lines were found to hold by themselves (SiteImport::FindSectionFloorLevels). */
struct SITEIMPORT_API FSectionFloorLevels {
	/** Drawing Y of each level, lowest first; empty if none was found */
	TArray<double> Ys;

	/**
	 * From slabs drawn as two lines (the usual way). False: no slab's lines met a Floors shape, so single lines that do
	 * were taken (a wall's top can be one too): the panel says to check them
	 */
	bool bFromSlabs = true;
};

/** A section level a Floors shape meets (FSectionFit), and its height above 0 m (metres). */
struct SITEIMPORT_API FShapeLevelMatch {
	FSectionLevelLink Level;
	double Height = 0.0;
};

/** Per index into FDxfDrawing::Shapes, the section levels it meets; shapes that meet none aren't in it. */
using FShapeLevelMatches = TMap<int32, TArray<FShapeLevelMatch>>;

namespace SiteImport {
	/** A shape's ends meet a level's line when each is at most this far from the line's end (metres). */
	constexpr double SectionMatchToleranceMetres = 0.3;

	/** The voting's histogram bin for the section's offset (metres). */
	constexpr double SectionOffsetBinMetres = 0.05;

	/** A section's lines at one level this close end to end (metres) are also taken as one line: a slab's top drawn in pieces. */
	constexpr double SectionLineJoinGapMetres = 0.01;

	/** Most shape and level line pairs one direction is voted on: more, the section isn't fitted (a wrong Floors layer). */
	constexpr int64 MaxSectionFitPairs = 1000000;

	/**
	 * The floor (index into Areas) a Floors shape belongs to: the first top area its outline's centre is in; INDEX_NONE
	 * if none. The one rule for the fit, the floors' auto-filled levels and which floor makes its slab.
	 */
	SITEIMPORT_API int32 FindShapeFloor(const FDxfShape& Shape, const TArray<FImportArea>& Areas);

	/**
	 * Fits a side area (Settings.Areas[SideAreaIndex], sanitised) to the plans: the Floors shapes (GetFloorsShapeIndices)
	 * with a floor (FindShapeFloor), moved by its Shift, against the side area's Lines (FindSectionLines) at its section
	 * levels (and runs of them joined end to end). For each direction (its own if it isn't Auto), a histogram of line start
	 * minus shape start (SectionOffsetBinMetres, pairs whose lengths agree) gives the offsets tried; the shapes whose both
	 * ends are within SectionMatchToleranceMetres of one line's are counted. The most matched wins, then the smaller
	 * offset, then AllSectionDirections' order. Not found: no levels, no Floors shape meets one, or too many pairs.
	 */
	SITEIMPORT_API FSectionFit FitSectionDirection(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 SideAreaIndex,
		TConstArrayView<FSectionLine> Lines);

	/**
	 * The floor levels of a side area (Settings.Areas[SideAreaIndex]; its levels so far ignored), found without clicks:
	 * every slab drawn as two lines (FindSlabTopLine, up through slabs on one another) is tried as a level, the side
	 * area is fitted to the plans (MatchShapesToLevels), and the levels a Floors shape with a floor meets are kept. A
	 * section's other lines (a wall's top, a ceiling) meet no floor's outline at both ends, so they aren't. No slab
	 * meeting one: the single lines that do, the longest MaxSectionLevels tried (bFromSlabs false). Lines: the side
	 * area's (FindSectionLines). Nothing found for a box that isn't a side area, unknown units, or no Floors shape.
	 */
	SITEIMPORT_API FSectionFloorLevels FindSectionFloorLevels(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 SideAreaIndex,
		TConstArrayView<FSectionLine> Lines);

	/**
	 * Every side area with section levels fitted (FitSectionDirection, its lines from GetLines), and the levels each Floors
	 * shape with a floor meets under its fit, with their heights.
	 */
	SITEIMPORT_API FShapeLevelMatches MatchShapesToLevels(const FDxfDrawing& Drawing, const FDxfSettings& Settings,
		TFunctionRef<TConstArrayView<FSectionLine>(int32 SideAreaIndex)> GetLines);

	/**
	 * The level a shape on a floor at FloorHeight (metres) takes, of those it meets: the nearest to FloorHeight (the floor's
	 * own first), but never one at another floor's height (OtherFloorHeights, within SameHeightMetres) unless it's this
	 * floor's too: stacked floors often span the same walls, so a floor's outline may meet the floor above's line. Null if
	 * none is left (the shape is at its floor's height).
	 */
	SITEIMPORT_API const FShapeLevelMatch* PickShapeLevel(TConstArrayView<FShapeLevelMatch> Matches, double FloorHeight,
		TConstArrayView<double> OtherFloorHeights = TConstArrayView<double>());

	/**
	 * The level a top area's largest Floors shape (by area, FindShapeFloor: the floor itself, not a landing on it) meets, to
	 * give a floor with no height its level. Levels another floor has (TakenLevels, or a height in TakenHeights within
	 * SameHeightMetres) don't count. Not set if it meets none of the rest, or more than one (which is the floor's isn't known).
	 */
	SITEIMPORT_API FSectionLevelLink FindLargestShapeLevel(const FDxfDrawing& Drawing, const FDxfSettings& Settings,
		const FShapeLevelMatches& Matches, int32 TopAreaIndex, TConstArrayView<FSectionLevelLink> TakenLevels = TConstArrayView<FSectionLevelLink>(),
		TConstArrayView<double> TakenHeights = TConstArrayView<double>());
}
