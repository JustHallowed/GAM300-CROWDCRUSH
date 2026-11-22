#include "DensityProbe.h"
#include "Components/BoxComponent.h"
#include "DensityHeatmap.h"

namespace
{
	constexpr int32 MaxGridDim = 1024;
}

void FDensityProbe::Configure(const FTransform& InAreaTransform, const FVector& InExtent, float InCellSize)
{
	AreaTransform = InAreaTransform;
	Extent = InExtent;
	CellSize = FMath::Max(InCellSize, 1.f);

	const FVector Size = 2.f * Extent * AreaTransform.GetScale3D().GetAbs();

	GridX = FMath::Clamp(FMath::CeilToInt(Size.X / CellSize), 1, MaxGridDim);
	GridY = FMath::Clamp(FMath::CeilToInt(Size.Y / CellSize), 1, MaxGridDim);

	// Cells are stretched slightly so a whole number of them fills the area
	CellAreaM2 = (Size.X / GridX) * (Size.Y / GridY) / 10000.f;

	const int32 NumCells = GridX * GridY;
	Counts.Init(0.f, NumCells);
	Densities.Init(0.f, NumCells);
	AreaTypes.Reset();
}

FDensityProbe FDensityProbe::FromHeatmap(const ADensityHeatmap& Heatmap)
{
	FDensityProbe Probe;
	Probe.Configure(Heatmap.Area->GetComponentTransform(), Heatmap.Area->GetUnscaledBoxExtent(), Heatmap.CellSize);
	return Probe;
}

TArray<FDensityLevelProbe> FDensityProbe::FromHeatmapLevels(const ADensityHeatmap& Heatmap)
{
	// The area's height range (a heatmap's box is only turned about the vertical)
	const FTransform AreaTransform = Heatmap.Area->GetComponentTransform();
	const FVector Extent = Heatmap.Area->GetUnscaledBoxExtent();
	const double ScaleZ = FMath::Max(FMath::Abs(AreaTransform.GetScale3D().Z), UE_SMALL_NUMBER);
	const double CentreZ = AreaTransform.GetLocation().Z;
	const double HalfHeight = Extent.Z * ScaleZ;

	TArray<FDensityLevelProbe> LevelProbes;
	const TArray<HeatmapLevels::FBand> Bands = HeatmapLevels::GetBands(Heatmap.GetLevels(), CentreZ - HalfHeight, CentreZ + HalfHeight);
	for (int32 Index = 0; Index < Bands.Num(); ++Index)
	{
		const HeatmapLevels::FBand& Band = Bands[Index];
		// The area's box cut down to the band: same turn, scale and footprint, its centre and height the band's
		FTransform BandTransform = AreaTransform;
		BandTransform.SetLocation(FVector(AreaTransform.GetLocation().X, AreaTransform.GetLocation().Y, 0.5 * (Band.Bottom + Band.Top)));
		const FVector BandExtent(Extent.X, Extent.Y, 0.5 * (Band.Top - Band.Bottom) / ScaleZ);

		FDensityLevelProbe& LevelProbe = LevelProbes.AddDefaulted_GetRef();
		LevelProbe.Band = Band;
		LevelProbe.Probe.Configure(BandTransform, BandExtent, Heatmap.CellSize);
		LevelProbe.Probe.SetIncludesTop(Index == Bands.Num() - 1);	// The top of a lower band is the next one's bottom
		LevelProbe.Probe.SetAreaTypes(Heatmap.GetAreaBoxes());
	}
	return LevelProbes;
}

bool FDensityProbe::LocalToGrid(const FVector& WorldLocation, float& OutX, float& OutY) const
{
	if (Extent.X <= 0.f || Extent.Y <= 0.f)
	{
		return false;
	}

	const FVector Local = AreaTransform.InverseTransformPosition(WorldLocation);
	const bool bAboveTop = bIncludesTop ? Local.Z > Extent.Z : Local.Z >= Extent.Z;
	if (FMath::Abs(Local.X) > Extent.X || FMath::Abs(Local.Y) > Extent.Y || Local.Z < -Extent.Z || bAboveTop)
	{
		return false;
	}

	// Continuous coordinates where integer values are cell centres
	OutX = (Local.X + Extent.X) / (2.f * Extent.X) * GridX - 0.5f;
	OutY = (Local.Y + Extent.Y) / (2.f * Extent.Y) * GridY - 0.5f;
	return true;
}

void FDensityProbe::WorldToGridUnclamped(const FVector& WorldLocation, float& OutX, float& OutY) const
{
	const FVector Local = AreaTransform.InverseTransformPosition(WorldLocation);
	OutX = (Local.X + Extent.X) / (2.f * FMath::Max(Extent.X, UE_SMALL_NUMBER)) * GridX - 0.5f;
	OutY = (Local.Y + Extent.Y) / (2.f * FMath::Max(Extent.Y, UE_SMALL_NUMBER)) * GridY - 0.5f;
}

FVector FDensityProbe::GetCellCentre(int32 CellX, int32 CellY) const
{
	const FVector LocalCentre(
		((CellX + 0.5f) / GridX * 2.f - 1.f) * Extent.X,
		((CellY + 0.5f) / GridY * 2.f - 1.f) * Extent.Y,
		-Extent.Z);
	return AreaTransform.TransformPosition(LocalCentre);
}

void FDensityProbe::SetAreaTypes(TConstArrayView<FDensityAreaBox> Boxes)
{
	AreaTypes.Reset();
	if (!IsConfigured())
	{
		return;
	}
	AreaTypes.Init(uint8(EFruinAreaType::Walkway), Counts.Num());

	const double BandBottom = AreaTransform.TransformPosition(FVector(0.0, 0.0, -Extent.Z)).Z;
	const double BandTop = AreaTransform.TransformPosition(FVector(0.0, 0.0, Extent.Z)).Z;
	for (const FDensityAreaBox& Box : Boxes)
	{
		double BoxBottom, BoxTop;
		Box.GetHeightRange(BoxBottom, BoxTop);
		if (BoxTop <= BandBottom || BoxBottom >= BandTop)
		{
			continue;	// Doesn't reach into this level
		}

		// Only the cells under the box's bounds across the floor are tested: its corners mapped to the grid
		const FBox Bounds = FBox(-Box.Extent, Box.Extent).TransformBy(Box.Transform);
		float MinX = TNumericLimits<float>::Max(), MinY = TNumericLimits<float>::Max();
		float MaxX = TNumericLimits<float>::Lowest(), MaxY = TNumericLimits<float>::Lowest();
		for (const FVector& Corner : { FVector(Bounds.Min.X, Bounds.Min.Y, 0.0), FVector(Bounds.Max.X, Bounds.Min.Y, 0.0),
			FVector(Bounds.Min.X, Bounds.Max.Y, 0.0), FVector(Bounds.Max.X, Bounds.Max.Y, 0.0) })
		{
			float GX, GY;
			WorldToGridUnclamped(FVector(Corner.X, Corner.Y, AreaTransform.GetLocation().Z), GX, GY);
			MinX = FMath::Min(MinX, GX);
			MinY = FMath::Min(MinY, GY);
			MaxX = FMath::Max(MaxX, GX);
			MaxY = FMath::Max(MaxY, GY);
		}
		const int32 FirstX = FMath::Clamp(FMath::FloorToInt(MinX), 0, GridX - 1);
		const int32 LastX = FMath::Clamp(FMath::CeilToInt(MaxX), 0, GridX - 1);
		const int32 FirstY = FMath::Clamp(FMath::FloorToInt(MinY), 0, GridY - 1);
		const int32 LastY = FMath::Clamp(FMath::CeilToInt(MaxY), 0, GridY - 1);
		if (MaxX < -0.5f || MaxY < -0.5f || MinX > GridX - 0.5f || MinY > GridY - 0.5f)
		{
			continue;	// Outside the grid
		}
		for (int32 Y = FirstY; Y <= LastY; ++Y)
		{
			for (int32 X = FirstX; X <= LastX; ++X)
			{
				if (Box.ContainsAcross(GetCellCentre(X, Y)))
				{
					AreaTypes[Y * GridX + X] = uint8(Box.Type);
				}
			}
		}
	}
}

void FDensityProbe::ResetCounts()
{
	FMemory::Memzero(Counts.GetData(), Counts.Num() * sizeof(float));
}

template <typename FVisit>
void FDensityProbe::ForEachSplatCell(const FVector& WorldLocation, FVisit&& Visit) const
{
	float GX, GY;
	if (Counts.IsEmpty() || !LocalToGrid(WorldLocation, GX, GY))
	{
		return;
	}

	const int32 X0 = FMath::FloorToInt(GX);
	const int32 Y0 = FMath::FloorToInt(GY);
	const float TX = GX - X0;
	const float TY = GY - Y0;

	auto Cell = [this](int32 X, int32 Y)
	{
		return FMath::Clamp(Y, 0, GridY - 1) * GridX + FMath::Clamp(X, 0, GridX - 1);
	};
	Visit(Cell(X0,     Y0),     (1.f - TX) * (1.f - TY));
	Visit(Cell(X0 + 1, Y0),     TX         * (1.f - TY));
	Visit(Cell(X0,     Y0 + 1), (1.f - TX) * TY);
	Visit(Cell(X0 + 1, Y0 + 1), TX         * TY);
}

void FDensityProbe::AddPosition(const FVector& WorldLocation)
{
	// Split each position across the 4 nearest cells so the map doesn't jump as agents cross cell borders
	ForEachSplatCell(WorldLocation, [this](int32 Cell, float Weight)
	{
		Counts[Cell] += Weight;
	});
}

FDensityProbeResult FDensityProbe::Measure(TConstArrayView<FVector> Positions, const FFruinScales* Scales)
{
	FDensityProbeResult Result;
	if (!IsConfigured())
	{
		return Result;
	}

	ResetCounts();
	for (const FVector& Position : Positions)
	{
		AddPosition(Position);
	}

	// The peak: the densest cell, or with tables the one at the worst level of service by its own kind of area
	const FFruinScale WalkwayStandard = FFruinScale::Standard(EFruinAreaType::Walkway);
	int32 PeakCell = INDEX_NONE;
	float PeakScore = 0.f;
	for (int32 i = 0; i < Counts.Num(); ++i)
	{
		Densities[i] = Counts[i] / CellAreaM2;
		const float Score = Scales ? Scales->Get(GetAreaType(i)).GetLevelValue(Densities[i]) : Densities[i];
		if (Score > PeakScore)
		{
			PeakScore = Score;
			PeakCell = i;
		}
	}
	if (PeakCell == INDEX_NONE)
	{
		return Result;
	}
	Result.PeakDensity = Densities[PeakCell];
	Result.PeakAreaType = GetAreaType(PeakCell);
	Result.PeakLevelValue = Scales ? PeakScore : WalkwayStandard.GetLevelValue(Result.PeakDensity);

	// The peak cell's centre, at the box's bottom unless someone weighs into the cell
	Result.PeakLocation = GetCellCentre(PeakCell % GridX, PeakCell / GridX);

	// The box is usually much taller than a floor: put the location at the height of the people in the cell instead,
	// each weighted by what it put into the cell (its splat footprint), so the height matches what was counted
	double SumZ = 0.0;
	double SumWeight = 0.0;
	for (const FVector& Position : Positions)
	{
		ForEachSplatCell(Position, [&](int32 Cell, float Weight)
		{
			if (Cell == PeakCell)
			{
				SumZ += Position.Z * Weight;
				SumWeight += Weight;
			}
		});
	}
	if (SumWeight > UE_SMALL_NUMBER)
	{
		Result.PeakLocation.Z = SumZ / SumWeight;
	}
	return Result;
}

float FDensityProbe::GetDensityAt(const FVector& WorldLocation) const
{
	const int32 Cell = GetCellIndex(WorldLocation);
	return Cell != INDEX_NONE && Densities.IsValidIndex(Cell) ? Densities[Cell] : 0.f;
}

int32 FDensityProbe::GetCellIndex(const FVector& WorldLocation) const
{
	float GX, GY;
	if (!IsConfigured() || !LocalToGrid(WorldLocation, GX, GY))
	{
		return INDEX_NONE;
	}

	const int32 X = FMath::Clamp(FMath::RoundToInt(GX), 0, GridX - 1);
	const int32 Y = FMath::Clamp(FMath::RoundToInt(GY), 0, GridY - 1);
	return Y * GridX + X;
}

namespace
{
	/** A breach's peak becomes this sample */
	void TakePeak(FDensityBreach& Breach, const FDensitySample& Sample)
	{
		Breach.Peak = Sample.Peak;
		Breach.PeakDensity = Sample.Density;
		Breach.PeakAreaType = Sample.AreaType;
		Breach.PeakLocation = Sample.Location;
		Breach.PeakTime = Sample.Time;
	}
}

TArray<FDensityBreach> FDensityBreachScanner::Scan(TConstArrayView<FDensitySample> Samples, float Threshold, float MinSeconds, float MergeGapSeconds)
{
	// Runs as they are, from the first sample at or above the threshold to the first one below (or the last sample)
	TArray<FDensityBreach> Runs;
	bool bInRun = false;
	for (const FDensitySample& Sample : Samples)
	{
		const bool bAbove = Sample.Peak >= Threshold;
		if (bAbove)
		{
			if (!bInRun)
			{
				FDensityBreach& Run = Runs.AddDefaulted_GetRef();
				Run.Start = Sample.Time;
				TakePeak(Run, Sample);
				bInRun = true;
			}
			else if (Sample.Peak > Runs.Last().Peak)
			{
				TakePeak(Runs.Last(), Sample);
			}
			Runs.Last().End = Sample.Time;
		}
		else if (bInRun)
		{
			Runs.Last().End = Sample.Time;
			bInRun = false;
		}
	}

	// Join runs with a short gap between them, then drop the short ones
	TArray<FDensityBreach> Breaches;
	for (const FDensityBreach& Run : Runs)
	{
		if (!Breaches.IsEmpty() && Run.Start - Breaches.Last().End < MergeGapSeconds)
		{
			FDensityBreach& Joined = Breaches.Last();
			Joined.End = Run.End;
			if (Run.Peak > Joined.Peak)
			{
				const double JoinedStart = Joined.Start;
				const double JoinedEnd = Joined.End;
				Joined = Run;
				Joined.Start = JoinedStart;
				Joined.End = JoinedEnd;
			}
		}
		else
		{
			Breaches.Add(Run);
		}
	}
	Breaches.RemoveAll([MinSeconds](const FDensityBreach& Breach) { return Breach.End - Breach.Start < MinSeconds; });
	return Breaches;
}
