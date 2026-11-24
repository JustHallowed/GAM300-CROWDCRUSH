#pragma once

#include "CoreMinimal.h"

/** A rectangle of grid cells: columns X .. X + Width - 1, rows Y .. Y + Height - 1. */
struct FGridRect {
	int32 X = 0;
	int32 Y = 0;
	int32 Width = 0;
	int32 Height = 0;

	int64 GetArea() const { return int64(Width) * Height; }
};

/**
 * A top-down grid of cells that are solid (wall) or free. Every floorplan or scan source is turned into one of these,
 * and walls are made from it. Cell (0, 0) is the top-left of the plan; X goes right, Y goes down (image order).
 */
struct SITEIMPORT_API FOccupancyGrid {
	FOccupancyGrid() = default;

	/** A grid of InWidth x InHeight free cells (negative sizes give an empty grid). */
	FOccupancyGrid(int32 InWidth, int32 InHeight);

	int32 GetWidth() const { return Width; }
	int32 GetHeight() const { return Height; }
	bool IsEmpty() const { return Width == 0 || Height == 0; }

	bool IsInside(int32 X, int32 Y) const { return X >= 0 && Y >= 0 && X < Width && Y < Height; }

	/** False outside the grid. */
	bool IsSolid(int32 X, int32 Y) const { return IsInside(X, Y) && Cells[Index(X, Y)] != 0; }

	/** Does nothing outside the grid. */
	void SetSolid(int32 X, int32 Y, bool bSolid) {
		if (IsInside(X, Y)) {
			Cells[Index(X, Y)] = bSolid ? 1 : 0;
		}
	}

	/** Makes every cell of Rect (clipped to the grid) solid. */
	void FillRect(const FGridRect& Rect);

	int64 CountSolid() const;

	/** One byte per cell, row by row, 1 = solid. For the operations in SiteImport that work on whole rows. */
	TArray<uint8>& GetCells() { return Cells; }
	const TArray<uint8>& GetCells() const { return Cells; }

	int32 Index(int32 X, int32 Y) const { return Y * Width + X; }

private:
	int32 Width = 0;
	int32 Height = 0;
	TArray<uint8> Cells;
};

namespace SiteImport {
	/**
	 * Clears every group of touching solid cells (8-connected) whose bounding box is shorter than MinExtent cells on both
	 * sides: text, door numbers, symbols and specks. Long thin marks (walls, but also dimension lines) are kept.
	 * Returns the number of groups cleared. MinExtent <= 1 does nothing.
	 */
	SITEIMPORT_API int32 RemoveSmallMarks(FOccupancyGrid& Grid, int32 MinExtent);

	/**
	 * Morphological closing (grow then shrink) with a square of Radius cells: fills gaps and holes in walls up to
	 * 2 * Radius cells wide without making the walls thicker. Wider openings (doorways) stay. Radius <= 0 does nothing.
	 */
	SITEIMPORT_API void CloseGaps(FOccupancyGrid& Grid, int32 Radius);

	/** Grows the solid cells by a square of Radius cells (a dilation): walls get 2 * Radius cells thicker. Radius <= 0 does nothing. */
	SITEIMPORT_API void Grow(FOccupancyGrid& Grid, int32 Radius);

	/**
	 * Morphological opening (shrink then grow) with a square of Radius cells: removes lines and marks thinner than
	 * 2 * Radius + 1 cells (a line at an angle needs (|cos| + |sin|) times that, up to 1.41x at 45 degrees), also ones
	 * touching a wall (door swings, table rules, dimension lines), and keeps anything at
	 * least that thick as it was. A line along the grid's edge needs only Radius + 1 cells to stay (shrinking counts the
	 * outside as solid). Returns the cells cleared.
	 */
	SITEIMPORT_API int64 RemoveThin(FOccupancyGrid& Grid, int32 Radius);

	/** Clears every solid cell outside Rect (a title block, tables beside the plan). Returns the cells cleared. */
	SITEIMPORT_API int64 KeepOnly(FOccupancyGrid& Grid, const FGridRect& Rect);

	/**
	 * Clears partial one-cell layers on wall edges: a run of solid cells along a row (or column) that lies on a wall, every
	 * cell beside it on one side solid and nothing on the other, where that wall reaches past at least one end of the run.
	 * A wall seen on a turned grid has an edge that falls part-way into a row of cells, so that row is solid in some places
	 * and not others, and every piece would split the wall when it's covered with boxes. Wall ends, T-junctions and thin
	 * lines keep their cells (a thin line keeps its solid core). Returns the cells cleared.
	 */
	SITEIMPORT_API int32 TrimEdgeLayers(FOccupancyGrid& Grid);

	/**
	 * A coarser grid: each Factor x Factor block of cells becomes one cell, solid if any cell in it is, so thin walls
	 * aren't lost. The last row/column of blocks may be partial. Factor <= 1 returns a copy.
	 */
	SITEIMPORT_API FOccupancyGrid Downsample(const FOccupancyGrid& Grid, int32 Factor);

	/**
	 * Covers the solid cells with rectangles that don't overlap; every solid cell is in exactly one. Greedy: from each
	 * cell not yet covered (row by row), the larger of the rectangle grown right-then-down and the one grown
	 * down-then-right. A straight wall becomes one rectangle; an L or T a few. Stops once it has more than MaxRects (so
	 * the result has MaxRects + 1): a noisy grid would otherwise make millions before the caller could refuse them.
	 */
	SITEIMPORT_API TArray<FGridRect> ExtractRects(const FOccupancyGrid& Grid, int32 MaxRects = MAX_int32 - 1);
}
