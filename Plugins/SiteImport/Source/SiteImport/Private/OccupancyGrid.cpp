#include "OccupancyGrid.h"

FOccupancyGrid::FOccupancyGrid(int32 InWidth, int32 InHeight) {
	if (InWidth > 0 && InHeight > 0) {
		Width = InWidth;
		Height = InHeight;
		Cells.SetNumZeroed(int64(Width) * Height);
	}
}

void FOccupancyGrid::FillRect(const FGridRect& Rect) {
	const int32 X0 = FMath::Max(Rect.X, 0);
	const int32 Y0 = FMath::Max(Rect.Y, 0);
	const int32 X1 = FMath::Min(Rect.X + Rect.Width, Width);
	const int32 Y1 = FMath::Min(Rect.Y + Rect.Height, Height);
	for (int32 Y = Y0; Y < Y1; ++Y) {
		for (int32 X = X0; X < X1; ++X) {
			Cells[Index(X, Y)] = 1;
		}
	}
}

int64 FOccupancyGrid::CountSolid() const {
	int64 Count = 0;
	for (const uint8 Cell : Cells) {
		Count += Cell;
	}
	return Count;
}

namespace {
	/**
	 * One direction of a square grow (bShrink false) or shrink (bShrink true) by Radius cells, along every row
	 * (bHorizontal) or every column. Grow: a cell is solid if any cell within Radius is. Shrink: a cell stays solid only
	 * if every cell within Radius is; cells outside the grid count as solid, so walls touching the edge don't shrink.
	 * Keeps a running count of the cells that decide (solid ones for grow, free ones for shrink) in the window.
	 */
	void SlidingPass(const TArray<uint8>& In, TArray<uint8>& Out, int32 Width, int32 Height, int32 Radius, bool bHorizontal, bool bShrink) {
		const int32 NumLines = bHorizontal ? Height : Width;
		const int32 Length = bHorizontal ? Width : Height;
		const int32 Step = bHorizontal ? 1 : Width;
		const uint8 Deciding = bShrink ? 0 : 1;

		for (int32 Line = 0; Line < NumLines; ++Line) {
			const int32 Start = bHorizontal ? Line * Width : Line;
			auto IsDeciding = [&](int32 I) { return In[Start + I * Step] == Deciding ? 1 : 0; };

			// Window [I - Radius, I + Radius], clipped to the line
			int32 Count = 0;
			for (int32 I = 0; I <= FMath::Min(Radius, Length - 1); ++I) {
				Count += IsDeciding(I);
			}
			for (int32 I = 0; I < Length; ++I) {
				const bool bAny = Count > 0;
				Out[Start + I * Step] = (bShrink ? !bAny : bAny) ? 1 : 0;
				if (I - Radius >= 0) {
					Count -= IsDeciding(I - Radius);
				}
				if (I + Radius + 1 < Length) {
					Count += IsDeciding(I + Radius + 1);
				}
			}
		}
	}

	/** Grow or shrink the whole grid by a square of Radius cells (rows, then columns). */
	void SquarePass(FOccupancyGrid& Grid, int32 Radius, bool bShrink) {
		TArray<uint8>& Cells = Grid.GetCells();
		TArray<uint8> Temp;
		Temp.SetNumUninitialized(Cells.Num());
		SlidingPass(Cells, Temp, Grid.GetWidth(), Grid.GetHeight(), Radius, true, bShrink);
		SlidingPass(Temp, Cells, Grid.GetWidth(), Grid.GetHeight(), Radius, false, bShrink);
	}
}

namespace SiteImport {
	int32 RemoveSmallMarks(FOccupancyGrid& Grid, int32 MinExtent) {
		if (MinExtent <= 1 || Grid.IsEmpty()) {
			return 0;
		}
		const int32 Width = Grid.GetWidth();
		const int32 Height = Grid.GetHeight();
		TArray<uint8>& Cells = Grid.GetCells();

		TArray<uint8> Seen;
		Seen.SetNumZeroed(Cells.Num());
		TArray<int32> Stack;

		// Visits the group of touching cells from Start (8-connected). Claim takes a cell into the group, returning false
		// for one that isn't in it or was taken already. Only the frontier is kept, not the whole group, which on a dark
		// scan can be most of a 100 MP picture
		auto FloodFill = [&](int32 Start, auto&& Claim, auto&& Visit) {
			Stack.Reset();
			if (!Claim(Start)) {
				return;
			}
			Stack.Add(Start);
			while (!Stack.IsEmpty()) {
				const int32 Cell = Stack.Pop(EAllowShrinking::No);
				const int32 X = Cell % Width;
				const int32 Y = Cell / Width;
				Visit(X, Y);
				for (int32 DY = -1; DY <= 1; ++DY) {
					for (int32 DX = -1; DX <= 1; ++DX) {
						if ((DX != 0 || DY != 0) && Grid.IsInside(X + DX, Y + DY) && Claim(Grid.Index(X + DX, Y + DY))) {
							Stack.Add(Grid.Index(X + DX, Y + DY));
						}
					}
				}
			}
		};

		int32 Removed = 0;
		for (int32 Start = 0; Start < Cells.Num(); ++Start) {
			if (!Cells[Start] || Seen[Start]) {
				continue;
			}
			// First its bounding box...
			int32 MinX = MAX_int32, MinY = MAX_int32, MaxX = MIN_int32, MaxY = MIN_int32;
			FloodFill(Start,
				[&](int32 Cell) {
					if (!Cells[Cell] || Seen[Cell]) return false;
					Seen[Cell] = 1;
					return true;
				},
				[&](int32 X, int32 Y) {
					MinX = FMath::Min(MinX, X);
					MaxX = FMath::Max(MaxX, X);
					MinY = FMath::Min(MinY, Y);
					MaxY = FMath::Max(MaxY, Y);
				});

			// ...then, if it's small, a second fill clears it (cheap: it's small)
			if (MaxX - MinX + 1 < MinExtent && MaxY - MinY + 1 < MinExtent) {
				FloodFill(Start,
					[&](int32 Cell) {
						if (!Cells[Cell]) return false;
						Cells[Cell] = 0;
						return true;
					},
					[](int32, int32) {});
				++Removed;
			}
		}
		return Removed;
	}

	int32 TrimEdgeLayers(FOccupancyGrid& Grid) {
		if (Grid.IsEmpty()) {
			return 0;
		}
		int32 Cleared = 0;
		TArray<int32> ToClear;
		// Rows, then columns. Each pass decides on the grid as it was before it, then clears
		for (const bool bRows : { true, false }) {
			const int32 NumLines = bRows ? Grid.GetHeight() : Grid.GetWidth();
			const int32 Length = bRows ? Grid.GetWidth() : Grid.GetHeight();
			auto IsSolidAt = [&Grid, bRows](int32 Line, int32 Along) {
				return bRows ? Grid.IsSolid(Along, Line) : Grid.IsSolid(Line, Along);	// False outside the grid
			};
			ToClear.Reset();
			for (int32 Line = 0; Line < NumLines; ++Line) {
				for (int32 Start = 0; Start < Length; ++Start) {
					if (!IsSolidAt(Line, Start) || IsSolidAt(Line, Start - 1)) {
						continue;	// Not the start of a run
					}
					int32 End = Start;
					while (IsSolidAt(Line, End + 1)) ++End;
					for (const int32 Side : { -1, 1 }) {
						// Every cell beside the run on this side solid, nothing on the other side
						bool bLiesOnWall = true;
						for (int32 Along = Start; Along <= End && bLiesOnWall; ++Along) {
							bLiesOnWall = IsSolidAt(Line + Side, Along) && !IsSolidAt(Line - Side, Along);
						}
						// ...and that wall reaches past at least one of its ends: it's a partial layer, not the wall's own edge
						if (bLiesOnWall && (IsSolidAt(Line + Side, Start - 1) || IsSolidAt(Line + Side, End + 1))) {
							for (int32 Along = Start; Along <= End; ++Along) {
								ToClear.Add(bRows ? Grid.Index(Along, Line) : Grid.Index(Line, Along));
							}
							break;
						}
					}
				}
			}
			for (const int32 Cell : ToClear) {
				Grid.GetCells()[Cell] = 0;
			}
			Cleared += ToClear.Num();
		}
		return Cleared;
	}

	void Grow(FOccupancyGrid& Grid, int32 Radius) {
		if (Radius > 0 && !Grid.IsEmpty()) {
			SquarePass(Grid, Radius, false);
		}
	}

	void CloseGaps(FOccupancyGrid& Grid, int32 Radius) {
		if (Radius <= 0 || Grid.IsEmpty()) {
			return;
		}
		SquarePass(Grid, Radius, false);
		SquarePass(Grid, Radius, true);
	}

	int64 RemoveThin(FOccupancyGrid& Grid, int32 Radius) {
		if (Radius <= 0 || Grid.IsEmpty()) {
			return 0;
		}
		const int64 Before = Grid.CountSolid();
		// Opening: what survives shrinking is at least 2 * Radius + 1 cells thick; growing it back restores its shape
		SquarePass(Grid, Radius, true);
		SquarePass(Grid, Radius, false);
		return Before - Grid.CountSolid();
	}

	int64 KeepOnly(FOccupancyGrid& Grid, const FGridRect& Rect) {
		int64 Cleared = 0;
		TArray<uint8>& Cells = Grid.GetCells();
		for (int32 Y = 0; Y < Grid.GetHeight(); ++Y) {
			const bool bRowInside = Y >= Rect.Y && Y < Rect.Y + Rect.Height;
			for (int32 X = 0; X < Grid.GetWidth(); ++X) {
				if (!bRowInside || X < Rect.X || X >= Rect.X + Rect.Width) {
					uint8& Cell = Cells[Grid.Index(X, Y)];
					Cleared += Cell;
					Cell = 0;
				}
			}
		}
		return Cleared;
	}

	FOccupancyGrid Downsample(const FOccupancyGrid& Grid, int32 Factor) {
		if (Factor <= 1) {
			return Grid;
		}
		FOccupancyGrid Result(FMath::DivideAndRoundUp(Grid.GetWidth(), Factor), FMath::DivideAndRoundUp(Grid.GetHeight(), Factor));
		for (int32 Y = 0; Y < Grid.GetHeight(); ++Y) {
			for (int32 X = 0; X < Grid.GetWidth(); ++X) {
				if (Grid.IsSolid(X, Y)) {
					Result.SetSolid(X / Factor, Y / Factor, true);
				}
			}
		}
		return Result;
	}

	TArray<FGridRect> ExtractRects(const FOccupancyGrid& Grid, int32 MaxRects) {
		TArray<FGridRect> Rects;
		if (Grid.IsEmpty()) {
			return Rects;
		}
		const int32 Width = Grid.GetWidth();
		const int32 Height = Grid.GetHeight();
		const TArray<uint8>& Cells = Grid.GetCells();
		TArray<uint8> Covered;
		Covered.SetNumZeroed(Cells.Num());

		auto IsOpen = [&](int32 X, int32 Y) {
			const int32 Index = Grid.Index(X, Y);
			return Cells[Index] && !Covered[Index];
		};
		auto IsRowOpen = [&](int32 X, int32 Y, int32 RowWidth) {
			for (int32 I = 0; I < RowWidth; ++I) {
				if (!IsOpen(X + I, Y)) return false;
			}
			return true;
		};
		auto IsColumnOpen = [&](int32 X, int32 Y, int32 ColumnHeight) {
			for (int32 I = 0; I < ColumnHeight; ++I) {
				if (!IsOpen(X, Y + I)) return false;
			}
			return true;
		};

		for (int32 Y = 0; Y < Height; ++Y) {
			for (int32 X = 0; X < Width; ++X) {
				if (!IsOpen(X, Y)) {
					continue;
				}
				// Right, then down
				FGridRect Across{ X, Y, 0, 1 };
				while (X + Across.Width < Width && IsOpen(X + Across.Width, Y)) ++Across.Width;
				while (Y + Across.Height < Height && IsRowOpen(X, Y + Across.Height, Across.Width)) ++Across.Height;

				// Down, then right
				FGridRect Down{ X, Y, 1, 0 };
				while (Y + Down.Height < Height && IsOpen(X, Y + Down.Height)) ++Down.Height;
				while (X + Down.Width < Width && IsColumnOpen(X + Down.Width, Y, Down.Height)) ++Down.Width;

				const FGridRect& Rect = Down.GetArea() > Across.GetArea() ? Down : Across;
				for (int32 RY = Rect.Y; RY < Rect.Y + Rect.Height; ++RY) {
					for (int32 RX = Rect.X; RX < Rect.X + Rect.Width; ++RX) {
						Covered[Grid.Index(RX, RY)] = 1;
					}
				}
				Rects.Add(Rect);
				if (Rects.Num() > MaxRects) {
					return Rects;
				}
			}
		}
		return Rects;
	}
}
