#include "Stairs.h"

#include "Escalators.h"

namespace SiteImport {
	namespace {
		/**
		 * A surface at a stair's end: its height, whether it meets the stair's run in from that end too, and whether it's a
		 * slab of the drawing (not the floor the stair is drawn on, or 0 m, which are assumed under it)
		 */
		struct FEndSurface {
			double Height = 0.0;
			bool bMeetsRun = false;
			bool bSlab = false;
		};

		/**
		 * The surfaces at a stair's end: its floor's height and the level's floor at 0 m (not under a floor below it), which
		 * meet its run too, and each slab meeting the end
		 */
		TArray<FEndSurface> FindEndSurfaces(const FVector2D& End, const FVector2D& Inward, double FloorHeight, TConstArrayView<FWallBox> Slabs) {
			TArray<FEndSurface> Surfaces = { { FloorHeight, true, false } };
			if (FloorHeight >= -MinStairRiseMetres) {
				Surfaces.Add({ 0.0, true, false });
			}
			const FVector2D RunPoint = End + Inward * StairRunSampleMetres;
			for (const FWallBox& Slab : Slabs) {
				if (Slab.IsOnFootprint(End, StairSlabReachMetres)) {
					Surfaces.Add({ Slab.BottomCentre.Z + Slab.Size.Z, Slab.IsOnFootprint(RunPoint, StairSlabReachMetres), true });
				}
			}
			return Surfaces;
		}

		/** The highest surface at least MinStairRiseMetres below Top; unset if none */
		TOptional<double> FindFootHeight(TConstArrayView<FEndSurface> Surfaces, double Top) {
			TOptional<double> Foot;
			for (const FEndSurface& Surface : Surfaces) {
				if (Surface.Height <= Top - MinStairRiseMetres && (!Foot.IsSet() || Surface.Height > Foot.GetValue())) {
					Foot = Surface.Height;
				}
			}
			return Foot;
		}

		/** How a stair settles along one of its axes */
		struct FStairSettling {
			/** Its top is its axis' first end (0) or second (1) */
			int32 TopEnd = 1;
			double TopHeight = 0.0;
			double FootHeight = 0.0;

			/** A slab higher than its top covers its foot end and run (the plan it's drawn on doesn't count): it may run the other way */
			bool bUncertain = false;
		};

		/**
		 * Settles a stair along an axis of its outline (Direction, Run long, from its Centre; FloorHeight its floor's): at
		 * each end the highest arrival with a foot below it no steeper than MaxStairPitchDegrees, the higher of the two
		 */
		TOptional<FStairSettling> SettleAlong(const FVector2D& Centre, const FVector2D& Direction, double Run, double FloorHeight, TConstArrayView<FWallBox> Slabs) {
			const FVector2D Ends[2] = { Centre - Direction * (Run * 0.5), Centre + Direction * (Run * 0.5) };
			const TArray<FEndSurface> Surfaces[2] = { FindEndSurfaces(Ends[0], Direction, FloorHeight, Slabs),
				FindEndSurfaces(Ends[1], -Direction, FloorHeight, Slabs) };
			const double MaxRise = Run * FMath::Tan(FMath::DegreesToRadians(MaxStairPitchDegrees));
			TOptional<FStairSettling> Best;
			for (int32 End = 0; End < 2; ++End) {
				for (const FEndSurface& Arrival : Surfaces[End]) {
					if (Arrival.bMeetsRun || (Best.IsSet() && Arrival.Height <= Best->TopHeight)) {
						continue;
					}
					const TOptional<double> Foot = FindFootHeight(Surfaces[1 - End], Arrival.Height);
					if (Foot.IsSet() && Arrival.Height - Foot.GetValue() <= MaxRise) {
						FStairSettling Settling;
						Settling.TopEnd = End;
						Settling.TopHeight = Arrival.Height;
						Settling.FootHeight = Foot.GetValue();
						Best = Settling;
					}
				}
			}
			if (Best.IsSet()) {
				Best->bUncertain = Surfaces[1 - Best->TopEnd].ContainsByPredicate([&Best](const FEndSurface& Surface) {
					return Surface.bSlab && Surface.bMeetsRun && Surface.Height > Best->TopHeight + MinStairRiseMetres;
				});
			}
			return Best;
		}

		/** Whether two stairs' outlines overlap by more than StairCopyOverlap of the smaller's area */
		bool IsSameOutline(const FWallBox& A, const FWallBox& B) {
			const double Smaller = FMath::Min(GetFootprintArea(A), GetFootprintArea(B));
			return Smaller > 0.0 && GetFootprintOverlapArea(A, B) > Smaller * StairCopyOverlap;
		}

		/** Removes the objects flagged (and their area indices) */
		void RemoveFlagged(TArray<FDxfObject>& Objects, TArray<int32>& ObjectAreaIndices, const TArray<bool>& Flags) {
			for (int32 Index = Objects.Num() - 1; Index >= 0; --Index) {
				if (Flags[Index]) {
					Objects.RemoveAt(Index);
					if (ObjectAreaIndices.IsValidIndex(Index)) {
						ObjectAreaIndices.RemoveAt(Index);
					}
				}
			}
		}
	}

	FStairResolveCounts ResolveStairs(TArray<FDxfObject>& Objects, TArray<int32>& ObjectAreaIndices, TConstArrayView<FWallBox> Slabs) {
		FStairResolveCounts Counts;
		auto AreaIndexOf = [&ObjectAreaIndices](int32 Index) { return ObjectAreaIndices.IsValidIndex(Index) ? ObjectAreaIndices[Index] : INDEX_NONE; };
		auto IsStair = [&Objects](int32 Index) { return Objects[Index].Role == EDxfLayerRole::Stairs; };
		auto OnSameFloor = [&](int32 A, int32 B) {
			return AreaIndexOf(A) == AreaIndexOf(B) || FMath::Abs(Objects[A].Box.BottomCentre.Z - Objects[B].Box.BottomCentre.Z) <= MinStairRiseMetres;
		};

		// Outlines inside another on the same floor (treads, a landing inside the flight): the smaller left out
		TArray<bool> LeftOut;
		LeftOut.Init(false, Objects.Num());
		for (int32 A = 0; A < Objects.Num(); ++A) {
			for (int32 B = A + 1; B < Objects.Num() && IsStair(A) && !LeftOut[A]; ++B) {
				if (IsStair(B) && !LeftOut[B] && OnSameFloor(A, B) && IsSameOutline(Objects[A].Box, Objects[B].Box)) {
					const bool bASmaller = GetFootprintArea(Objects[A].Box) < GetFootprintArea(Objects[B].Box);
					LeftOut[bASmaller ? A : B] = true;
					++Counts.InnerOutlinesLeftOut;
				}
			}
		}
		RemoveFlagged(Objects, ObjectAreaIndices, LeftOut);

		// Each settled along its longer side, else its shorter (a flight wider than its run), else laid flat. Each one's floor
		// height kept first: which copy of a flight is the upper plan's is by its floor
		TArray<double> ObjectFloorHeights;
		for (const FDxfObject& Object : Objects) {
			ObjectFloorHeights.Add(Object.Box.BottomCentre.Z);
		}
		for (FDxfObject& Stair : Objects) {
			if (Stair.Role != EDxfLayerRole::Stairs) {
				continue;
			}
			FWallBox& Box = Stair.Box;
			const FVector2D Centre(Box.BottomCentre.X, Box.BottomCentre.Y);
			const double FloorHeight = Box.BottomCentre.Z;
			const FVector2D Direction = Box.GetDirection();
			const FVector2D Across(-Direction.Y, Direction.X);
			bool bAcross = false;
			TOptional<FStairSettling> Settling = SettleAlong(Centre, Direction, Box.Size.X, FloorHeight, Slabs);
			if (!Settling.IsSet()) {
				Settling = SettleAlong(Centre, Across, Box.Size.Y, FloorHeight, Slabs);
				bAcross = Settling.IsSet();
			}
			if (!Settling.IsSet()) {
				Stair.bDirectionUnknown = true;
				Box.Size.Z = 0.0;
				continue;
			}
			if (bAcross) {
				// Its X along the run: a quarter turn (Across is its X turned so), its sides swapped
				Box.Yaw = FRotator::NormalizeAxis(Box.Yaw + 90.0);
				Swap(Box.Size.X, Box.Size.Y);
			}
			if (Settling->TopEnd == 0) {
				Box.Yaw = FRotator::NormalizeAxis(Box.Yaw + 180.0);	// its X from its foot to its top
			}
			Box.BottomCentre.Z = Settling->FootHeight;
			Box.Size.Z = Settling->TopHeight - Settling->FootHeight;
			Stair.bDirectionUnknown = Settling->bUncertain;
		}

		// The same flight drawn on two floors' plans: the higher floor's left out (a flight going on up from there stays)
		LeftOut.Init(false, Objects.Num());
		for (int32 A = 0; A < Objects.Num(); ++A) {
			for (int32 B = A + 1; B < Objects.Num() && IsStair(A) && !LeftOut[A]; ++B) {
				if (!IsStair(B) || LeftOut[B] || AreaIndexOf(A) == AreaIndexOf(B) || !IsSameOutline(Objects[A].Box, Objects[B].Box)) {
					continue;
				}
				const bool bAUpper = ObjectFloorHeights[A] > ObjectFloorHeights[B];
				const int32 Upper = bAUpper ? A : B;
				const int32 Lower = bAUpper ? B : A;
				const FWallBox& UpperBox = Objects[Upper].Box;
				const FWallBox& LowerBox = Objects[Lower].Box;
				const bool bFlatCopy = FMath::IsNearlyZero(UpperBox.Size.Z);
				const bool bSameFlight = FMath::Abs(UpperBox.BottomCentre.Z - LowerBox.BottomCentre.Z) <= MinStairRiseMetres
					&& FMath::Abs(UpperBox.BottomCentre.Z + UpperBox.Size.Z - LowerBox.BottomCentre.Z - LowerBox.Size.Z) <= MinStairRiseMetres;
				if (bFlatCopy || bSameFlight) {
					LeftOut[Upper] = true;
					++Counts.CopiesLeftOut;
				}
			}
		}
		RemoveFlagged(Objects, ObjectAreaIndices, LeftOut);
		// The stairs kept laid flat or not sure of (not the copies left out)
		for (const FDxfObject& Stair : Objects) {
			if (Stair.Role == EDxfLayerRole::Stairs && Stair.bDirectionUnknown) {
				++(FMath::IsNearlyZero(Stair.Box.Size.Z) ? Counts.LeftFlat : Counts.DirectionUncertain);
			}
		}
		return Counts;
	}

	FStairPlacement GetStairPlacement(const FWallBox& Box) {
		FStairPlacement Placement;
		const double Run = FMath::Max(Box.Size.X, UE_DOUBLE_SMALL_NUMBER);
		const double Rise = FMath::Max(Box.Size.Z, 0.0);
		const double Pitch = FMath::Atan2(Rise, Run);
		Placement.PitchDegrees = FMath::RadiansToDegrees(Pitch);
		Placement.SizeMetres = FVector(FMath::Sqrt(Run * Run + Rise * Rise), Box.Size.Y, StairSlabThicknessMetres);
		// The top face's middle is over the outline's middle, halfway up; the slab's middle is half its thickness under
		// it, along the face's normal (tipped back from the top by the pitch)
		const FVector2D Direction = Box.GetDirection();
		const double HalfThickness = StairSlabThicknessMetres * 0.5;
		const FVector2D Middle = FVector2D(Box.BottomCentre.X, Box.BottomCentre.Y) + Direction * (HalfThickness * FMath::Sin(Pitch));
		Placement.CentreMetres = FVector(Middle.X, Middle.Y, Box.BottomCentre.Z + Rise * 0.5 - HalfThickness * FMath::Cos(Pitch));
		return Placement;
	}
}
