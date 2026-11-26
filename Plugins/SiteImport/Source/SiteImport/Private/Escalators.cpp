#include "Escalators.h"

namespace SiteImport {
	namespace {
		FVector2D GetCentre(const FWallBox& Box) {
			return FVector2D(Box.BottomCentre.X, Box.BottomCentre.Y);
		}

		/** Whether the point lies on the box's footprint grown by Reach on every side */
		bool IsOnFootprint(const FWallBox& Box, const FVector2D& Point, double Reach) {
			const FVector2D U = Box.GetDirection();
			const FVector2D Offset = Point - GetCentre(Box);
			return FMath::Abs(FVector2D::DotProduct(Offset, U)) <= Box.Size.X * 0.5 + Reach
				&& FMath::Abs(FVector2D::DotProduct(Offset, FVector2D(-U.Y, U.X))) <= Box.Size.Y * 0.5 + Reach;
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

		/** What the surfaces at a point say, about an escalator's floor's height F */
		struct FSurfacesAt {
			/** The lowest surface more than MinEscalatorRiseMetres above F, and the highest that far below it */
			TOptional<double> LowestAbove;
			TOptional<double> HighestBelow;

			/** A surface at F (within MinEscalatorRiseMetres) */
			bool bAtFloor = false;

			/** Every surface's height there */
			TArray<double> Heights;

			/** Whether one of them is at Height (within MinEscalatorRiseMetres) */
			bool Meets(double Height) const {
				return Heights.ContainsByPredicate([Height](double Other) { return FMath::Abs(Other - Height) <= MinEscalatorRiseMetres; });
			}
		};

		FSurfacesAt FindSurfacesAt(const FVector2D& Point, double FloorHeight, TConstArrayView<FWallBox> Slabs) {
			FSurfacesAt Out;
			auto Add = [&Out, FloorHeight](double Height) {
				Out.Heights.Add(Height);
				if (Height > FloorHeight + MinEscalatorRiseMetres) {
					Out.LowestAbove = FMath::Min(Out.LowestAbove.Get(Height), Height);
				} else if (Height < FloorHeight - MinEscalatorRiseMetres) {
					Out.HighestBelow = FMath::Max(Out.HighestBelow.Get(Height), Height);
				} else {
					Out.bAtFloor = true;
				}
			};
			// The level's floor, everywhere; not over a floor below it (a basement would always see it above)
			if (FloorHeight >= -MinEscalatorRiseMetres) {
				Add(0.0);
			}
			for (const FWallBox& Slab : Slabs) {
				if (IsOnFootprint(Slab, Point, EscalatorSlabReachMetres)) {
					Add(Slab.BottomCentre.Z + Slab.Size.Z);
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

			double GetTopHeight() const { return FootHeight + Rise; }
		};

		/** Which end is the escalator's top by the surfaces at its ends (Up and Down of ResolveEscalators); not known if they don't tell */
		FEscalatorResolution SettleByEnds(const FWallBox& Box, TConstArrayView<FWallBox> Slabs) {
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
				Resolution.Landings[End] = FindSurfacesAt(Centre + Direction * (Sign * ToLanding), FloorHeight, Slabs);
				Runs[End] = FindSurfacesAt(Centre + Direction * (Sign * ToRun), FloorHeight, Slabs);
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
			Resolutions.Add(SettleByEnds(Objects[ObjectIndex].Box, Slabs));
		}
		const TArray<bool> LeftOutFlags = LeaveOutDuplicates(Objects, ObjectAreaIndices, EscalatorIndices, Resolutions, Counts);
		for (int32 EscalatorIndex = 0; EscalatorIndex < EscalatorIndices.Num(); ++EscalatorIndex) {
			if (LeftOutFlags[EscalatorIndex]) {
				continue;
			}
			FDxfObject& Escalator = Objects[EscalatorIndices[EscalatorIndex]];
			FEscalatorResolution& Resolution = Resolutions[EscalatorIndex];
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

	FEscalatorPlacement GetEscalatorPlacement(const FWallBox& Outline) {
		FEscalatorPlacement Placement;
		const FVector2D Foot = GetCentre(Outline) - Outline.GetDirection() * (Outline.Size.X * 0.5 - EscalatorLandingMetres);
		Placement.FootMetres = FVector(Foot, Outline.BottomCentre.Z);
		Placement.RunMetres = FMath::Max(Outline.Size.X - 2.0 * EscalatorLandingMetres, MinEscalatorRunMetres);
		return Placement;
	}
}
