#pragma once

#include "CoreMinimal.h"

struct FDxfDrawing;

/** A horizontal line of a section (a side area), where section levels are picked: its height and its ends, drawing units. */
struct SITEIMPORT_API FSectionLine {
	double Y = 0.0;
	double MinX = 0.0;
	double MaxX = 0.0;

	double GetLength() const { return MaxX - MinX; }
};

namespace SiteImport {
	/** A line within this angle of the horizontal (degrees) is a section line: as rectangles' right angles are judged. */
	constexpr double MaxSectionLineAngleDegrees = 1.0;

	/**
	 * A slab drawn as two lines: the upper one is its walking surface if it's at most this far above (metres) and the two
	 * overlap each other by at least SlabLinesOverlap of their lengths. A wall's top (metres up) or a short line over a
	 * long slab isn't.
	 */
	constexpr double MaxSlabDrawnThicknessMetres = 0.6;
	constexpr double SlabLinesOverlap = 0.8;

	/**
	 * The drawing's horizontal lines (within MaxSectionLineAngleDegrees) at a height inside SideBox (drawing units) and
	 * reaching into it, cut to it (a box round part of a long section keeps its floors' lines, as far as it shows them),
	 * from every layer and block: a section's lines are rarely on the wall layers.
	 */
	SITEIMPORT_API TArray<FSectionLine> FindSectionLines(const FDxfDrawing& Drawing, const FBox2D& SideBox);

	/**
	 * The height (drawing Y) a click at Point (drawing units) picks: the line nearest it, if within ToleranceUnits; a
	 * slab's bottom line gives its top (MaxSlabDrawnThicknessMetres, SlabLinesOverlap; MetresPerUnit: the drawing's).
	 * False, OutY unchanged, if no line is that near.
	 */
	SITEIMPORT_API bool SnapToSectionLine(TConstArrayView<FSectionLine> Lines, const FVector2D& Point, double ToleranceUnits, double MetresPerUnit, double& OutY);

	/**
	 * The top line of the slab Line is the bottom of: the highest line at most MaxSlabDrawnThicknessMetres above it that
	 * overlaps it by SlabLinesOverlap of both lengths (a slab drawn as two lines); null if there's none (Line is no slab's
	 * bottom). The one rule for a click (SnapToSectionLine, GetSlabTopY) and for finding levels by themselves
	 * (FindSectionFloorLevels). The line returned is one of Lines.
	 */
	SITEIMPORT_API const FSectionLine* FindSlabTopLine(TConstArrayView<FSectionLine> Lines, const FSectionLine& Line, double MetresPerUnit);

	/** Where people walk on the slab Line belongs to (drawing Y): FindSlabTopLine's, or Line's own if it's no slab's bottom. */
	SITEIMPORT_API double GetSlabTopY(TConstArrayView<FSectionLine> Lines, const FSectionLine& Line, double MetresPerUnit);
}
