// What a density heatmap is set up with: its levels (floors stacked in one station), the boxes giving parts of it a kind of
// area (each judged by its own Fruin table), and its editable settings, as the layout editor saves them. Plus the pure
// maths behind levels: each level's height band, and finding the levels in a station's walkable heights.

#pragma once

#include "CoreMinimal.h"
#include "FruinScale.h"
#include "DensityHeatmapTypes.generated.h"

UENUM(BlueprintType)
enum class EHeatmapMode : uint8
{
	// Current density, smoothed over SmoothingTime
	Live,
	// Average density since BeginPlay or the last ResetCumulative()
	Cumulative
};

UENUM(BlueprintType)
enum class EHeatmapColorScale : uint8
{
	// Blue -> green -> yellow -> red, with MaxDensity as full red
	Gradient,
	// Fruin Level of Service bands A-F, each cell by the table of its kind of area (walkway, stairway, queuing)
	FruinLOS
};

/**
 * One level of a station (a concourse, a platform above it): the height of its floor. A heatmap with levels measures each
 * on its own grid and draws it on its own floor, so a platform above a concourse isn't added into it. Each level takes
 * the agents from halfway down to the level below up to halfway to the level above (HeatmapLevels::GetBands), so an
 * escalator between two levels is split at its middle.
 */
USTRUCT()
struct CROWDHEATMAP_API FHeatmapLevel {
	GENERATED_BODY()

	UPROPERTY()
	FString Name;

	// World height of its floor, cm
	UPROPERTY()
	float FloorZ = 0.f;

	// Its colours are drawn (hiding one shows the level under it from above)
	UPROPERTY()
	bool bVisible = true;

	bool operator==(const FHeatmapLevel& Other) const {
		return Name == Other.Name && FloorZ == Other.FloorZ && bVisible == Other.bVisible;
	}
};

/**
 * A box whose cells are judged as a kind of area (an escalator: stairway; a Density Area object: what it's set to). Like
 * a UBoxComponent: its world transform (scale stretching it) and unscaled half size. Only its turn about the vertical
 * counts (a pitched or rolled box is taken as if level, GetYawOnlyTransform): it marks the cells whose centre is inside it
 * across the floor, on the levels whose height band it reaches into.
 */
struct CROWDHEATMAP_API FDensityAreaBox {
	FTransform Transform;
	FVector Extent = FVector::ZeroVector;
	EFruinAreaType Type = EFruinAreaType::Walkway;

	/** Its transform with pitch and roll left out: what its footprint and height are measured with */
	FTransform GetYawOnlyTransform() const;

	/** Whether a world point's position across the floor (X, Y) is inside it, whatever the point's height */
	bool ContainsAcross(const FVector& WorldLocation) const;

	/** Its lowest and highest world height */
	void GetHeightRange(double& OutBottom, double& OutTop) const;

	/** Its bounds in the world (taken as level) */
	FBox GetBounds() const;

	bool operator==(const FDensityAreaBox& Other) const;
};

/** A heatmap's editable settings, saved with a layout (ADensityHeatmap::GetSettings / ApplySettings) */
USTRUCT()
struct CROWDHEATMAP_API FDensityHeatmapSettings {
	GENERATED_BODY()

	// The densities each level of service starts at, per kind of area
	UPROPERTY()
	FFruinScales Scales;

	// The station's levels; none: one level over the whole heatmap
	UPROPERTY()
	TArray<FHeatmapLevel> Levels;

	UPROPERTY()
	EHeatmapColorScale ColorScale = EHeatmapColorScale::FruinLOS;

	// Gradient: the density drawn as full red, people/m²
	UPROPERTY()
	float MaxDensity = 2.5f;

	UPROPERTY()
	EHeatmapMode Mode = EHeatmapMode::Live;

	// Live: seconds to catch up with a change (0: none)
	UPROPERTY()
	float SmoothingTime = 1.f;

	// Width of a grid cell, cm
	UPROPERTY()
	float CellSize = 100.f;

	// The limits MakeValid keeps them in (the panel offers the same)
	static constexpr float MinMaxDensity = 0.1f;
	static constexpr float MaxMaxDensity = 20.f;
	static constexpr float MaxSmoothingTime = 10.f;
	static constexpr float MinCellSize = 25.f;
	static constexpr float MaxCellSize = 500.f;
	static constexpr int32 MaxLevels = 16;

	/** Clamps every value to its limits, puts the Fruin tables in order and keeps at most MaxLevels levels */
	void MakeValid();

	bool operator==(const FDensityHeatmapSettings& Other) const;
};

namespace HeatmapLevels {
	/** One level's height band, world cm: from Bottom (in it) to Top (not in it) */
	struct FBand {
		double Bottom = 0.0;
		double Top = 0.0;
		/** Index in the levels given to GetBands (INDEX_NONE: no levels, one band over everything) */
		int32 LevelIndex = INDEX_NONE;
	};

	/**
	 * The bands of the levels (any order) between Bottom and Top, lowest first: each from halfway down to the level below
	 * to halfway up to the level above, the lowest from Bottom and the highest to Top (all within Bottom..Top). No levels:
	 * one band, Bottom to Top.
	 */
	CROWDHEATMAP_API TArray<FBand> GetBands(TConstArrayView<FHeatmapLevel> Levels, double Bottom, double Top);

	/** A flat walkable patch of the station (a navmesh polygon): its height (cm) and area (m²) */
	struct FWalkablePatch {
		double Z = 0.0;
		double AreaM2 = 0.0;
	};

	struct FDetectParams {
		/** Patches less than this far apart in height (cm) are one floor */
		double FloorTolerance = 25.0;
		/** A floor needs at least this much walkable area (m²) to be a level: not a landing, a box top or a stair tread */
		double MinAreaM2 = 20.0;
		/** Floors nearer than this (cm) are one level, at the bigger one's height */
		double MinSeparation = 250.0;
	};

	/** The heights (cm, lowest first, rounded to whole cm) of the levels in the patches: their floors big enough, close ones joined */
	CROWDHEATMAP_API TArray<double> Detect(TConstArrayView<FWalkablePatch> Patches, const FDetectParams& Params = FDetectParams());

	/**
	 * As many levels, each floor within Tolerance (cm) of the other's (in the same order): what decides whether a heatmap's
	 * grids are made again (Tolerance 0), and whether detected levels replace the current ones (FDetectParams::FloorTolerance)
	 */
	CROWDHEATMAP_API bool HaveSameHeights(TConstArrayView<FHeatmapLevel> A, TConstArrayView<FHeatmapLevel> B, double Tolerance = 0.0);

	/** Levels at these heights, named "Level 1", "Level 2"... from the lowest (Previous' names kept where the count is the same) */
	CROWDHEATMAP_API TArray<FHeatmapLevel> MakeLevels(TConstArrayView<double> FloorZs, TConstArrayView<FHeatmapLevel> Previous = {});
}
