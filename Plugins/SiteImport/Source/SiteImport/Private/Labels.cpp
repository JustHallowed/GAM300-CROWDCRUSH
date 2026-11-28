#include "Labels.h"

#include "DxfSource.h"
#include "Matching.h"

namespace SiteImport {
	namespace {
		/** A letter's width as a fraction of a text's height, to guess how long a text is (CAD fonts are about this) */
		constexpr double LetterWidthFraction = 0.6;

		/** A mark's lines cross within this middle part of both (a fraction of their length from each end): not two sides of a square meeting at a corner */
		constexpr double CrossMiddleFraction = 0.25;

		/** Two lines of a cross are at least 60 degrees apart: the cosine between them is at most this */
		constexpr double MaxCrossCosine = 0.5;

		/** Shortest line of a cross (metres): shorter is a speck */
		constexpr double MinCrossLineMetres = 0.02;

		/** A point of the drawing (drawing units) in metres about its origin, on world axes (its up +X, its right +Y), as walls are placed */
		struct FToWorld {
			FVector2D Origin = FVector2D::ZeroVector;
			double MetresPerUnit = 0.001;

			FVector2D operator()(const FVector2D& Point) const {
				const FVector2D Metres = (Point - Origin) * MetresPerUnit;
				return FVector2D(Metres.Y, Metres.X);
			}

			/** A direction of the drawing on world axes */
			static FVector2D Direction(const FVector2D& DrawingDirection) { return FVector2D(DrawingDirection.Y, DrawingDirection.X); }
		};

		/** A turned rectangle on world axes, metres, for distances: a text's box, a spawn area */
		struct FTurnedBox2D {
			FVector2D Centre = FVector2D::ZeroVector;
			FVector2D U = FVector2D(1.0, 0.0);
			FVector2D V = FVector2D(0.0, 1.0);
			FVector2D HalfSize = FVector2D::ZeroVector;

			static FTurnedBox2D FromWallBox(const FWallBox& Box) {
				FTurnedBox2D Out;
				Out.Centre = FVector2D(Box.BottomCentre.X, Box.BottomCentre.Y);
				Out.U = Box.GetDirection();
				Out.V = FVector2D(-Out.U.Y, Out.U.X);
				Out.HalfSize = FVector2D(Box.Size.X, Box.Size.Y) * 0.5;
				return Out;
			}

			double DistanceTo(const FVector2D& Point) const {
				const FVector2D Offset = Point - Centre;
				const FVector2D Outside(FMath::Max(FMath::Abs(FVector2D::DotProduct(Offset, U)) - HalfSize.X, 0.0),
					FMath::Max(FMath::Abs(FVector2D::DotProduct(Offset, V)) - HalfSize.Y, 0.0));
				return Outside.Size();
			}

			void GetCorners(FVector2D (&OutCorners)[4]) const {
				const FVector2D X = U * HalfSize.X;
				const FVector2D Y = V * HalfSize.Y;
				OutCorners[0] = Centre - X - Y;
				OutCorners[1] = Centre + X - Y;
				OutCorners[2] = Centre + X + Y;
				OutCorners[3] = Centre - X + Y;
			}

			FBox2D GetBounds() const {
				FVector2D Corners[4];
				GetCorners(Corners);
				return FBox2D(Corners, 4);
			}
		};

		/**
		 * How far apart two boxes are: the least distance from a corner (or the middle) of one to the other. Exact for boxes
		 * apart (the nearest points of two convex shapes include a corner of one); boxes that overlap with no corner inside
		 * the other come out a little apart, which is still near
		 */
		double DistanceBetween(const FTurnedBox2D& A, const FTurnedBox2D& B) {
			double Distance = FMath::Min(A.DistanceTo(B.Centre), B.DistanceTo(A.Centre));
			FVector2D Corners[4];
			A.GetCorners(Corners);
			for (const FVector2D& Corner : Corners) {
				Distance = FMath::Min(Distance, B.DistanceTo(Corner));
			}
			B.GetCorners(Corners);
			for (const FVector2D& Corner : Corners) {
				Distance = FMath::Min(Distance, A.DistanceTo(Corner));
			}
			return Distance;
		}

		/**
		 * A text's box on world axes: from its insertion point up and along its way, its height high and LetterWidthFraction
		 * of it a letter long (a text with no height: its insertion point). DrawnText is the text as drawn ("SPAWN Exit",
		 * not the label's name)
		 */
		FTurnedBox2D GetTextBox(const FDxfText& Text, const FString& DrawnText, const FToWorld& ToWorld) {
			const double Radians = FMath::DegreesToRadians(Text.RotationDegrees);
			const FVector2D Along(FMath::Cos(Radians), FMath::Sin(Radians));
			const FVector2D Up(-Along.Y, Along.X);
			const double Height = Text.Height * ToWorld.MetresPerUnit;
			const double Length = Height * LetterWidthFraction * DrawnText.Len();
			FTurnedBox2D Box;
			Box.U = FToWorld::Direction(Along);
			Box.V = FToWorld::Direction(Up);
			Box.HalfSize = FVector2D(Length, Height) * 0.5;
			Box.Centre = ToWorld(Text.Position) + Box.U * Box.HalfSize.X + Box.V * Box.HalfSize.Y;
			return Box;
		}

		/** A short line of a Labels layer, world metres, for finding crosses */
		struct FMarkLine {
			FVector2D A = FVector2D::ZeroVector;
			FVector2D B = FVector2D::ZeroVector;
		};

		/** Where two lines cross, if they cross within the middle part of both (CrossMiddleFraction from each end) */
		bool FindCrossing(const FMarkLine& First, const FMarkLine& Second, FVector2D& OutPoint) {
			const FVector2D D1 = First.B - First.A;
			const FVector2D D2 = Second.B - Second.A;
			const double Denominator = D1.X * D2.Y - D1.Y * D2.X;
			if (FMath::IsNearlyZero(Denominator)) {
				return false;
			}
			const FVector2D Offset = Second.A - First.A;
			const double T1 = (Offset.X * D2.Y - Offset.Y * D2.X) / Denominator;
			const double T2 = (Offset.X * D1.Y - Offset.Y * D1.X) / Denominator;
			const double Low = CrossMiddleFraction;
			const double High = 1.0 - CrossMiddleFraction;
			if (T1 < Low || T1 > High || T2 < Low || T2 > High) {
				return false;
			}
			OutPoint = First.A + D1 * T1;
			return true;
		}

		/** Integer cells of a grid CellSize wide, to find what's near a point without testing everything */
		FIntPoint GetCell(const FVector2D& Point, double CellSize) {
			return FIntPoint(FMath::FloorToInt32(Point.X / CellSize), FMath::FloorToInt32(Point.Y / CellSize));
		}

		/**
		 * Crosses among the lines: two at least 60 degrees apart crossing within the middle of both; each line in one cross
		 * at most. Their crossing points
		 */
		TArray<FVector2D> FindCrosses(const TArray<FMarkLine>& Lines) {
			TArray<FVector2D> Crosses;
			// Two lines of a cross have their middles within half the longer apart: filed by their middles in cells of a mark's size
			TMultiMap<FIntPoint, int32> LineIndicesByCell;
			for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex) {
				LineIndicesByCell.Add(GetCell((Lines[LineIndex].A + Lines[LineIndex].B) * 0.5, MaxLabelMarkMetres), LineIndex);
			}
			TBitArray<> UsedFlags(false, Lines.Num());
			TArray<int32> NearbyLineIndices;
			for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex) {
				if (UsedFlags[LineIndex]) {
					continue;
				}
				const FMarkLine& Line = Lines[LineIndex];
				const FVector2D U = (Line.B - Line.A).GetSafeNormal();
				const FIntPoint Cell = GetCell((Line.A + Line.B) * 0.5, MaxLabelMarkMetres);
				NearbyLineIndices.Reset();
				for (int32 DX = -1; DX <= 1; ++DX) {
					for (int32 DY = -1; DY <= 1; ++DY) {
						LineIndicesByCell.MultiFind(Cell + FIntPoint(DX, DY), NearbyLineIndices);
					}
				}
				NearbyLineIndices.Sort();	// the same cross whatever order the cells were looked in
				for (const int32 OtherIndex : NearbyLineIndices) {
					FVector2D Point;
					if (OtherIndex <= LineIndex || UsedFlags[OtherIndex]
						|| FMath::Abs(FVector2D::DotProduct(U, (Lines[OtherIndex].B - Lines[OtherIndex].A).GetSafeNormal())) > MaxCrossCosine
						|| !FindCrossing(Line, Lines[OtherIndex], Point)) {
						continue;
					}
					UsedFlags[LineIndex] = true;
					UsedFlags[OtherIndex] = true;
					Crosses.Add(Point);
					break;
				}
			}
			return Crosses;
		}

		/** What the Labels layers hold besides their texts, world metres: rectangles (spawn areas) and marks */
		struct FLabelPlaces {
			TArray<FWallBox> Rectangles;
			TArray<FVector2D> Marks;
		};

		FLabelPlaces FindLabelPlaces(const FDxfDrawing& Drawing, const FDxfSettings& Settings, const FToWorld& ToWorld) {
			FLabelPlaces Places;
			for (const int32 ShapeIndex : GetRoleShapeIndices(Drawing, Settings, EDxfLayerRole::Labels)) {
				const FDxfShape& Shape = Drawing.Shapes[ShapeIndex];
				const FBox2D Bounds(Shape.Points);
				if (Bounds.GetSize().GetMax() * ToWorld.MetresPerUnit <= MaxLabelMarkMetres) {
					Places.Marks.Add(ToWorld(Bounds.GetCenter()));	// a circle or a dot
					continue;
				}
				FWallBox Rectangle;
				if (GetRectangleBox(Shape.Points, ToWorld.Origin, ToWorld.MetresPerUnit, Rectangle)) {
					Places.Rectangles.Add(Rectangle);
				}
			}
			TArray<FMarkLine> Lines;
			for (const int32 SegmentIndex : GetRoleSegmentIndices(Drawing, Settings, EDxfLayerRole::Labels)) {
				const FDxfSegment& Segment = Drawing.Segments[SegmentIndex];
				const double Length = FVector2D::Distance(Segment.A, Segment.B) * ToWorld.MetresPerUnit;
				if (Length >= MinCrossLineMetres && Length <= MaxLabelMarkMetres) {
					Lines.Add({ ToWorld(Segment.A), ToWorld(Segment.B) });
				}
			}
			Places.Marks.Append(FindCrosses(Lines));
			return Places;
		}

		/** A label still to place: its text, name, kind and box, and whether it may be a view's title (its area's name) */
		struct FPendingLabel {
			int32 TextIndex = INDEX_NONE;
			FString Name;
			bool bSpawner = false;
			bool bMaybeTitle = false;
			FTurnedBox2D TextBox;
		};
	}

	bool ParseLabelText(const FString& Text, FString& OutName, bool& bOutSpawner) {
		TArray<FString> Words;
		Text.ParseIntoArrayWS(Words);
		bOutSpawner = false;
		OutName.Reset();
		if (Words.IsEmpty()) {
			return false;
		}
		FString First = Words[0];
		First.RemoveFromEnd(TEXT(":"));
		if (First.Equals(TEXT("SPAWN"), ESearchCase::IgnoreCase)) {
			bOutSpawner = true;
			Words.RemoveAt(0);
		}
		OutName = FString::Join(Words, TEXT(" "));
		return true;
	}

	FDxfLabelPointsResult BuildLabelPointsFromDxf(const FDxfDrawing& Drawing, const FDxfSettings& InSettings, TFunction<bool(const FVector2D&)> IsOnFloor,
		TConstArrayView<int32> SkippedTextIndices, int32 MaxPoints) {
		FDxfLabelPointsResult Result;
		FDxfSettings Settings = InSettings;
		Settings.Sanitize();
		TSet<FString> LabelLayerNames;	// FString keys ignore case, as CAD layer names do: a text's layer is a name
		for (const FDxfLayer& Layer : Drawing.Layers) {
			if (GetLayerRole(Settings, Layer.Name) == EDxfLayerRole::Labels) {
				LabelLayerNames.Add(Layer.Name);
			}
		}
		if (LabelLayerNames.IsEmpty()) {
			return Result;
		}
		const FToWorld ToWorld{ GetDxfOrigin(Drawing, Settings), GetMetresPerUnit(GetEffectiveUnits(Drawing, Settings)) };

		// The texts that are labels here, in the drawing's order
		TArray<FPendingLabel> PendingLabels;
		for (int32 TextIndex = 0; TextIndex < Drawing.Texts.Num(); ++TextIndex) {
			const FDxfText& Text = Drawing.Texts[TextIndex];
			const bool bHere = IsOnFloor ? IsOnFloor(Text.Position) : IsInKeepArea(Settings.KeepArea, Text.Position);
			if (!LabelLayerNames.Contains(Text.Layer) || !bHere || SkippedTextIndices.Contains(TextIndex)) {
				continue;
			}
			FPendingLabel PendingLabel;
			PendingLabel.TextIndex = TextIndex;
			if (!ParseLabelText(Text.Text, PendingLabel.Name, PendingLabel.bSpawner)) {
				continue;
			}
			if (PendingLabels.Num() >= MaxPoints) {
				Result.bTooMany = true;
				return Result;
			}
			PendingLabel.TextBox = GetTextBox(Text, Text.Text.TrimStartAndEnd(), ToWorld);
			// A waypoint named as an area whose box holds it: a view's title, unless a mark is left for it
			PendingLabel.bMaybeTitle = !PendingLabel.bSpawner && Settings.Areas.ContainsByPredicate([&](const FImportArea& Area) {
				return Area.Box.IsInsideOrOn(Text.Position) && Area.Name.TrimStartAndEnd().Equals(PendingLabel.Name, ESearchCase::IgnoreCase);
			});
			PendingLabels.Add(MoveTemp(PendingLabel));
		}
		if (PendingLabels.IsEmpty()) {
			return Result;
		}

		const FLabelPlaces Places = FindLabelPlaces(Drawing, Settings, ToWorld);
		// Spawners onto rectangles first (few of either: every pair looked at)
		TArray<FMatchCandidate> Candidates;
		for (int32 LabelIndex = 0; LabelIndex < PendingLabels.Num(); ++LabelIndex) {
			if (!PendingLabels[LabelIndex].bSpawner) {
				continue;
			}
			for (int32 RectangleIndex = 0; RectangleIndex < Places.Rectangles.Num(); ++RectangleIndex) {
				const double Distance = DistanceBetween(PendingLabels[LabelIndex].TextBox, FTurnedBox2D::FromWallBox(Places.Rectangles[RectangleIndex]));
				if (Distance <= LabelReachMetres) {
					Candidates.Add({ LabelIndex, RectangleIndex, Distance });
				}
			}
		}
		const TArray<int32> RectangleIndexPerLabel = MatchByLeastCostInGroups(PendingLabels.Num(), Places.Rectangles.Num(), Candidates);

		// The rest onto marks: marks filed in cells of the reach, each label looking in the cells round its text's box. Labels
		// that may be titles only get the marks the others leave: a title beside a label's cross doesn't take it
		TMultiMap<FIntPoint, int32> MarkIndicesByCell;
		for (int32 MarkIndex = 0; MarkIndex < Places.Marks.Num(); ++MarkIndex) {
			MarkIndicesByCell.Add(GetCell(Places.Marks[MarkIndex], LabelReachMetres), MarkIndex);
		}
		TArray<int32> MarkIndexPerLabel;
		MarkIndexPerLabel.Init(INDEX_NONE, PendingLabels.Num());
		TBitArray<> TakenMarkFlags(false, Places.Marks.Num());
		TArray<int32> NearbyMarkIndices;
		for (const bool bTitlesNow : { false, true }) {
			Candidates.Reset();
			for (int32 LabelIndex = 0; LabelIndex < PendingLabels.Num(); ++LabelIndex) {
				if (RectangleIndexPerLabel[LabelIndex] != INDEX_NONE || PendingLabels[LabelIndex].bMaybeTitle != bTitlesNow) {
					continue;
				}
				const FTurnedBox2D& TextBox = PendingLabels[LabelIndex].TextBox;
				const FBox2D Reach = TextBox.GetBounds().ExpandBy(LabelReachMetres);
				const FIntPoint MinCell = GetCell(Reach.Min, LabelReachMetres);
				const FIntPoint MaxCell = GetCell(Reach.Max, LabelReachMetres);
				NearbyMarkIndices.Reset();
				for (int32 X = MinCell.X; X <= MaxCell.X; ++X) {
					for (int32 Y = MinCell.Y; Y <= MaxCell.Y; ++Y) {
						MarkIndicesByCell.MultiFind(FIntPoint(X, Y), NearbyMarkIndices);
					}
				}
				for (const int32 MarkIndex : NearbyMarkIndices) {
					const double Distance = TextBox.DistanceTo(Places.Marks[MarkIndex]);
					if (!TakenMarkFlags[MarkIndex] && Distance <= LabelReachMetres) {
						Candidates.Add({ LabelIndex, MarkIndex, Distance });
					}
				}
			}
			const TArray<int32> Matched = MatchByLeastCostInGroups(PendingLabels.Num(), Places.Marks.Num(), Candidates);
			for (int32 LabelIndex = 0; LabelIndex < PendingLabels.Num(); ++LabelIndex) {
				if (Matched[LabelIndex] != INDEX_NONE) {
					MarkIndexPerLabel[LabelIndex] = Matched[LabelIndex];
					TakenMarkFlags[Matched[LabelIndex]] = true;
				}
			}
		}

		for (int32 LabelIndex = 0; LabelIndex < PendingLabels.Num(); ++LabelIndex) {
			const FPendingLabel& PendingLabel = PendingLabels[LabelIndex];
			const FDxfText& Text = Drawing.Texts[PendingLabel.TextIndex];
			const int32 RectangleIndex = RectangleIndexPerLabel[LabelIndex];
			const int32 MarkIndex = MarkIndexPerLabel[LabelIndex];
			// A view's title in its own box: named as the area round it, and no mark left for it
			if (PendingLabel.bMaybeTitle && MarkIndex == INDEX_NONE) {
				++Result.TitlesLeftOut;
				continue;
			}
			FDxfLabelPoint& Point = Result.Points.AddDefaulted_GetRef();
			Point.Name = PendingLabel.Name;
			Point.bSpawner = PendingLabel.bSpawner;
			Point.TextIndex = PendingLabel.TextIndex;
			if (Places.Rectangles.IsValidIndex(RectangleIndex)) {
				const FWallBox& Rectangle = Places.Rectangles[RectangleIndex];
				Point.Location = FVector(Rectangle.BottomCentre.X, Rectangle.BottomCentre.Y, 0.0);
				Point.Yaw = Rectangle.Yaw;
				const FVector2D Area(Rectangle.Size.X, Rectangle.Size.Y);
				Point.SpawnArea = FVector2D::Min(Area, FVector2D(MaxSpawnAreaMetres));
				Point.bSpawnAreaCut = Area.GetMax() > MaxSpawnAreaMetres;
			} else if (Places.Marks.IsValidIndex(MarkIndex)) {
				Point.Location = FVector(Places.Marks[MarkIndex], 0.0);
				Point.bOnMark = true;
			} else {
				Point.Location = FVector(ToWorld(Text.Position), 0.0);
			}
		}
		return Result;
	}

	TArray<FString> FindDuplicateLabelNames(TConstArrayView<FDxfLabelPoint> Points) {
		TArray<FString> Duplicates;
		TSet<FString> SpawnerNames;	// FString keys ignore case, as the waypoint names are found
		TSet<FString> WaypointNames;
		for (const FDxfLabelPoint& Point : Points) {
			if (Point.Name.IsEmpty()) {
				continue;
			}
			bool bAlreadyThere = false;
			(Point.bSpawner ? SpawnerNames : WaypointNames).Add(Point.Name, &bAlreadyThere);
			if (bAlreadyThere && !Duplicates.Contains(Point.Name)) {	// Contains ignores case too
				Duplicates.Add(Point.Name);
			}
		}
		return Duplicates;
	}

	double GetStandingHeight(TConstArrayView<FWallBox> Slabs, TConstArrayView<int32> SlabAreaIndices, const FVector2D& Point, int32 AreaIndex,
		double FloorHeight) {
		double Height = FloorHeight;
		double NearestGap = TNumericLimits<double>::Max();
		for (int32 SlabIndex = 0; SlabIndex < Slabs.Num(); ++SlabIndex) {
			const FWallBox& Slab = Slabs[SlabIndex];
			if (!SlabAreaIndices.IsValidIndex(SlabIndex) || SlabAreaIndices[SlabIndex] != AreaIndex || !Slab.IsOnFootprint(Point, LabelSlabMarginMetres)) {
				continue;
			}
			const double Top = Slab.BottomCentre.Z + Slab.Size.Z;
			if (FMath::Abs(Top - FloorHeight) < NearestGap) {
				NearestGap = FMath::Abs(Top - FloorHeight);
				Height = Top;
			}
		}
		return Height;
	}
}
