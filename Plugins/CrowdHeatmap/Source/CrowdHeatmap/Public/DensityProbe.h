// Density measuring without a world or an actor: people per m² on a grid over a box, from any list of positions (live
// agents, or positions read back from a replay recording). ADensityHeatmap measures with one, so both always agree.

#pragma once

#include "CoreMinimal.h"

class ADensityHeatmap;

struct FDensityProbeResult {
	float PeakDensity = 0.f;
	/**
	 * The densest cell's centre across the floor (X/Y), at the height of the people in it: the mean Z of the positions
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

	/** A probe over the same box and cells as the heatmap's (its Area and CellSize) */
	static FDensityProbe FromHeatmap(const ADensityHeatmap& Heatmap);

	bool IsConfigured() const { return !Counts.IsEmpty(); }

	/**
	 * People per m² per cell for these positions (each split bilinearly across the 4 nearest cells, positions outside
	 * the box ignored). Returns the peak and where it is: the centre of the peak cell across the floor, at the height
	 * of the positions that weigh into it (see FDensityProbeResult::PeakLocation).
	 */
	FDensityProbeResult Measure(TConstArrayView<FVector> Positions);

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
};

/** Fruin walkway level of service, in people/m² */
namespace FruinLOS {
	/** 'A' (free) to 'F' (jammed) */
	CROWDHEATMAP_API TCHAR GetLevel(float Density);

	/** Lowest density of a level: A 0, B 0.31, C 0.43, D 0.72, E 1.08, F 2.17; 0 for anything else */
	CROWDHEATMAP_API float GetMinDensity(TCHAR Level);

	/**
	 * The level's colour, opaque: A green (0,170,60), B (120,200,40), C yellow (240,220,0), D orange (255,140,0),
	 * E red (230,30,20), F purple (150,0,120); grey for anything else. The heatmap draws with it (its own alpha per
	 * level) and the report's pictures and badges use it, so both agree.
	 */
	CROWDHEATMAP_API FColor GetColor(TCHAR Level);
}

/** One measured moment: the peak density and where it was */
struct FDensitySample {
	double Time = 0.0;
	float Peak = 0.f;
	FVector Location = FVector::ZeroVector;
};

/** A stretch of time with the peak density at or above a threshold */
struct FDensityBreach {
	double Start = 0.0;
	double End = 0.0;
	float PeakDensity = 0.f;
	FVector PeakLocation = FVector::ZeroVector;
	double PeakTime = 0.0;
};

struct CROWDHEATMAP_API FDensityBreachScanner {
	/**
	 * Runs of samples with Peak >= Threshold (samples in time order). A run lasts from its first sample above to the
	 * first sample below (or the last sample). Runs separated by gaps shorter than MergeGapSeconds are joined; runs
	 * shorter than MinSeconds (after joining) are dropped. PeakDensity/Location/Time = the highest sample in the run.
	 */
	static TArray<FDensityBreach> Scan(TConstArrayView<FDensitySample> Samples, float Threshold, float MinSeconds, float MergeGapSeconds);
};
