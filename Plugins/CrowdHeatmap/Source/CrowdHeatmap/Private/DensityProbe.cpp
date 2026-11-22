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
}

FDensityProbe FDensityProbe::FromHeatmap(const ADensityHeatmap& Heatmap)
{
	FDensityProbe Probe;
	Probe.Configure(Heatmap.Area->GetComponentTransform(), Heatmap.Area->GetUnscaledBoxExtent(), Heatmap.CellSize);
	return Probe;
}

bool FDensityProbe::LocalToGrid(const FVector& WorldLocation, float& OutX, float& OutY) const
{
	if (Extent.X <= 0.f || Extent.Y <= 0.f)
	{
		return false;
	}

	const FVector Local = AreaTransform.InverseTransformPosition(WorldLocation);
	if (FMath::Abs(Local.X) > Extent.X || FMath::Abs(Local.Y) > Extent.Y || FMath::Abs(Local.Z) > Extent.Z)
	{
		return false;
	}

	// Continuous coordinates where integer values are cell centres
	OutX = (Local.X + Extent.X) / (2.f * Extent.X) * GridX - 0.5f;
	OutY = (Local.Y + Extent.Y) / (2.f * Extent.Y) * GridY - 0.5f;
	return true;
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

FDensityProbeResult FDensityProbe::Measure(TConstArrayView<FVector> Positions)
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

	int32 PeakCell = INDEX_NONE;
	for (int32 i = 0; i < Counts.Num(); ++i)
	{
		Densities[i] = Counts[i] / CellAreaM2;
		if (Densities[i] > Result.PeakDensity)
		{
			Result.PeakDensity = Densities[i];
			PeakCell = i;
		}
	}
	if (PeakCell == INDEX_NONE)
	{
		return Result;
	}

	// The peak cell's centre in the box's local space; its height the box's bottom unless someone weighs into the cell
	const int32 CellX = PeakCell % GridX;
	const int32 CellY = PeakCell / GridX;
	const FVector LocalCentre(
		((CellX + 0.5f) / GridX * 2.f - 1.f) * Extent.X,
		((CellY + 0.5f) / GridY * 2.f - 1.f) * Extent.Y,
		0.f);
	Result.PeakLocation = AreaTransform.TransformPosition(LocalCentre);
	Result.PeakLocation.Z = AreaTransform.TransformPosition(FVector(LocalCentre.X, LocalCentre.Y, -Extent.Z)).Z;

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

namespace FruinLOS
{
	namespace
	{
		struct FLevelMin
		{
			TCHAR Level;
			float MinDensity;
		};

		// Fruin walkway LOS: the lowest density of each level in people/m^2, in rising order
		constexpr FLevelMin Levels[] = {
			{ TEXT('A'), 0.f },
			{ TEXT('B'), 0.31f },
			{ TEXT('C'), 0.43f },
			{ TEXT('D'), 0.72f },
			{ TEXT('E'), 1.08f },
			{ TEXT('F'), 2.17f },
		};
	}

	TCHAR GetLevel(float Density)
	{
		for (int32 i = int32(UE_ARRAY_COUNT(Levels)) - 1; i > 0; --i)
		{
			if (Density >= Levels[i].MinDensity)
			{
				return Levels[i].Level;
			}
		}
		return Levels[0].Level;
	}

	float GetMinDensity(TCHAR Level)
	{
		for (const FLevelMin& Entry : Levels)
		{
			if (Entry.Level == Level)
			{
				return Entry.MinDensity;
			}
		}
		return 0.f; // anything else
	}

	FColor GetColor(TCHAR Level)
	{
		switch (Level)
		{
		case TEXT('A'): return FColor(  0, 170,  60);
		case TEXT('B'): return FColor(120, 200,  40);
		case TEXT('C'): return FColor(240, 220,   0);
		case TEXT('D'): return FColor(255, 140,   0);
		case TEXT('E'): return FColor(230,  30,  20);
		case TEXT('F'): return FColor(150,   0, 120);
		default:        return FColor(128, 128, 128); // anything else
		}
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
				Run.PeakDensity = Sample.Peak;
				Run.PeakLocation = Sample.Location;
				Run.PeakTime = Sample.Time;
				bInRun = true;
			}
			else if (Sample.Peak > Runs.Last().PeakDensity)
			{
				Runs.Last().PeakDensity = Sample.Peak;
				Runs.Last().PeakLocation = Sample.Location;
				Runs.Last().PeakTime = Sample.Time;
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
			if (Run.PeakDensity > Joined.PeakDensity)
			{
				Joined.PeakDensity = Run.PeakDensity;
				Joined.PeakLocation = Run.PeakLocation;
				Joined.PeakTime = Run.PeakTime;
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
