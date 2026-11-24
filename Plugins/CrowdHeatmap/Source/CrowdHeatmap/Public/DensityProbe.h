// Density measuring without a world or an actor: people per m² on a grid over a box, from any list of positions (live
// agents, or positions read back from a replay recording). ADensityHeatmap measures with one per level
// (FDensityProbe::FromHeatmapLevels), so probes made that way always agree with it.

#pragma once

#include "CoreMinimal.h"
#include "DensityHeatmapTypes.h"
#include "FruinScale.h"

class ADensityHeatmap;
struct FDensityLevelProbe;

struct FDensityProbeResult {
	/** The peak cell's density, people/m². Measured with Fruin tables, the peak is the cell at the worst level of service by
	 * its own kind of area (FFruinScale::GetLevelValue), which may not be the densest; without, the densest */
	float PeakDensity = 0.f;
	/** The peak cell's FFruinScale::GetLevelValue by its kind of area (the walkway table when measured without tables) */
	float PeakLevelValue = 0.f;
	EFruinAreaType PeakAreaType = EFruinAreaType::Walkway;
	/**
	 * The peak cell's centre across the floor (X/Y), at the height of the people in it: the mean Z of the positions
	 * weighted by what each put into that cell (their bilinear 2x2 footprint, as counted). The box's bottom if nobody
	 * weighs in; ZeroVector when the peak is 0.
	 */
	FVector PeakLocation = FVector::ZeroVector;
};

class CROWDHEATMAP_API FDensityProbe {
public:
	/**
	 * The measured box: AreaTransform is the box's world transform, Extent its unscaled half size (cm), like a
	 * UBoxComponent's transform and unscaled extent (the transform's scale stretches the box and its cells, as on the
	 * component). CellSize is the width of one cell in cm; cells are stretched slightly so a whole number fills the box.
	 */
	void Configure(const FTransform& AreaTransform, const FVector& Extent, float CellSize);

	/**
	 * A probe over the heatmap's whole box and cells (its Area and CellSize): all its levels added together and every cell
	 * a walkway. Matches the heatmap only when it has no levels and no area boxes; FromHeatmapLevels is what it measures with
	 */
	static FDensityProbe FromHeatmap(const ADensityHeatmap& Heatmap);

	/**
	 * One probe per level of the heatmap (lowest first; one over the whole area if it has no levels): over its area between
	 * the band's bottom and top (HeatmapLevels::GetBands), with the cells' kinds of area from its area boxes. The heatmap
	 * measures with these, so probes made here give its numbers.
	 */
	static TArray<FDensityLevelProbe> FromHeatmapLevels(const ADensityHeatmap& Heatmap);

	bool IsConfigured() const { return !Counts.IsEmpty(); }

	/**
	 * A position exactly at the box's top counts in it (true, the default) or not (false: a level's band, whose top is the
	 * next level's bottom, so a position is in one level only). Its bottom always counts.
	 */
	void SetIncludesTop(bool bInIncludesTop) { bIncludesTop = bInIncludesTop; }

	/**
	 * People per m² per cell for these positions (each split bilinearly across the 4 nearest cells, positions outside
	 * the box ignored). Returns the peak and where it is: the centre of the peak cell across the floor, at the height
	 * of the positions that weigh into it (see FDensityProbeResult::PeakLocation). With Scales, the peak is the cell at the
	 * worst level of service by its kind of area (SetAreaTypes); without, the densest.
	 */
	FDensityProbeResult Measure(TConstArrayView<FVector> Positions, const FFruinScales* Scales = nullptr);

	/**
	 * Gives each cell the kind of area of the last box in Boxes whose footprint holds its centre and whose height reaches
	 * into this probe's box (later boxes win); walkway where none does. Kept until the next call or Configure.
	 */
	void SetAreaTypes(TConstArrayView<FDensityAreaBox> Boxes);

	/** A cell's kind of area (walkway for an invalid cell) */
	EFruinAreaType GetAreaType(int32 Cell) const {
		return AreaTypes.IsValidIndex(Cell) ? EFruinAreaType(AreaTypes[Cell]) : EFruinAreaType::Walkway;
	}

	/** Per cell, row by row (index Y * GridX + X), from the last Measure */
	TConstArrayView<float> GetDensities() const { return Densities; }
	int32 GetGridX() const { return GridX; }
	int32 GetGridY() const { return GridY; }

	/** Density from the last Measure in the cell nearest to a world location (as ADensityHeatmap::GetDensityAt), 0 outside the box */
	float GetDensityAt(const FVector& WorldLocation) const;

	/** Index (Y * GridX + X) of the cell nearest to a world location; INDEX_NONE outside the box or when not configured */
	int32 GetCellIndex(const FVector& WorldLocation) const;

	const FTransform& GetAreaTransform() const { return AreaTransform; }
	const FVector& GetExtent() const { return Extent; }
	float GetCellSize() const { return CellSize; }

	// Lower level, used by ADensityHeatmap for its own sums: clear the counts, splat one position, read them, and the
	// area of one cell to turn a count into a density
	void ResetCounts();
	void AddPosition(const FVector& WorldLocation);
	TConstArrayView<float> GetCounts() const { return Counts; }
	float GetCellAreaM2() const { return CellAreaM2; }

private:
	/** Location in the box's unscaled local space mapped to continuous cell coordinates (integers are cell centres); false outside the box */
	bool LocalToGrid(const FVector& WorldLocation, float& OutX, float& OutY) const;

	/** The same mapping across the floor, for any location (no box test; X and Y may be outside the grid) */
	void WorldToGridUnclamped(const FVector& WorldLocation, float& OutX, float& OutY) const;

	/** World location of a cell's centre at the box's bottom */
	FVector GetCellCentre(int32 CellX, int32 CellY) const;

	/** Calls Visit(CellIndex, Weight) for the 4 cells a position is split across (clamped at the box's edges); nothing outside the box */
	template <typename FVisit>
	void ForEachSplatCell(const FVector& WorldLocation, FVisit&& Visit) const;

	FTransform AreaTransform;
	FVector Extent = FVector::ZeroVector;
	float CellSize = 100.f;

	int32 GridX = 0;
	int32 GridY = 0;
	float CellAreaM2 = 1.f;

	TArray<float> Counts;
	TArray<float> Densities;
	TArray<uint8> AreaTypes;	// EFruinAreaType per cell; empty until SetAreaTypes (all walkway)
	bool bIncludesTop = true;
};

/** A probe over one level of a heatmap, and that level's height band */
struct FDensityLevelProbe {
	FDensityProbe Probe;
	HeatmapLevels::FBand Band;
};

/**
 * One measured moment: its peak and where it was. Peak is what breaches are found by: for congestion, the worst cell's
 * level of service as a number (FFruinScale::GetLevelValue by its kind of area); Density and AreaType are that cell's.
 */
struct FDensitySample {
	/**
	 * Takes a probe's result (measured with Fruin tables) as this moment's peak when its worst cell is worse than the peak
	 * so far: how a moment over several probes is measured, so everything that does it (congestion markers, the report)
	 * agrees. True when taken.
	 */
	bool KeepWorse(const FDensityProbeResult& Result) {
		if (Result.PeakLevelValue <= Peak) {
			return false;
		}
		Peak = Result.PeakLevelValue;
		Density = Result.PeakDensity;
		AreaType = Result.PeakAreaType;
		Location = Result.PeakLocation;
		return true;
	}

	double Time = 0.0;
	float Peak = 0.f;
	float Density = 0.f;
	EFruinAreaType AreaType = EFruinAreaType::Walkway;
	FVector Location = FVector::ZeroVector;
};

/** A stretch of time with the peak at or above a threshold */
struct FDensityBreach {
	double Start = 0.0;
	double End = 0.0;
	/** The highest sample's Peak, and its Density, AreaType, Location and Time */
	float Peak = 0.f;
	float PeakDensity = 0.f;
	EFruinAreaType PeakAreaType = EFruinAreaType::Walkway;
	FVector PeakLocation = FVector::ZeroVector;
	double PeakTime = 0.0;
};

struct CROWDHEATMAP_API FDensityBreachScanner {
	/**
	 * Runs of samples with Peak >= Threshold (samples in time order). A run lasts from its first sample above to the
	 * first sample below (or the last sample). Runs separated by gaps shorter than MergeGapSeconds are joined; runs
	 * shorter than MinSeconds (after joining) are dropped. Peak and the rest = the highest sample in the run.
	 */
	static TArray<FDensityBreach> Scan(TConstArrayView<FDensitySample> Samples, float Threshold, float MinSeconds, float MergeGapSeconds);
};
