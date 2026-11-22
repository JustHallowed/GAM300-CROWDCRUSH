#include "DensityHeatmapTypes.h"

FTransform FDensityAreaBox::GetYawOnlyTransform() const {
	return FTransform(FRotator(0.0, Transform.Rotator().Yaw, 0.0), Transform.GetLocation(), Transform.GetScale3D());
}

bool FDensityAreaBox::ContainsAcross(const FVector& WorldLocation) const {
	// Measured at the box's own height, so the point's height doesn't matter
	const FTransform YawOnly = GetYawOnlyTransform();
	const FVector AtBoxHeight(WorldLocation.X, WorldLocation.Y, YawOnly.GetLocation().Z);
	const FVector Local = YawOnly.InverseTransformPosition(AtBoxHeight);
	return FMath::Abs(Local.X) <= Extent.X && FMath::Abs(Local.Y) <= Extent.Y;
}

void FDensityAreaBox::GetHeightRange(double& OutBottom, double& OutTop) const {
	const FBox Bounds = GetBounds();
	OutBottom = Bounds.Min.Z;
	OutTop = Bounds.Max.Z;
}

FBox FDensityAreaBox::GetBounds() const {
	return FBox(-Extent, Extent).TransformBy(GetYawOnlyTransform());
}

bool FDensityAreaBox::operator==(const FDensityAreaBox& Other) const {
	return Type == Other.Type && Extent.Equals(Other.Extent) && Transform.Equals(Other.Transform);
}

void FDensityHeatmapSettings::MakeValid() {
	Scales.MakeValid();
	MaxDensity = FMath::Clamp(MaxDensity, MinMaxDensity, MaxMaxDensity);
	SmoothingTime = FMath::Clamp(SmoothingTime, 0.f, MaxSmoothingTime);
	CellSize = FMath::Clamp(CellSize, MinCellSize, MaxCellSize);
	if (Levels.Num() > MaxLevels) {
		Levels.SetNum(MaxLevels);
	}
}

bool FDensityHeatmapSettings::operator==(const FDensityHeatmapSettings& Other) const {
	return Scales == Other.Scales && Levels == Other.Levels && ColorScale == Other.ColorScale && MaxDensity == Other.MaxDensity
		&& Mode == Other.Mode && SmoothingTime == Other.SmoothingTime && CellSize == Other.CellSize;
}

namespace HeatmapLevels {
	TArray<FBand> GetBands(TConstArrayView<FHeatmapLevel> Levels, double Bottom, double Top) {
		Top = FMath::Max(Top, Bottom);
		TArray<FBand> Bands;
		if (Levels.IsEmpty()) {
			Bands.Add({ Bottom, Top, INDEX_NONE });
			return Bands;
		}

		TArray<int32> Order;
		for (int32 Index = 0; Index < Levels.Num(); ++Index) {
			Order.Add(Index);
		}
		Order.StableSort([&Levels](int32 A, int32 B) { return Levels[A].FloorZ < Levels[B].FloorZ; });

		double BandBottom = Bottom;
		for (int32 Rank = 0; Rank < Order.Num(); ++Rank) {
			const bool bHighest = Rank == Order.Num() - 1;
			const double Halfway = bHighest ? Top : 0.5 * (double(Levels[Order[Rank]].FloorZ) + Levels[Order[Rank + 1]].FloorZ);
			const double BandTop = FMath::Clamp(Halfway, BandBottom, Top);
			Bands.Add({ BandBottom, BandTop, Order[Rank] });
			BandBottom = BandTop;
		}
		return Bands;
	}

	TArray<double> Detect(TConstArrayView<FWalkablePatch> Patches, const FDetectParams& Params) {
		TArray<FWalkablePatch> Sorted(Patches);
		Sorted.Sort([](const FWalkablePatch& A, const FWalkablePatch& B) { return A.Z < B.Z; });

		// Floors: runs of patches each within FloorTolerance of the one before, at their area-weighted height
		struct FFloor {
			double Z = 0.0;
			double AreaM2 = 0.0;
		};
		TArray<FFloor> Floors;
		double SumZ = 0.0;
		double SumArea = 0.0;
		double LastZ = 0.0;
		auto CloseFloor = [&]() {
			if (SumArea > 0.0) {
				Floors.Add({ SumZ / SumArea, SumArea });
			}
			SumZ = SumArea = 0.0;
		};
		for (const FWalkablePatch& Patch : Sorted) {
			if (Patch.AreaM2 <= 0.0) {
				continue;
			}
			if (SumArea > 0.0 && Patch.Z - LastZ > Params.FloorTolerance) {
				CloseFloor();
			}
			SumZ += Patch.Z * Patch.AreaM2;
			SumArea += Patch.AreaM2;
			LastZ = Patch.Z;
		}
		CloseFloor();

		// Big enough to be a level, then joined with any too close below (the bigger one's height kept)
		TArray<FFloor> Levels;
		for (const FFloor& Floor : Floors) {
			if (Floor.AreaM2 < Params.MinAreaM2) {
				continue;
			}
			if (!Levels.IsEmpty() && Floor.Z - Levels.Last().Z < Params.MinSeparation) {
				FFloor& Joined = Levels.Last();
				if (Floor.AreaM2 > Joined.AreaM2) {
					Joined.Z = Floor.Z;
				}
				Joined.AreaM2 += Floor.AreaM2;
			} else {
				Levels.Add(Floor);
			}
		}

		// Whole centimetres, so a floor whose patches shift slightly (a wall placed on it) keeps its height
		TArray<double> Heights;
		for (const FFloor& Level : Levels) {
			Heights.Add(FMath::RoundToDouble(Level.Z));
		}
		return Heights;
	}

	bool HaveSameHeights(TConstArrayView<FHeatmapLevel> A, TConstArrayView<FHeatmapLevel> B, double Tolerance) {
		if (A.Num() != B.Num()) {
			return false;
		}
		for (int32 Index = 0; Index < A.Num(); ++Index) {
			if (FMath::Abs(double(A[Index].FloorZ) - B[Index].FloorZ) > Tolerance) {
				return false;
			}
		}
		return true;
	}

	TArray<FHeatmapLevel> MakeLevels(TConstArrayView<double> FloorZs, TConstArrayView<FHeatmapLevel> Previous) {
		// The previous levels lowest first, so the n-th new level takes the n-th lowest's name
		const bool bKeepNames = Previous.Num() == FloorZs.Num();
		TArray<FHeatmapLevel> PreviousByHeight(Previous);
		PreviousByHeight.StableSort([](const FHeatmapLevel& A, const FHeatmapLevel& B) { return A.FloorZ < B.FloorZ; });

		TArray<FHeatmapLevel> Levels;
		for (int32 Index = 0; Index < FloorZs.Num(); ++Index) {
			FHeatmapLevel& Level = Levels.AddDefaulted_GetRef();
			Level.FloorZ = float(FloorZs[Index]);
			Level.Name = bKeepNames ? PreviousByHeight[Index].Name : FString::Printf(TEXT("Level %d"), Index + 1);
			Level.bVisible = bKeepNames ? PreviousByHeight[Index].bVisible : true;
		}
		return Levels;
	}
}
