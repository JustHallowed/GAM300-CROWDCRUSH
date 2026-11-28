#include "SectionFit.h"

#include "DxfSource.h"
#include "SectionLines.h"

namespace {
	/** Where a shape or a line lies along a section (drawing units): from Start to End */
	struct FSpan {
		double Start = 0.0;
		double End = 0.0;

		double GetLength() const { return End - Start; }
	};

	/** A Floors shape with a floor, as the fit sees it: its box on its floor's true place (Shift applied), drawing units */
	struct FFitShape {
		/** Index into FDxfDrawing::Shapes (the fit's own index is into FFitContext::Shapes) */
		int32 DrawingShapeIndex = INDEX_NONE;
		FBox2D Bounds = FBox2D(ForceInit);
	};

	/** A line of a side area at one of its section levels (or several such lines joined end to end), drawing units */
	struct FLevelLine {
		int32 LevelIndex = INDEX_NONE;
		FSpan Span;
	};

	/** What fitting a drawing's side areas needs, worked out once: the sanitised settings, the units, the Floors shapes */
	struct FFitContext {
		FDxfSettings Settings;
		double MetresPerUnit = 0.0;
		TArray<FFitShape> Shapes;

		FFitContext(const FDxfDrawing& Drawing, const FDxfSettings& InSettings) : Settings(InSettings) {
			Settings.Sanitize();
			MetresPerUnit = SiteImport::GetMetresPerUnit(SiteImport::GetEffectiveUnits(Drawing, Settings));
			if (MetresPerUnit <= 0.0) {
				return;
			}
			for (const int32 DrawingShapeIndex : SiteImport::GetFloorsShapeIndices(Drawing, Settings)) {
				const FDxfShape& Shape = Drawing.Shapes[DrawingShapeIndex];
				const int32 FloorIndex = SiteImport::FindShapeFloor(Shape, Settings.Areas);
				if (FloorIndex != INDEX_NONE) {
					const FVector2D ShiftUnits = Settings.Areas[FloorIndex].Shift / MetresPerUnit;
					const FBox2D Bounds(Shape.Points);
					Shapes.Add({ DrawingShapeIndex, FBox2D(Bounds.Min + ShiftUnits, Bounds.Max + ShiftUnits) });
				}
			}
		}

		/** A side area with levels, in a drawing whose units are known */
		bool CanFitSideArea(int32 AreaIndex) const {
			return Settings.Areas.IsValidIndex(AreaIndex) && Settings.Areas[AreaIndex].Kind == EImportAreaKind::Side
				&& !Settings.Areas[AreaIndex].SectionLevels.IsEmpty() && MetresPerUnit > 0.0;
		}
	};

	/** A box's extent along a direction */
	FSpan GetSpan(const FBox2D& Box, ESectionDirection Direction) {
		switch (Direction) {
		case ESectionDirection::Right: return { Box.Min.X, Box.Max.X };
		case ESectionDirection::Left: return { -Box.Max.X, -Box.Min.X };
		case ESectionDirection::Up: return { Box.Min.Y, Box.Max.Y };
		case ESectionDirection::Down: return { -Box.Max.Y, -Box.Min.Y };
		default: return FSpan();
		}
	}

	/**
	 * The side area's lines at each of its levels, and runs of them that meet end to end (a slab's top drawn in pieces;
	 * the pieces stay too, as two slabs side by side at one height are drawn so)
	 */
	TArray<FLevelLine> GatherLevelLines(const FImportArea& Side, TConstArrayView<FSectionLine> Lines, double MetresPerUnit) {
		TArray<FLevelLine> LevelLines;
		const double SameLevelUnits = SiteImport::SameSectionLevelMetres / MetresPerUnit;
		const double JoinGapUnits = SiteImport::SectionLineJoinGapMetres / MetresPerUnit;
		for (int32 LevelIndex = 0; LevelIndex < Side.SectionLevels.Num(); ++LevelIndex) {
			const double Y = Side.SectionLevels[LevelIndex].Y;
			TArray<FLevelLine> AtLevel;
			for (const FSectionLine& Line : Lines) {
				if (FMath::Abs(Line.Y - Y) <= SameLevelUnits) {
					AtLevel.Add({ LevelIndex, { Line.MinX, Line.MaxX } });
				}
			}
			AtLevel.Sort([](const FLevelLine& A, const FLevelLine& B) { return A.Span.Start < B.Span.Start; });
			LevelLines.Append(AtLevel);
			for (int32 Start = 0; Start < AtLevel.Num();) {
				FLevelLine Run = AtLevel[Start];
				int32 End = Start + 1;
				while (End < AtLevel.Num() && AtLevel[End].Span.Start <= Run.Span.End + JoinGapUnits) {
					Run.Span.End = FMath::Max(Run.Span.End, AtLevel[End].Span.End);
					++End;
				}
				if (End - Start > 1) {
					LevelLines.Add(Run);
				}
				Start = End;
			}
		}
		return LevelLines;
	}

	bool MeetsLine(const FSpan& Shape, double Offset, const FLevelLine& Line, double ToleranceUnits) {
		return FMath::Abs(Shape.Start + Offset - Line.Span.Start) <= ToleranceUnits && FMath::Abs(Shape.End + Offset - Line.Span.End) <= ToleranceUnits;
	}

	int32 CountShapesMeetingLines(const FFitContext& Context, TConstArrayView<FLevelLine> LevelLines, ESectionDirection Direction, double Offset,
		double ToleranceUnits) {
		int32 Matched = 0;
		for (const FFitShape& Shape : Context.Shapes) {
			const FSpan Span = GetSpan(Shape.Bounds, Direction);
			if (LevelLines.ContainsByPredicate([&](const FLevelLine& Line) { return MeetsLine(Span, Offset, Line, ToleranceUnits); })) {
				++Matched;
			}
		}
		return Matched;
	}

	/** Voting along one direction: what was found, or why not */
	struct FDirectionFit {
		bool bFound = false;
		bool bTooManyPairs = false;
		double Offset = 0.0;
		int32 NumMatched = 0;
	};

	/** The offset under which most shapes meet a level line along one direction (voted, then counted) */
	FDirectionFit FitOffsetAlongDirection(const FFitContext& Context, TConstArrayView<FLevelLine> LevelLines, ESectionDirection Direction) {
		FDirectionFit Fit;
		if (static_cast<int64>(Context.Shapes.Num()) * LevelLines.Num() > SiteImport::MaxSectionFitPairs) {
			Fit.bTooManyPairs = true;
			return Fit;
		}
		const double ToleranceUnits = SiteImport::SectionMatchToleranceMetres / Context.MetresPerUnit;
		const double BinUnits = SiteImport::SectionOffsetBinMetres / Context.MetresPerUnit;
		// Both ends within the tolerance of a line's: its length within twice it
		const double MaxLengthDifferenceUnits = 2.0 * ToleranceUnits;
		struct FVote {
			int64 BinIndex;
			int32 FitShapeIndex;
			double Offset;
		};
		TArray<FVote> Votes;
		for (int32 FitShapeIndex = 0; FitShapeIndex < Context.Shapes.Num(); ++FitShapeIndex) {
			const FSpan Span = GetSpan(Context.Shapes[FitShapeIndex].Bounds, Direction);
			for (const FLevelLine& Line : LevelLines) {
				if (FMath::Abs(Span.GetLength() - Line.Span.GetLength()) <= MaxLengthDifferenceUnits) {
					const double Offset = Line.Span.Start - Span.Start;
					Votes.Add({ FMath::FloorToInt64(Offset / BinUnits), FitShapeIndex, Offset });
				}
			}
		}
		if (Votes.IsEmpty()) {
			return Fit;
		}
		Votes.Sort([](const FVote& A, const FVote& B) { return A.BinIndex != B.BinIndex ? A.BinIndex < B.BinIndex : A.FitShapeIndex < B.FitShapeIndex; });
		// Per bin: how many shapes voted for it (each once), and its votes
		struct FBin {
			int64 BinIndex;
			int32 NumShapes = 0;
			int32 FirstVote = 0;
			int32 NumVotes = 0;
		};
		TArray<FBin> Bins;
		for (int32 VoteIndex = 0; VoteIndex < Votes.Num(); ++VoteIndex) {
			const FVote& Vote = Votes[VoteIndex];
			if (Bins.IsEmpty() || Bins.Last().BinIndex != Vote.BinIndex) {
				Bins.Add({ Vote.BinIndex, 0, VoteIndex, 0 });
			}
			FBin& Bin = Bins.Last();
			if (Bin.NumVotes == 0 || Votes[VoteIndex - 1].FitShapeIndex != Vote.FitShapeIndex) {
				++Bin.NumShapes;
			}
			++Bin.NumVotes;
		}
		// A bin with its neighbours (an offset on a bin's edge splits its votes); the best few counted exactly
		auto IsNeighbour = [&Bins](int32 Index, int32 Other) {
			return Bins.IsValidIndex(Other) && FMath::Abs(Bins[Other].BinIndex - Bins[Index].BinIndex) <= 1;
		};
		auto WindowShapes = [&](int32 Index) {
			int32 Count = 0;
			for (int32 Other = Index - 1; Other <= Index + 1; ++Other) {
				Count += IsNeighbour(Index, Other) ? Bins[Other].NumShapes : 0;
			}
			return Count;
		};
		TArray<int32> Order;
		for (int32 Index = 0; Index < Bins.Num(); ++Index) {
			Order.Add(Index);
		}
		Order.Sort([&](int32 A, int32 B) { return WindowShapes(A) > WindowShapes(B); });
		constexpr int32 BinsCounted = 8;
		for (int32 Rank = 0; Rank < FMath::Min(BinsCounted, Order.Num()); ++Rank) {
			const int32 Index = Order[Rank];
			double Sum = 0.0;
			int32 Num = 0;
			for (int32 Other = Index - 1; Other <= Index + 1; ++Other) {
				if (!IsNeighbour(Index, Other)) {
					continue;
				}
				for (int32 VoteIndex = Bins[Other].FirstVote; VoteIndex < Bins[Other].FirstVote + Bins[Other].NumVotes; ++VoteIndex) {
					Sum += Votes[VoteIndex].Offset;
					++Num;
				}
			}
			const double Offset = Sum / Num;
			const int32 Matched = CountShapesMeetingLines(Context, LevelLines, Direction, Offset, ToleranceUnits);
			if (Matched > 0 && (!Fit.bFound || Matched > Fit.NumMatched || (Matched == Fit.NumMatched && FMath::Abs(Offset) < FMath::Abs(Fit.Offset)))) {
				Fit.bFound = true;
				Fit.Offset = Offset;
				Fit.NumMatched = Matched;
			}
		}
		return Fit;
	}

	FSectionFit FitSideArea(const FFitContext& Context, int32 SideAreaIndex, TConstArrayView<FLevelLine> LevelLines) {
		FSectionFit Fit;
		Fit.NumShapes = Context.Shapes.Num();
		const ESectionDirection Chosen = Context.Settings.Areas[SideAreaIndex].SectionDirection;
		bool bTied = false;
		for (const ESectionDirection Direction : SiteImport::AllSectionDirections) {
			if (Chosen != ESectionDirection::Auto && Direction != Chosen) {
				continue;
			}
			const FDirectionFit Along = FitOffsetAlongDirection(Context, LevelLines, Direction);
			Fit.bTooManyPairs |= Along.bTooManyPairs;
			if (!Along.bFound) {
				continue;
			}
			const bool bMore = !Fit.IsFound() || Along.NumMatched > Fit.NumMatched;
			const bool bAsMany = !bMore && Along.NumMatched == Fit.NumMatched;
			bTied = !bMore && (bTied || bAsMany);
			if (bMore || (bAsMany && FMath::Abs(Along.Offset) < FMath::Abs(Fit.Offset))) {
				Fit.Direction = Direction;
				Fit.Offset = Along.Offset;
				Fit.NumMatched = Along.NumMatched;
			}
		}
		if (Fit.bTooManyPairs) {
			FSectionFit TooMany;
			TooMany.NumShapes = Fit.NumShapes;
			TooMany.bTooManyPairs = true;
			return TooMany;
		}
		Fit.bAmbiguous = Fit.IsFound() && Chosen == ESectionDirection::Auto && (bTied || (Fit.NumMatched == 1 && Fit.NumShapes > 1));
		return Fit;
	}

	/** Twice the area a polygon encloses (shoelace), drawing units: only compared */
	double GetDoubleArea(TConstArrayView<FVector2D> Points) {
		double Area = 0.0;
		for (int32 Index = 0; Index < Points.Num(); ++Index) {
			const FVector2D& A = Points[Index];
			const FVector2D& B = Points[(Index + 1) % Points.Num()];
			Area += A.X * B.Y - B.X * A.Y;
		}
		return FMath::Abs(Area);
	}

	bool IsNearAny(double Height, TConstArrayView<double> Heights) {
		return Heights.ContainsByPredicate([Height](double Other) { return FMath::Abs(Other - Height) < SiteImport::SameHeightMetres; });
	}

	/** A height a section level could be at (drawing Y), and the length of line that suggested it */
	struct FLevelCandidate {
		double Y = 0.0;
		double Length = 0.0;
	};

	/** Most slabs followed up one on another when finding a level's top (a slab on a wall's top is two) */
	constexpr int32 MaxStackedSlabs = 4;

	/**
	 * Candidates closer than SameSectionLevelMetres are one, at the longest line's height (a slab's top beats the foot of
	 * an escalator a hair below it). The MaxLevels with the longest lines are kept, returned lowest first
	 */
	TArray<double> MergeLevelCandidates(TArray<FLevelCandidate> Candidates, double MetresPerUnit, int32 MaxLevels) {
		Candidates.Sort([](const FLevelCandidate& A, const FLevelCandidate& B) { return A.Length > B.Length; });
		const double SameLevelUnits = SiteImport::SameSectionLevelMetres / MetresPerUnit;
		TArray<double> Kept;
		for (const FLevelCandidate& Candidate : Candidates) {
			if (Kept.Num() >= MaxLevels) {
				break;
			}
			if (!Kept.ContainsByPredicate([&Candidate, SameLevelUnits](double Y) { return FMath::Abs(Y - Candidate.Y) <= SameLevelUnits; })) {
				Kept.Add(Candidate.Y);
			}
		}
		Kept.Sort();
		return Kept;
	}

	/** Makes Ys the side area's levels, the first its datum at 0 m */
	void SetSectionLevels(FImportArea& Side, TConstArrayView<double> Ys) {
		Side.SectionLevels.Reset();
		for (const double Y : Ys) {
			FSectionLevel Level;
			Level.Y = Y;
			Side.SectionLevels.Add(Level);
		}
		Side.DatumLevelIndex = 0;
		Side.DatumHeight = 0.0;
	}
}

namespace SiteImport {
	int32 FindShapeFloor(const FDxfShape& Shape, const TArray<FImportArea>& Areas) {
		if (Shape.Points.IsEmpty()) {
			return INDEX_NONE;
		}
		return FindFloorAt(FBox2D(Shape.Points).GetCenter(), Areas);
	}

	FSectionFit FitSectionDirection(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 SideAreaIndex, TConstArrayView<FSectionLine> Lines) {
		const FFitContext Context(Drawing, Settings);
		if (!Context.CanFitSideArea(SideAreaIndex)) {
			FSectionFit Fit;
			Fit.NumShapes = Context.Shapes.Num();
			return Fit;
		}
		return FitSideArea(Context, SideAreaIndex, GatherLevelLines(Context.Settings.Areas[SideAreaIndex], Lines, Context.MetresPerUnit));
	}

	FSectionFloorLevels FindSectionFloorLevels(const FDxfDrawing& Drawing, const FDxfSettings& Settings, int32 SideAreaIndex,
		TConstArrayView<FSectionLine> Lines) {
		FSectionFloorLevels FloorLevels;
		FDxfSettings TrialSettings = Settings;
		TrialSettings.Sanitize();
		const double MetresPerUnit = GetMetresPerUnit(GetEffectiveUnits(Drawing, TrialSettings));
		if (!TrialSettings.Areas.IsValidIndex(SideAreaIndex) || TrialSettings.Areas[SideAreaIndex].Kind != EImportAreaKind::Side || MetresPerUnit <= 0.0) {
			return FloorLevels;
		}
		// The top of the slab a line is the bottom of, followed up while that top is the bottom of another (a slab drawn on
		// a wall's top: the wall's top and the slab's bottom make a "slab" too, whose top would be taken for a floor).
		// Null: the line is no slab's bottom
		auto FindStackedSlabTopLine = [Lines, MetresPerUnit](const FSectionLine& Line) {
			const FSectionLine* Top = FindSlabTopLine(Lines, Line, MetresPerUnit);
			for (int32 Stacked = 1; Top && Stacked < MaxStackedSlabs; ++Stacked) {
				const FSectionLine* Above = FindSlabTopLine(Lines, *Top, MetresPerUnit);
				if (!Above) {
					break;
				}
				Top = Above;
			}
			return Top;
		};
		TArray<FLevelCandidate> SlabTops;
		TArray<FLevelCandidate> SingleLines;
		for (const FSectionLine& Line : Lines) {
			SingleLines.Add({ Line.Y, Line.GetLength() });
			if (const FSectionLine* Top = FindStackedSlabTopLine(Line)) {
				SlabTops.Add({ Top->Y, Line.GetLength() });
			}
		}
		// The candidates a Floors shape meets under the fit they give (only this side area's: the others get no lines)
		auto KeepLevelsShapesMeet = [&](TConstArrayView<double> Ys) {
			SetSectionLevels(TrialSettings.Areas[SideAreaIndex], Ys);
			const FShapeLevelMatches Matches = MatchShapesToLevels(Drawing, TrialSettings,
				[SideAreaIndex, Lines](int32 Index) { return Index == SideAreaIndex ? Lines : TConstArrayView<FSectionLine>(); });
			TSet<int32> Met;
			for (const TPair<int32, TArray<FShapeLevelMatch>>& Shape : Matches) {
				for (const FShapeLevelMatch& Match : Shape.Value) {
					if (Match.Level.SideAreaIndex == SideAreaIndex) {
						Met.Add(Match.Level.LevelIndex);
					}
				}
			}
			TArray<double> Kept;
			for (int32 Index = 0; Index < Ys.Num(); ++Index) {
				if (Met.Contains(Index)) {
					Kept.Add(Ys[Index]);
				}
			}
			return Kept;
		};
		FloorLevels.Ys = KeepLevelsShapesMeet(MergeLevelCandidates(SlabTops, MetresPerUnit, MaxSectionLevels));
		if (FloorLevels.Ys.IsEmpty()) {
			FloorLevels.Ys = KeepLevelsShapesMeet(MergeLevelCandidates(SingleLines, MetresPerUnit, MaxSectionLevels));
			if (!FloorLevels.Ys.IsEmpty()) {
				FloorLevels.bFromSlabs = false;
			}
		}
		return FloorLevels;
	}

	FShapeLevelMatches MatchShapesToLevels(const FDxfDrawing& Drawing, const FDxfSettings& Settings,
		TFunctionRef<TConstArrayView<FSectionLine>(int32 SideAreaIndex)> GetLines) {
		FShapeLevelMatches Matches;
		const FFitContext Context(Drawing, Settings);
		if (Context.Shapes.IsEmpty()) {
			return Matches;	// also when the units aren't known
		}
		const double ToleranceUnits = SectionMatchToleranceMetres / Context.MetresPerUnit;
		for (int32 SideAreaIndex = 0; SideAreaIndex < Context.Settings.Areas.Num(); ++SideAreaIndex) {
			if (!Context.CanFitSideArea(SideAreaIndex)) {
				continue;
			}
			const FImportArea& Side = Context.Settings.Areas[SideAreaIndex];
			const TArray<FLevelLine> LevelLines = GatherLevelLines(Side, GetLines(SideAreaIndex), Context.MetresPerUnit);
			const FSectionFit Fit = FitSideArea(Context, SideAreaIndex, LevelLines);
			if (!Fit.IsFound()) {
				continue;
			}
			for (const FFitShape& Shape : Context.Shapes) {
				const FSpan Span = GetSpan(Shape.Bounds, Fit.Direction);
				for (const FLevelLine& Line : LevelLines) {
					if (!MeetsLine(Span, Fit.Offset, Line, ToleranceUnits)) {
						continue;
					}
					FSectionLevelLink Level;
					Level.SideAreaIndex = SideAreaIndex;
					Level.LevelIndex = Line.LevelIndex;
					TArray<FShapeLevelMatch>& ShapeMatches = Matches.FindOrAdd(Shape.DrawingShapeIndex);
					if (!ShapeMatches.ContainsByPredicate([&Level](const FShapeLevelMatch& Match) { return Match.Level == Level; })) {
						ShapeMatches.Add({ Level, GetSectionLevelHeight(Side, Line.LevelIndex, Context.MetresPerUnit) });
					}
				}
			}
		}
		return Matches;
	}

	const FShapeLevelMatch* PickShapeLevel(TConstArrayView<FShapeLevelMatch> Matches, double FloorHeight, TConstArrayView<double> OtherFloorHeights) {
		const FShapeLevelMatch* Nearest = nullptr;
		for (const FShapeLevelMatch& Match : Matches) {
			const bool bOwnHeight = FMath::Abs(Match.Height - FloorHeight) < SameHeightMetres;
			if (!bOwnHeight && IsNearAny(Match.Height, OtherFloorHeights)) {
				continue;	// another floor's: its outline, not a landing on this one
			}
			if (!Nearest || FMath::Abs(Match.Height - FloorHeight) < FMath::Abs(Nearest->Height - FloorHeight)) {
				Nearest = &Match;
			}
		}
		return Nearest;
	}

	FSectionLevelLink FindLargestShapeLevel(const FDxfDrawing& Drawing, const FDxfSettings& Settings, const FShapeLevelMatches& Matches,
		int32 TopAreaIndex, TConstArrayView<FSectionLevelLink> TakenLevels, TConstArrayView<double> TakenHeights) {
		if (!Settings.Areas.IsValidIndex(TopAreaIndex) || Settings.Areas[TopAreaIndex].Kind != EImportAreaKind::Top) {
			return FSectionLevelLink();
		}
		int32 Largest = INDEX_NONE;
		double LargestArea = 0.0;
		for (const int32 DrawingShapeIndex : GetFloorsShapeIndices(Drawing, Settings)) {
			const FDxfShape& Shape = Drawing.Shapes[DrawingShapeIndex];
			const double Area = GetDoubleArea(Shape.Points);
			if (FindShapeFloor(Shape, Settings.Areas) == TopAreaIndex && Area > LargestArea) {
				Largest = DrawingShapeIndex;
				LargestArea = Area;
			}
		}
		const TArray<FShapeLevelMatch>* LargestMatches = Matches.Find(Largest);
		if (!LargestMatches) {
			return FSectionLevelLink();
		}
		FSectionLevelLink Found;
		int32 NumFree = 0;
		for (const FShapeLevelMatch& Match : *LargestMatches) {
			if (!TakenLevels.Contains(Match.Level) && !IsNearAny(Match.Height, TakenHeights)) {
				Found = Match.Level;
				++NumFree;
			}
		}
		return NumFree == 1 ? Found : FSectionLevelLink();
	}
}
