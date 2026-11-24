#include "DxfViews.h"

namespace {
	/** The title's words, upper case: runs of letters */
	TArray<FString> GetWords(const FString& Title) {
		TArray<FString> Words;
		FString Word;
		for (const TCHAR Char : Title.ToUpper()) {
			if (FChar::IsAlpha(Char)) {
				Word.AppendChar(Char);
			} else if (!Word.IsEmpty()) {
				Words.Add(MoveTemp(Word));
				Word.Reset();
			}
		}
		if (!Word.IsEmpty()) {
			Words.Add(MoveTemp(Word));
		}
		return Words;
	}

	bool HasAnyWord(const TArray<FString>& Words, TConstArrayView<const TCHAR*> Wanted) {
		for (const TCHAR* Each : Wanted) {
			if (Words.Contains(Each)) {
				return true;
			}
		}
		return false;
	}

	const TCHAR* const SideWords[] = { TEXT("SECTION"), TEXT("ELEVATION"), TEXT("SIDE"), TEXT("CROSS"), TEXT("SEC") };
	const TCHAR* const NotViewWords[] = { TEXT("LEGEND"), TEXT("KEY"), TEXT("NOTES"), TEXT("NOTE"), TEXT("TITLE") };
	const TCHAR* const TopWords[] = { TEXT("PLAN"), TEXT("LEVEL"), TEXT("FLOOR"), TEXT("CONCOURSE"), TEXT("PLATFORM") };

	/** A word saying what kind of view (or not a view) the text names */
	bool IsViewWordText(const FString& Text) {
		const TArray<FString> Words = GetWords(Text);
		return HasAnyWord(Words, SideWords) || HasAnyWord(Words, NotViewWords) || HasAnyWord(Words, TopWords);
	}

	/** Cells of the grid views are found on: at most this many on the longer side */
	constexpr int32 MaxGridCells = 1024;

	/** Views need at least this many lines, and this share of the largest view's */
	constexpr int32 MinViewLines = 20;
	constexpr double MinViewShare = 0.02;

	/**
	 * A title under a view is within this share of the view's height below it, or this many metres if that's more, and
	 * no further to either side than this share of its width
	 */
	constexpr double TitleBelowShare = 0.25;
	constexpr double TitleBelowMinMetres = 5.0;
	constexpr double TitleSideShare = 0.1;

	struct FViewGrid {
		FBox2D Bounds;
		double Cell = 1.0;
		int32 Width = 0;
		int32 Height = 0;

		FIntPoint CellOf(const FVector2D& P) const {
			return FIntPoint(FMath::Clamp(FMath::FloorToInt((P.X - Bounds.Min.X) / Cell), 0, Width - 1),
				FMath::Clamp(FMath::FloorToInt((P.Y - Bounds.Min.Y) / Cell), 0, Height - 1));
		}
		int32 IndexOf(const FIntPoint& C) const { return C.Y * Width + C.X; }
	};
}

namespace SiteImport {
	bool GuessAreaKind(const FString& Title, EImportAreaKind& OutKind) {
		const TArray<FString> Words = GetWords(Title);
		if (HasAnyWord(Words, NotViewWords)) {
			return false;
		}
		OutKind = HasAnyWord(Words, SideWords) ? EImportAreaKind::Side : EImportAreaKind::Top;
		return true;
	}

	TArray<FDxfViewGuess> FindDxfViews(const FDxfDrawing& Drawing, double MetresPerUnit, double GapMetres) {
		TArray<FDxfViewGuess> Views;
		const FBox2D Bounds = GetDxfOverviewBounds(Drawing);
		if (!Bounds.bIsValid || MetresPerUnit <= 0.0 || GapMetres <= 0.0) {
			return Views;
		}

		// 1. Mark the cells the lines pass through, on a grid of half the gap (coarser for a huge drawing)
		const double Gap = GapMetres / MetresPerUnit;
		FViewGrid Grid;
		Grid.Bounds = Bounds;
		Grid.Cell = FMath::Max(Gap * 0.5, Bounds.GetSize().GetMax() / MaxGridCells);
		Grid.Width = FMath::Max(1, FMath::FloorToInt(Bounds.GetSize().X / Grid.Cell) + 1);
		Grid.Height = FMath::Max(1, FMath::FloorToInt(Bounds.GetSize().Y / Grid.Cell) + 1);
		TBitArray<> Occupied(false, Grid.Width * Grid.Height);
		for (const FDxfSegment& Segment : Drawing.Segments) {
			if (!Bounds.IsInsideOrOn(Segment.A) || !Bounds.IsInsideOrOn(Segment.B)) {
				continue;	// a stray line GetDxfOverviewBounds left out
			}
			const int32 Steps = FMath::Max(1, FMath::CeilToInt(FVector2D::Distance(Segment.A, Segment.B) / (Grid.Cell * 0.5)));
			for (int32 Step = 0; Step <= Steps; ++Step) {
				Occupied[Grid.IndexOf(Grid.CellOf(FMath::Lerp(Segment.A, Segment.B, double(Step) / Steps)))] = true;
			}
		}

		// 2. Groups of marked cells closer than the gap to each other
		const int32 Reach = FMath::Max(1, FMath::CeilToInt(Gap / Grid.Cell));
		TArray<int32> Label;
		Label.Init(INDEX_NONE, Grid.Width * Grid.Height);
		int32 NumGroups = 0;
		TArray<int32> Stack;
		for (int32 Start = 0; Start < Label.Num(); ++Start) {
			if (!Occupied[Start] || Label[Start] != INDEX_NONE) {
				continue;
			}
			Label[Start] = NumGroups;
			Stack.Reset();
			Stack.Add(Start);
			while (!Stack.IsEmpty()) {
				const int32 Index = Stack.Pop(EAllowShrinking::No);
				const int32 X = Index % Grid.Width;
				const int32 Y = Index / Grid.Width;
				for (int32 NY = FMath::Max(0, Y - Reach); NY <= FMath::Min(Grid.Height - 1, Y + Reach); ++NY) {
					for (int32 NX = FMath::Max(0, X - Reach); NX <= FMath::Min(Grid.Width - 1, X + Reach); ++NX) {
						const int32 Neighbour = NY * Grid.Width + NX;
						if (Occupied[Neighbour] && Label[Neighbour] == INDEX_NONE) {
							Label[Neighbour] = NumGroups;
							Stack.Add(Neighbour);
						}
					}
				}
			}
			++NumGroups;
		}

		// 3. Each group's box round its lines (a line counts for the group of its first end, a cell always marked: its
		// middle may fall in a cell no sample marked), overlapping boxes merged
		TArray<FDxfViewGuess> Groups;
		Groups.SetNum(NumGroups);
		for (const FDxfSegment& Segment : Drawing.Segments) {
			if (!Bounds.IsInsideOrOn(Segment.A) || !Bounds.IsInsideOrOn(Segment.B)) {
				continue;
			}
			const int32 Group = Label[Grid.IndexOf(Grid.CellOf(Segment.A))];
			if (Group != INDEX_NONE) {
				Groups[Group].Box += Segment.A;
				Groups[Group].Box += Segment.B;
				++Groups[Group].NumLines;
			}
		}
		Groups.RemoveAll([](const FDxfViewGuess& View) { return View.NumLines == 0; });
		for (bool bMerged = true; bMerged;) {
			bMerged = false;
			for (int32 I = 0; I < Groups.Num() && !bMerged; ++I) {
				for (int32 J = I + 1; J < Groups.Num(); ++J) {
					if (Groups[I].Box.Intersect(Groups[J].Box)) {
						Groups[I].Box += Groups[J].Box;
						Groups[I].NumLines += Groups[J].NumLines;
						Groups.RemoveAtSwap(J);
						bMerged = true;
						break;
					}
				}
			}
		}
		int32 MostLines = 0;
		for (const FDxfViewGuess& View : Groups) {
			MostLines = FMath::Max(MostLines, View.NumLines);
		}
		const int32 MinLines = FMath::Max(MinViewLines, FMath::CeilToInt(MostLines * MinViewShare));
		Groups.RemoveAll([MinLines](const FDxfViewGuess& View) { return View.NumLines < MinLines; });

		// 4. Titles: a text inside a view is that view's (only a view-kind word makes it its title: room names aren't);
		// a text inside none can be the title of the view it lies just under
		const double BelowMin = TitleBelowMinMetres / MetresPerUnit;
		for (FDxfViewGuess& View : Groups) {
			const FVector2D Size = View.Box.GetSize();
			const double BelowReach = FMath::Max(Size.Y * TitleBelowShare, BelowMin);
			// Best: a view-kind word, then under the view (not inside it), then the taller text
			const FDxfText* Best = nullptr;
			TTuple<bool, bool, double> BestScore(false, false, -1.0);
			for (const FDxfText& Text : Drawing.Texts) {
				const bool bInside = View.Box.IsInsideOrOn(Text.Position);
				const bool bInOther = !bInside && Groups.ContainsByPredicate([&](const FDxfViewGuess& Other) {
					return &Other != &View && Other.Box.IsInsideOrOn(Text.Position);
				});
				const double Side = Size.X * TitleSideShare;
				const bool bBelow = !bInside && !bInOther && Text.Position.Y < View.Box.Min.Y && Text.Position.Y >= View.Box.Min.Y - BelowReach
					&& Text.Position.X >= View.Box.Min.X - Side && Text.Position.X <= View.Box.Max.X + Side;
				const bool bViewWord = IsViewWordText(Text.Text);
				if (!bBelow && !(bInside && bViewWord)) {
					continue;
				}
				const TTuple<bool, bool, double> Score(bViewWord, bBelow, Text.Height);
				if (!Best || BestScore < Score) {
					Best = &Text;
					BestScore = Score;
				}
			}
			if (Best) {
				View.Title = Best->Text;
			}
		}
		for (FDxfViewGuess& View : Groups) {
			EImportAreaKind Kind;
			if (GuessAreaKind(View.Title, Kind)) {
				View.Kind = Kind;
				Views.Add(MoveTemp(View));
			}
		}
		Views.Sort([](const FDxfViewGuess& A, const FDxfViewGuess& B) { return A.NumLines > B.NumLines; });
		return Views;
	}
}
