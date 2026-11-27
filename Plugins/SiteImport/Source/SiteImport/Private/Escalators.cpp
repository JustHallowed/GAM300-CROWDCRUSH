#include "Escalators.h"
#include "ImportArea.h"
#include "OccupancyGrid.h"

namespace SiteImport {
	namespace {
		FVector2D GetCentre(const FWallBox& Box) {
			return FVector2D(Box.BottomCentre.X, Box.BottomCentre.Y);
		}

		double GetPolygonArea(TConstArrayView<FVector2D> Points) {
			double TwiceArea = 0.0;
			for (int32 Index = 0, Previous = Points.Num() - 1; Index < Points.Num(); Previous = Index++) {
				TwiceArea += FVector2D::CrossProduct(Points[Previous], Points[Index]);
			}
			return FMath::Abs(TwiceArea) * 0.5;
		}

		/** The area two convex counter-clockwise outlines share (Sutherland-Hodgman: the first cut by each edge of the second) */
		double GetOverlapArea(const TArray<FVector2D>& Subject, const TArray<FVector2D>& Clip) {
			TArray<FVector2D> Kept = Subject;
			TArray<FVector2D> Input;
			for (int32 Edge = 0; Edge < Clip.Num() && !Kept.IsEmpty(); ++Edge) {
				const FVector2D A = Clip[Edge];
				const FVector2D B = Clip[(Edge + 1) % Clip.Num()];
				auto Side = [&A, &B](const FVector2D& P) { return FVector2D::CrossProduct(B - A, P - A); };
				Input = MoveTemp(Kept);
				Kept.Reset();
				for (int32 Index = 0; Index < Input.Num(); ++Index) {
					const FVector2D& Current = Input[Index];
					const FVector2D& Next = Input[(Index + 1) % Input.Num()];
					const double CurrentSide = Side(Current);
					const double NextSide = Side(Next);
					if (CurrentSide >= 0.0) {
						Kept.Add(Current);
					}
					if ((CurrentSide >= 0.0) != (NextSide >= 0.0)) {
						Kept.Add(Current + (Next - Current) * (CurrentSide / (CurrentSide - NextSide)));
					}
				}
			}
			return Kept.Num() >= 3 ? GetPolygonArea(Kept) : 0.0;
		}

		/** The slab a surface FindSurfacesAt found is on (INDEX_NONE: the level's floor), and how far its footprint is from the point (0 on it) */
		struct FSurfaceSlab {
			int32 SlabIndex = INDEX_NONE;
			double GapMetres = 0.0;
		};

		/** What the surfaces at a point say, about an escalator's floor's height F */
		struct FSurfacesAt {
			/** The lowest surface more than MinEscalatorRiseMetres above F, and the highest that far below it; and the slab of each */
			TOptional<double> LowestAbove;
			TOptional<double> HighestBelow;
			FSurfaceSlab LowestAboveSlab;
			FSurfaceSlab HighestBelowSlab;

			/** A surface at F (within MinEscalatorRiseMetres) */
			bool bAtFloor = false;

			/** Every surface's height there */
			TArray<double> Heights;

			/** Whether one of them is at Height (within MinEscalatorRiseMetres) */
			bool Meets(double Height) const {
				return Heights.ContainsByPredicate([Height](double Other) { return FMath::Abs(Other - Height) <= MinEscalatorRiseMetres; });
			}
		};

		/**
		 * Whether the slab meets the point (a landing's middle; within EscalatorSlabReachMetres), or any point up to
		 * ProbeMetres from it along Outward. The points are the reach apart, so the footprints grown by it that they're
		 * tested against overlap and no slab between two of them is missed
		 */
		bool SlabMeetsLandingAlong(const FWallBox& Slab, const FVector2D& Point, const FVector2D& Outward, double ProbeMetres) {
			for (double Offset = 0.0;; Offset += EscalatorSlabReachMetres) {
				if (Slab.IsOnFootprint(Point + Outward * FMath::Min(Offset, ProbeMetres), EscalatorSlabReachMetres)) {
					return true;
				}
				if (Offset >= ProbeMetres) {
					return false;
				}
			}
		}

		/**
		 * The surfaces at a point: the slabs that meet it (or, with ProbeMetres, a point up to that far from it along
		 * Outward: SlabMeetsLandingAlong), each with its slab and how far that slab's footprint is from the point
		 */
		FSurfacesAt FindSurfacesAt(const FVector2D& Point, const FVector2D& Outward, double ProbeMetres, double FloorHeight, TConstArrayView<FWallBox> Slabs) {
			FSurfacesAt Out;
			auto Add = [&Out, FloorHeight](double Height, const FSurfaceSlab& Slab) {
				Out.Heights.Add(Height);
				// Kept if it's the new lowest (highest), or at the kept height (within SameHeightMetres) and nearer
				auto Keep = [Height, &Slab](TOptional<double>& Kept, FSurfaceSlab& KeptSlab, bool bNewExtreme) {
					const bool bSameHeight = Kept.IsSet() && FMath::IsNearlyEqual(Kept.GetValue(), Height, SameHeightMetres);
					if (!Kept.IsSet() || (bSameHeight ? Slab.GapMetres < KeptSlab.GapMetres : bNewExtreme)) {
						Kept = Height;
						KeptSlab = Slab;
					}
				};
				if (Height > FloorHeight + MinEscalatorRiseMetres) {
					Keep(Out.LowestAbove, Out.LowestAboveSlab, Out.LowestAbove.IsSet() && Height < Out.LowestAbove.GetValue());
				} else if (Height < FloorHeight - MinEscalatorRiseMetres) {
					Keep(Out.HighestBelow, Out.HighestBelowSlab, Out.HighestBelow.IsSet() && Height > Out.HighestBelow.GetValue());
				} else {
					Out.bAtFloor = true;
				}
			};
			// The level's floor, everywhere; not over a floor below it (a basement would always see it above)
			if (FloorHeight >= -MinEscalatorRiseMetres) {
				Add(0.0, FSurfaceSlab());
			}
			for (int32 SlabIndex = 0; SlabIndex < Slabs.Num(); ++SlabIndex) {
				const FWallBox& Slab = Slabs[SlabIndex];
				if (SlabMeetsLandingAlong(Slab, Point, Outward, ProbeMetres)) {
					Add(Slab.BottomCentre.Z + Slab.Size.Z, { SlabIndex, Slab.GetDistanceToFootprint(Point) });
				}
			}
			return Out;
		}

		/** How one escalator is settled */
		struct FEscalatorResolution {
			/** Its top is its second end (along its X), not its first */
			bool bTopAtSecondEnd = true;
			bool bDirectionKnown = false;
			double FootHeight = 0.0;
			double Rise = 0.0;

			/** At its first and second end: its landing's surfaces */
			FSurfacesAt Landings[2];

			/** The slab whose surface settled it (and how far it is from its landing's middle) */
			FSurfaceSlab SettlingSlab;

			double GetTopHeight() const { return FootHeight + Rise; }
		};

		/**
		 * Which end is the escalator's top by the surfaces at its ends (Up and Down of ResolveEscalators); not known if they
		 * don't tell. ProbeMetres: how far past each landing's middle, along the escalator outwards, its surfaces are looked for too
		 */
		FEscalatorResolution SettleByEnds(const FWallBox& Box, TConstArrayView<FWallBox> Slabs, double ProbeMetres) {
			const double FloorHeight = Box.BottomCentre.Z;
			FEscalatorResolution Resolution;
			Resolution.FootHeight = FloorHeight;
			const FVector2D Centre = GetCentre(Box);
			const FVector2D Direction = Box.GetDirection();
			const double ToLanding = FMath::Max(Box.Size.X * 0.5 - EscalatorLandingMetres * 0.5, 0.0);
			const double ToRun = FMath::Max(Box.Size.X * 0.5 - EscalatorLandingMetres - EscalatorRunSampleMetres, 0.0);
			FSurfacesAt Runs[2];
			for (int32 End = 0; End < 2; ++End) {
				const double Sign = End == 0 ? -1.0 : 1.0;
				Resolution.Landings[End] = FindSurfacesAt(Centre + Direction * (Sign * ToLanding), Direction * Sign, ProbeMetres, FloorHeight, Slabs);
				Runs[End] = FindSurfacesAt(Centre + Direction * (Sign * ToRun), Direction * Sign, 0.0, FloorHeight, Slabs);
			}
			const FSurfacesAt& First = Resolution.Landings[0];
			const FSurfacesAt& Second = Resolution.Landings[1];
			// An end whose landing meets a higher floor that the run beside it doesn't: that floor's edge
			auto IsUpperEdge = [&](int32 End) {
				const FSurfacesAt& Landing = Resolution.Landings[End];
				return Landing.LowestAbove.IsSet() && !Runs[End].Meets(Landing.LowestAbove.GetValue());
			};
			int32 TopEnd = INDEX_NONE;
			if (First.LowestAbove.IsSet() != Second.LowestAbove.IsSet()) {
				TopEnd = Second.LowestAbove.IsSet() ? 1 : 0;
			} else if (First.LowestAbove.IsSet() && IsUpperEdge(0) != IsUpperEdge(1)) {
				TopEnd = IsUpperEdge(1) ? 1 : 0;
			}
			if (TopEnd != INDEX_NONE) {
				Resolution.bDirectionKnown = true;
				Resolution.bTopAtSecondEnd = TopEnd == 1;
				Resolution.Rise = Resolution.Landings[TopEnd].LowestAbove.GetValue() - FloorHeight;
				Resolution.SettlingSlab = Resolution.Landings[TopEnd].LowestAboveSlab;
				return Resolution;
			}
			if (!First.LowestAbove.IsSet() && FloorHeight > MinEscalatorRiseMetres && First.bAtFloor != Second.bAtFloor) {
				// Drawn on the upper plan: down from its own floor's edge into its well
				const FSurfacesAt& Foot = First.bAtFloor ? Second : First;
				if (Foot.HighestBelow.IsSet()) {
					Resolution.bDirectionKnown = true;
					Resolution.bTopAtSecondEnd = Second.bAtFloor;
					Resolution.FootHeight = Foot.HighestBelow.GetValue();
					Resolution.Rise = FloorHeight - Resolution.FootHeight;
					Resolution.SettlingSlab = Foot.HighestBelowSlab;
				}
			}
			return Resolution;
		}

		/** A guess for an escalator its ends didn't settle: up from its first end (both ends higher: to the lower), to the floor above or by TopFloorRise */
		void GuessDirection(FEscalatorResolution& Resolution, double FloorHeight, TConstArrayView<double> FloorHeights, double TopFloorRise) {
			const FSurfacesAt& First = Resolution.Landings[0];
			const FSurfacesAt& Second = Resolution.Landings[1];
			Resolution.FootHeight = FloorHeight;
			if (First.LowestAbove.IsSet() && Second.LowestAbove.IsSet()) {
				Resolution.bTopAtSecondEnd = Second.LowestAbove.GetValue() <= First.LowestAbove.GetValue();
				Resolution.Rise = FMath::Min(First.LowestAbove.GetValue(), Second.LowestAbove.GetValue()) - FloorHeight;
				return;
			}
			Resolution.bTopAtSecondEnd = true;
			Resolution.Rise = TopFloorRise;
			double NextFloorHeight = TNumericLimits<double>::Max();
			for (const double Height : FloorHeights) {
				if (Height > FloorHeight + MinEscalatorRiseMetres) {
					NextFloorHeight = FMath::Min(NextFloorHeight, Height);
				}
			}
			if (NextFloorHeight < TNumericLimits<double>::Max()) {
				Resolution.Rise = NextFloorHeight - FloorHeight;
			}
		}

		/**
		 * Whether the escalator on the higher floor (Upper) is the same flight as the one on the lower (Lower), drawn on
		 * both plans: its ends told nothing, or it has the same foot (and, if both were settled, the same top). One going on
		 * up from its own floor is another flight
		 */
		bool IsSameFlight(const FEscalatorResolution& Upper, const FEscalatorResolution& Lower) {
			return !Upper.bDirectionKnown || (FMath::Abs(Upper.FootHeight - Lower.FootHeight) <= MinEscalatorRiseMetres
				&& (!Lower.bDirectionKnown || FMath::Abs(Upper.GetTopHeight() - Lower.GetTopHeight()) <= MinEscalatorRiseMetres));
		}

		/**
		 * Which escalators (by their place in EscalatorIndices) are left out as the same escalator as another: on a higher
		 * floor's plan, the same flight (IsSameFlight); on the same floor, the smaller of two (a step band drawn inside the
		 * outline). A copy's UP / DN label goes to the one kept if that had none
		 */
		TArray<bool> LeaveOutDuplicates(TArray<FDxfObject>& Objects, const TArray<int32>& ObjectAreaIndices, const TArray<int32>& EscalatorIndices,
			const TArray<FEscalatorResolution>& Resolutions, FEscalatorResolveCounts& Counts) {
			const int32 NumEscalators = EscalatorIndices.Num();
			TArray<bool> LeftOutFlags;
			LeftOutFlags.Init(false, NumEscalators);
			TArray<TArray<FVector2D>> Footprints;
			TArray<double> FootprintAreas, HalfDiagonals;
			for (const int32 ObjectIndex : EscalatorIndices) {
				const FWallBox& Box = Objects[ObjectIndex].Box;
				Footprints.Add(Box.GetFootprintCorners());
				FootprintAreas.Add(GetPolygonArea(Footprints.Last()));
				HalfDiagonals.Add(FVector2D(Box.Size.X, Box.Size.Y).Size() * 0.5);
			}
			auto AreaIndexOf = [&ObjectAreaIndices](int32 ObjectIndex) { return ObjectAreaIndices.IsValidIndex(ObjectIndex) ? ObjectAreaIndices[ObjectIndex] : INDEX_NONE; };
			auto LeaveOut = [&](int32 DroppedIndex, int32 KeptIndex) {
				LeftOutFlags[DroppedIndex] = true;
				FDxfObject& KeptObject = Objects[EscalatorIndices[KeptIndex]];
				const FDxfObject& DroppedObject = Objects[EscalatorIndices[DroppedIndex]];
				if (!KeptObject.bRunsDownFromText && DroppedObject.bRunsDownFromText) {
					KeptObject.bRunsDown = DroppedObject.bRunsDown;
					KeptObject.bRunsDownFromText = true;
				}
			};
			for (int32 A = 0; A < NumEscalators; ++A) {
				for (int32 B = A + 1; B < NumEscalators && !LeftOutFlags[A]; ++B) {
					const FWallBox& BoxA = Objects[EscalatorIndices[A]].Box;
					const FWallBox& BoxB = Objects[EscalatorIndices[B]].Box;
					// Far apart: no need to clip them
					if (LeftOutFlags[B] || FVector2D::Distance(GetCentre(BoxA), GetCentre(BoxB)) > HalfDiagonals[A] + HalfDiagonals[B]) {
						continue;
					}
					const double SmallerFootprintArea = FMath::Min(FootprintAreas[A], FootprintAreas[B]);
					if (SmallerFootprintArea <= 0.0 || GetOverlapArea(Footprints[A], Footprints[B]) <= SmallerFootprintArea * EscalatorCopyOverlap) {
						continue;
					}
					const double HeightA = BoxA.BottomCentre.Z;
					const double HeightB = BoxB.BottomCentre.Z;
					if (AreaIndexOf(EscalatorIndices[A]) == AreaIndexOf(EscalatorIndices[B]) || FMath::Abs(HeightA - HeightB) <= MinEscalatorRiseMetres) {
						// On one floor: the smaller lies mostly inside the larger
						const bool bASmaller = FootprintAreas[A] < FootprintAreas[B];
						LeaveOut(bASmaller ? A : B, bASmaller ? B : A);
						++Counts.InnerOutlinesLeftOut;
						continue;
					}
					const int32 UpperIndex = HeightA > HeightB ? A : B;
					const int32 LowerIndex = UpperIndex == A ? B : A;
					if (IsSameFlight(Resolutions[UpperIndex], Resolutions[LowerIndex])) {
						LeaveOut(UpperIndex, LowerIndex);
						++Counts.CopiesLeftOut;
					}
				}
			}
			return LeftOutFlags;
		}

		/** The escalator's Box made its settled one: its X from its foot to its top, at its foot's height, its rise */
		void ApplyResolution(FWallBox& Box, const FEscalatorResolution& Resolution) {
			if (!Resolution.bTopAtSecondEnd) {
				Box.Yaw = FRotator::NormalizeAxis(Box.Yaw + 180.0);
			}
			Box.BottomCentre.Z = Resolution.FootHeight;
			Box.Size.Z = Resolution.Rise;
		}
	}

	double GetFootprintArea(const FWallBox& Box) {
		return GetPolygonArea(Box.GetFootprintCorners());
	}

	double GetFootprintOverlapArea(const FWallBox& A, const FWallBox& B) {
		return GetOverlapArea(A.GetFootprintCorners(), B.GetFootprintCorners());
	}

	FEscalatorResolveCounts ResolveEscalators(TArray<FDxfObject>& Objects, TArray<int32>& ObjectAreaIndices, TConstArrayView<FWallBox> Slabs,
		TConstArrayView<double> FloorHeights, double TopFloorRise) {
		FEscalatorResolveCounts Counts;
		TArray<int32> EscalatorIndices;
		for (int32 Index = 0; Index < Objects.Num(); ++Index) {
			if (Objects[Index].Role == EDxfLayerRole::Escalators) {
				EscalatorIndices.Add(Index);
			}
		}
		if (EscalatorIndices.IsEmpty()) {
			return Counts;
		}
		TArray<FEscalatorResolution> Resolutions;
		for (const int32 ObjectIndex : EscalatorIndices) {
			Resolutions.Add(SettleByEnds(Objects[ObjectIndex].Box, Slabs, 0.0));
		}
		// Copies are told by what the ends meet, as they're drawn: one the second look settled would no longer be a copy
		const TArray<bool> LeftOutFlags = LeaveOutDuplicates(Objects, ObjectAreaIndices, EscalatorIndices, Resolutions, Counts);
		for (int32 EscalatorIndex = 0; EscalatorIndex < EscalatorIndices.Num(); ++EscalatorIndex) {
			if (LeftOutFlags[EscalatorIndex]) {
				continue;
			}
			FDxfObject& Escalator = Objects[EscalatorIndices[EscalatorIndex]];
			FEscalatorResolution& Resolution = Resolutions[EscalatorIndex];
			if (!Resolution.bDirectionKnown) {
				// A floor its landing only comes near, past its end (the floors' shifts a little off)
				FEscalatorResolution ProbedResolution = SettleByEnds(Escalator.Box, Slabs, EscalatorLandingProbeMetres);
				if (ProbedResolution.bDirectionKnown) {
					Resolution = MoveTemp(ProbedResolution);
					const FSurfaceSlab& Settling = Resolution.SettlingSlab;
					if (Settling.GapMetres > EscalatorSlabReachMetres) {
						Escalator.SettledGapMetres = Settling.GapMetres;
						Counts.GapSlabIndices.Add(Settling.SlabIndex);
						Counts.MaxGapMetres = FMath::Max(Counts.MaxGapMetres, Settling.GapMetres);
					}
				}
			}
			if (!Resolution.bDirectionKnown) {
				++Counts.DirectionGuesses;
				Escalator.bDirectionUnknown = true;
				GuessDirection(Resolution, Escalator.Box.BottomCentre.Z, FloorHeights, TopFloorRise);
			}
			ApplyResolution(Escalator.Box, Resolution);
		}
		for (int32 EscalatorIndex = EscalatorIndices.Num() - 1; EscalatorIndex >= 0; --EscalatorIndex) {
			if (LeftOutFlags[EscalatorIndex]) {
				Objects.RemoveAt(EscalatorIndices[EscalatorIndex]);
				if (ObjectAreaIndices.IsValidIndex(EscalatorIndices[EscalatorIndex])) {
					ObjectAreaIndices.RemoveAt(EscalatorIndices[EscalatorIndex]);
				}
			}
		}
		return Counts;
	}

	namespace {
		/** A rectangle in a slab's frame: metres from its middle along its own X and Y */
		struct FSlabRect {
			FVector2D Min = FVector2D::ZeroVector;
			FVector2D Max = FVector2D::ZeroVector;

			FVector2D GetSize() const { return Max - Min; }
		};

		/** Overlaps narrower than this (metres) don't count: slabs and wells only touching */
		constexpr double MinWellOverlapMetres = 0.001;

		bool Overlaps(const FSlabRect& A, const FSlabRect& B) {
			return FMath::Min(A.Max.X, B.Max.X) - FMath::Max(A.Min.X, B.Min.X) > MinWellOverlapMetres
				&& FMath::Min(A.Max.Y, B.Max.Y) - FMath::Max(A.Min.Y, B.Min.Y) > MinWellOverlapMetres;
		}

		/**
		 * Piece less Hole, as up to four bands round it (whole across, below and above it; beside it between those);
		 * Piece itself if they don't overlap. Whether they did
		 */
		bool SubtractRect(const FSlabRect& Piece, const FSlabRect& Hole, TArray<FSlabRect>& Out) {
			if (!Overlaps(Piece, Hole)) {
				Out.Add(Piece);
				return false;
			}
			const FVector2D HoleMin = FVector2D::Max(Hole.Min, Piece.Min);
			const FVector2D HoleMax = FVector2D::Min(Hole.Max, Piece.Max);
			if (HoleMin.Y > Piece.Min.Y) {
				Out.Add({ Piece.Min, FVector2D(Piece.Max.X, HoleMin.Y) });
			}
			if (HoleMax.Y < Piece.Max.Y) {
				Out.Add({ FVector2D(Piece.Min.X, HoleMax.Y), Piece.Max });
			}
			if (HoleMin.X > Piece.Min.X) {
				Out.Add({ FVector2D(Piece.Min.X, HoleMin.Y), FVector2D(HoleMin.X, HoleMax.Y) });
			}
			if (HoleMax.X < Piece.Max.X) {
				Out.Add({ FVector2D(HoleMax.X, HoleMin.Y), FVector2D(Piece.Max.X, HoleMax.Y) });
			}
			return true;
		}

		/** Most cells on a side of a turned well's grid: a larger one is cut on coarser cells */
		constexpr int32 MaxWellGridCells = 2000;

		/** A slab's frame: its middle and its own X and Y on world axes */
		struct FSlabFrame {
			FVector2D Centre;
			FVector2D U;
			FVector2D V;

			explicit FSlabFrame(const FWallBox& Slab) : Centre(GetCentre(Slab)), U(Slab.GetDirection()), V(-U.Y, U.X) {}

			FVector2D ToLocal(const FVector2D& World) const {
				const FVector2D Offset = World - Centre;
				return FVector2D(FVector2D::DotProduct(Offset, U), FVector2D::DotProduct(Offset, V));
			}

			FVector2D ToWorld(const FVector2D& Local) const { return Centre + U * Local.X + V * Local.Y; }

			/** A box's footprint's bounds in this frame: the box itself when it's turned the same way */
			FSlabRect GetLocalBounds(const FWallBox& Box) const {
				FSlabRect Bounds{ FVector2D(TNumericLimits<double>::Max()), FVector2D(TNumericLimits<double>::Lowest()) };
				for (const FVector2D& Corner : Box.GetFootprintCorners()) {
					const FVector2D Local = ToLocal(Corner);
					Bounds.Min = FVector2D::Min(Bounds.Min, Local);
					Bounds.Max = FVector2D::Max(Bounds.Max, Local);
				}
				return Bounds;
			}
		};

		/**
		 * Piece less a well turned from the slab: the bands outside the well's bounds in the slab's frame (WellBounds), and
		 * inside them the cells (TurnedWellCellMetres) whose middle isn't in the well, as rectangles. Piece itself if no
		 * cell's middle is in the well (its bounds only touch the piece's corner). Whether the well took any of it
		 */
		bool SubtractTurnedWell(const FSlabRect& Piece, const FSlabRect& WellBounds, const FWallBox& Well, const FSlabFrame& Frame, TArray<FSlabRect>& Out) {
			if (!Overlaps(Piece, WellBounds)) {
				Out.Add(Piece);
				return false;
			}
			const FSlabRect GridRect{ FVector2D::Max(Piece.Min, WellBounds.Min), FVector2D::Min(Piece.Max, WellBounds.Max) };
			const FVector2D GridSize = GridRect.GetSize();
			const double CellMetres = FMath::Max(TurnedWellCellMetres, GridSize.GetMax() / MaxWellGridCells);
			FOccupancyGrid Grid(FMath::Max(1, FMath::CeilToInt(GridSize.X / CellMetres)), FMath::Max(1, FMath::CeilToInt(GridSize.Y / CellMetres)));
			bool bClearedAny = false;
			for (int32 Y = 0; Y < Grid.GetHeight(); ++Y) {
				for (int32 X = 0; X < Grid.GetWidth(); ++X) {
					const FVector2D CellMiddle = FVector2D::Min(GridRect.Min + FVector2D(X + 0.5, Y + 0.5) * CellMetres, GridRect.Max);
					const bool bInWell = Well.IsOnFootprint(Frame.ToWorld(CellMiddle));
					Grid.SetSolid(X, Y, !bInWell);
					bClearedAny |= bInWell;
				}
			}
			if (!bClearedAny) {
				Out.Add(Piece);
				return false;
			}
			SubtractRect(Piece, WellBounds, Out);
			for (const FGridRect& Rect : ExtractRects(Grid)) {
				const FVector2D RectMin = GridRect.Min + FVector2D(Rect.X, Rect.Y) * CellMetres;
				// The last row and column end at the grid's edge, not a whole cell past it
				Out.Add({ RectMin, FVector2D::Min(RectMin + FVector2D(Rect.Width, Rect.Height) * CellMetres, GridRect.Max) });
			}
			return true;
		}

		/** An escalator's well: its run, a little wider; and the heights a slab's top must be between to be cut by it */
		struct FEscalatorWell {
			FWallBox Box;
			double FootHeight = 0.0;
			double TopHeight = 0.0;
			int32 EscalatorIndex = INDEX_NONE;
		};

		TArray<FEscalatorWell> GetEscalatorWells(TConstArrayView<FDxfObject> Objects) {
			TArray<FEscalatorWell> Wells;
			for (int32 Index = 0; Index < Objects.Num(); ++Index) {
				const FDxfObject& Object = Objects[Index];
				if (Object.Role != EDxfLayerRole::Escalators) {
					continue;
				}
				FEscalatorWell& Well = Wells.AddDefaulted_GetRef();
				Well.Box = Object.Box;
				Well.Box.Size.X = FMath::Max(Object.Box.Size.X - 2.0 * (EscalatorLandingMetres + EscalatorSlabReachMetres), MinEscalatorRunMetres);
				Well.Box.Size.Y = Object.Box.Size.Y + 2.0 * EscalatorWellSideMetres;
				Well.FootHeight = Object.Box.BottomCentre.Z;
				Well.TopHeight = Object.Box.BottomCentre.Z + Object.Box.Size.Z;
				Well.EscalatorIndex = Index;
			}
			return Wells;
		}

		/**
		 * Whether the well is turned so little from the slab (modulo 90) that its bounds in the slab's frame are at most
		 * MaxWellOvercutMetres larger than it each side (across and along): cut as those bounds
		 */
		bool IsWellAlignedWithSlab(const FWallBox& Well, const FWallBox& Slab) {
			const double Turn = FMath::Fmod(FMath::Abs(Well.Yaw - Slab.Yaw), 90.0);
			const double TurnFromAxis = FMath::DegreesToRadians(FMath::Min(Turn, 90.0 - Turn));
			// Wider across by about its length times the sine, longer along by about its width times it: both kept within
			return (Well.Size.X + Well.Size.Y) * FMath::Sin(TurnFromAxis) <= 2.0 * MaxWellOvercutMetres;
		}

		/** The pieces (in the slab's frame) as slabs like it, those under MinWellPieceMetres across dropped, each from SlabIndex */
		void AppendSlabPieces(const FWallBox& Slab, const FSlabFrame& Frame, TConstArrayView<FSlabRect> Pieces, int32 SlabIndex, FEscalatorWellsResult& Out) {
			for (const FSlabRect& Piece : Pieces) {
				const FVector2D Size = Piece.GetSize();
				if (Size.X < MinWellPieceMetres || Size.Y < MinWellPieceMetres) {
					continue;
				}
				FWallBox& Kept = Out.Slabs.Add_GetRef(Slab);
				const FVector2D Middle = Frame.ToWorld((Piece.Min + Piece.Max) * 0.5);
				Kept.BottomCentre = FVector(Middle, Slab.BottomCentre.Z);
				Kept.Size = FVector(Size, Slab.Size.Z);
				Out.SourceSlabIndices.Add(SlabIndex);
			}
		}
	}

	FEscalatorWellsResult CutEscalatorWells(TConstArrayView<FWallBox> Slabs, TConstArrayView<FDxfObject> Objects, int32 MaxSlabs) {
		FEscalatorWellsResult Out;
		const TArray<FEscalatorWell> Wells = GetEscalatorWells(Objects);
		TSet<int32> CuttingEscalators;
		TArray<FSlabRect> Pieces, NextPieces;
		for (int32 SlabIndex = 0; SlabIndex < Slabs.Num() && !Out.bTooMany; ++SlabIndex) {
			const FWallBox& Slab = Slabs[SlabIndex];
			const double SlabTop = Slab.BottomCentre.Z + Slab.Size.Z;
			const FSlabFrame Frame(Slab);
			Pieces = { FSlabRect{ FVector2D(Slab.Size.X, Slab.Size.Y) * -0.5, FVector2D(Slab.Size.X, Slab.Size.Y) * 0.5 } };
			bool bSlabCut = false;
			for (const FEscalatorWell& Well : Wells) {
				if (SlabTop <= Well.FootHeight + MinEscalatorRiseMetres || SlabTop > Well.TopHeight + EscalatorHeadroomMetres) {
					continue;
				}
				const FSlabRect WellBounds = Frame.GetLocalBounds(Well.Box);
				const bool bAligned = IsWellAlignedWithSlab(Well.Box, Slab);
				bool bWellCut = false;
				NextPieces.Reset();
				for (const FSlabRect& Piece : Pieces) {
					bWellCut |= bAligned ? SubtractRect(Piece, WellBounds, NextPieces) : SubtractTurnedWell(Piece, WellBounds, Well.Box, Frame, NextPieces);
				}
				Swap(Pieces, NextPieces);
				if (bWellCut) {
					bSlabCut = true;
					CuttingEscalators.Add(Well.EscalatorIndex);
				}
			}
			if (bSlabCut) {
				++Out.SlabsCut;
				AppendSlabPieces(Slab, Frame, Pieces, SlabIndex, Out);
			} else {
				Out.Slabs.Add(Slab);
				Out.SourceSlabIndices.Add(SlabIndex);
			}
			Out.bTooMany = Out.Slabs.Num() > MaxSlabs;
		}
		Out.WellsCut = CuttingEscalators.Num();
		return Out;
	}

	FEscalatorPlacement GetEscalatorPlacement(const FWallBox& Outline) {
		FEscalatorPlacement Placement;
		const FVector2D Foot = GetCentre(Outline) - Outline.GetDirection() * (Outline.Size.X * 0.5 - EscalatorLandingMetres);
		Placement.FootMetres = FVector(Foot, Outline.BottomCentre.Z);
		Placement.RunMetres = FMath::Max(Outline.Size.X - 2.0 * EscalatorLandingMetres, MinEscalatorRunMetres);
		return Placement;
	}
}
