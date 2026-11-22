// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "DensityHeatmapTypes.h"
#include "DensityProbe.h"
#include "GameFramework/Actor.h"
#include "MassEntityQuery.h"
#include "DensityHeatmap.generated.h"

class UBoxComponent;
class UDecalComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UTexture2D;

/**
 * One level's grid of a heatmap: its probe (the area cut down to the level's height band), its densities, and the texture
 * and floor decal drawing it. A heatmap without levels has one, over its whole area.
 */
USTRUCT()
struct FDensityHeatmapLayer
{
	GENERATED_BODY()

	FDensityProbe Probe;
	HeatmapLevels::FBand Band;

	TArray<float> LiveDensity;
	TArray<double> DensityTimeSum;

	// At the last refresh: the densest cell, and the cell at the worst level of service by its own kind of area
	float PeakDensity = 0.f;
	float WorstLosValue = 0.f;
	float WorstDensity = 0.f;
	EFruinAreaType WorstAreaType = EFruinAreaType::Walkway;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> Texture;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> MID;

	UPROPERTY(Transient)
	TObjectPtr<UDecalComponent> Decal;
};

/** One level's peaks (ADensityHeatmap::GetLevelPeaks) */
struct FHeatmapLevelPeak
{
	/** Index in GetLevels(); INDEX_NONE for a heatmap without levels */
	int32 LevelIndex = INDEX_NONE;
	float PeakDensity = 0.f;
	/** The cell at the worst level of service (LOS) by its own kind of area: that LOS ('A'-'F'), as a number, its density and kind */
	TCHAR WorstLos = TEXT('A');
	float WorstLosValue = 0.f;
	float WorstDensity = 0.f;
	EFruinAreaType WorstAreaType = EFruinAreaType::Walkway;
};

/**
 * Counts agents inside the Area box on a grid, converts to people per square metre,
 * and projects the result onto the floor with a decal. The grid maths is an FDensityProbe per level, so probes made with
 * FDensityProbe::FromHeatmapLevels measure the same numbers.
 *
 * Levels (a platform above a concourse): each level has its own grid and decal, over the agents in its height band
 * (HeatmapLevels::GetBands), so stacked floors aren't added together. Cells are coloured by the Fruin table of their kind
 * of area (Scales): walkway, or what the area boxes given by SetAreaBoxes make them (escalators, Density Area objects).
 */
UCLASS()
class CROWDHEATMAP_API ADensityHeatmap : public AActor
{
	GENERATED_BODY()

public:
	// Sets default values for this actor's properties
	ADensityHeatmap();

	// Region that is measured. Agents outside the box (including above/below it) are ignored.
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Heatmap")
	TObjectPtr<UBoxComponent> Area;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Heatmap")
	TObjectPtr<UDecalComponent> Decal;

	// Pawns of this class are counted. Player-controlled pawns are always skipped.
	UPROPERTY(EditAnywhere, Category = "Heatmap")
	TSubclassOf<APawn> AgentClass;

	// Width of one grid cell in cm
	UPROPERTY(EditAnywhere, Category = "Heatmap", meta = (ClampMin = "10"))
	float CellSize = 100.f;

	// Seconds between samples
	UPROPERTY(EditAnywhere, Category = "Heatmap", meta = (ClampMin = "0.02"))
	float UpdateInterval = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Heatmap")
	EHeatmapMode Mode = EHeatmapMode::Live;

	// Live mode: time in seconds for the map to catch up with a change. 0 = no smoothing.
	UPROPERTY(EditAnywhere, Category = "Heatmap", meta = (ClampMin = "0"))
	float SmoothingTime = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Heatmap")
	EHeatmapColorScale ColorScale = EHeatmapColorScale::FruinLOS;

	// The densities each level of service starts at, per kind of area (FruinLOS colours, congestion). At runtime change
	// them with ApplySettings
	UPROPERTY(EditAnywhere, Category = "Heatmap")
	FFruinScales Scales;

	// The station's levels, each measured and drawn on its own; none: one level over the whole area. At runtime change them
	// with SetLevels or ApplySettings
	UPROPERTY(EditAnywhere, Category = "Heatmap")
	TArray<FHeatmapLevel> Levels;

	// Gradient scale: density (people/m^2) drawn as full red
	UPROPERTY(EditAnywhere, Category = "Heatmap", meta = (ClampMin = "0.1"))
	float MaxDensity = 2.5f;

	// Deferred decal material with a "HeatmapTex" texture parameter
	UPROPERTY(EditAnywhere, Category = "Heatmap")
	TObjectPtr<UMaterialInterface> HeatmapMaterial;

	// Shows or hides every level's colours (levels hidden in their settings stay hidden)
	UFUNCTION(BlueprintCallable, Category = "Heatmap")
	void SetHeatmapVisible(bool bVisible);
	bool IsHeatmapVisible() const { return bHeatmapVisible; }

	// The editable settings as they are now, and all of them changed at once (made valid first); the map is redrawn
	FDensityHeatmapSettings GetSettings() const;
	void ApplySettings(const FDensityHeatmapSettings& Settings);

	// Changes the levels: the grids are made again (empty)
	void SetLevels(const TArray<FHeatmapLevel>& NewLevels);
	const TArray<FHeatmapLevel>& GetLevels() const { return Levels; }

	// Boxes making parts of the area another kind of area (later ones win where they overlap); the rest is walkway
	void SetAreaBoxes(TArray<FDensityAreaBox> Boxes);
	TConstArrayView<FDensityAreaBox> GetAreaBoxes() const { return AreaBoxes; }

	// Goes up whenever what is measured changes in a way the Area and CellSize don't show: level heights, area boxes, Fruin
	// tables (not a level renamed or hidden)
	uint32 GetSetupRevision() const { return SetupRevision; }

	// Each level's height band, lowest first (one over the whole area without levels), and each level's peaks at the last refresh
	TArray<HeatmapLevels::FBand> GetLevelBands() const;
	TArray<FHeatmapLevelPeak> GetLevelPeaks() const;

	// The grids themselves (probe, densities, texture, decal), lowest first. For tests: other code uses the bands and peaks
	TConstArrayView<FDensityHeatmapLayer> GetLevelLayers() const { return LevelLayers; }

	// Moves and resizes the measured area 
	void SetArea(const FVector& Center, const FVector& HalfSize);

	// Displayed density (people/m^2) at a world location (on the level whose band holds its height), 0 if outside the area
	UFUNCTION(BlueprintPure, Category = "Heatmap")
	float GetDensityAt(const FVector& WorldLocation) const;

	// The kind of area and the level of service ('A'-'F', by that kind's table) of the displayed density at a world location
	EFruinAreaType GetAreaTypeAt(const FVector& WorldLocation) const;
	TCHAR GetLevelOfServiceAt(const FVector& WorldLocation) const;

	// Highest displayed density (people/m^2) in any cell at the last sample
	UFUNCTION(BlueprintPure, Category = "Heatmap")
	float GetPeakDensity() const { return PeakDensity; }

	// The worst level of service (LOS) of any cell at the last sample, each by its own kind of area's table ('A'-'F')
	TCHAR GetWorstLos() const;


	UFUNCTION(BlueprintCallable, Category = "Heatmap")
	void ResetCumulative();

	// Clears the live and the cumulative map at once, e.g. when the simulation restarts with no agents
	void ResetDensity();

	// A recorded moment (crowd replay): the live map shows these agent positions (unsmoothed), and the cumulative map
	// counts them for Dt seconds (0: the live map only). Mass agents only; call RefreshDisplay after the last one.
	void AddRecordedSample(TConstArrayView<FVector> Positions, double Dt);

	// Redraws the map now and updates the peak, e.g. after AddRecordedSample while paused (the heatmap doesn't tick then)
	void RefreshDisplay();

	virtual void OnConstruction(const FTransform& Transform) override;

protected:
	// Called when the game starts or when spawned
	virtual void BeginPlay() override;

public:
	// Called every frame
	virtual void Tick(float DeltaTime) override;

private:
	// Makes the levels' grids for the area, levels, cell size and area boxes as they are now. A level whose number of cells
	// is unchanged keeps its densities (the area only moved), unless bClear; others start empty
	void RebuildLayers(bool bClear);
	// The probes keep the Area's transform from RebuildLayers: made again if the area has been moved, turned or resized
	// since (e.g. SetActorLocation), so the heatmap always measures where it is
	void SyncLayersWithArea();
	// Puts a level's decal over its band and gives it its texture
	void SetUpLayerDecal(FDensityHeatmapLayer& Layer, int32 LayerIndex);
	void UpdateDecalVisibility();
	void Sample(float DeltaTime);

	// Every probe's counts cleared, then a position added to each (each takes it only if it's in its band)
	void ResetCounts();
	void AddPosition(const FVector& WorldLocation);
	// The counts of the last positions added turned into densities: the live map follows them by Alpha (1: at once), the
	// cumulative map counts them for Dt seconds
	void AccumulateCounts(float Alpha, double Dt);

	void UploadTextures();
	float GetShownDensity(const FDensityHeatmapLayer& Layer, int32 Cell) const;
	FColor DensityToColor(float Value, EFruinAreaType AreaType) const;
	// The layer whose band holds a world location's height and its cell there; null outside the area
	const FDensityHeatmapLayer* FindLayerAt(const FVector& WorldLocation, int32& OutCell) const;

	// One grid per level, lowest first (one over the whole area without levels)
	UPROPERTY(Transient)
	TArray<FDensityHeatmapLayer> LevelLayers;

	TArray<FDensityAreaBox> AreaBoxes;
	uint32 SetupRevision = 0;

	// What the layers were built for (SyncLayersWithArea)
	FTransform BuiltAreaTransform;
	FVector BuiltExtent = FVector::ZeroVector;
	float BuiltCellSize = 0.f;

	double SampledTime = 0.0;
	float PeakDensity = 0.f;
	float TimeSinceSample = 0.f;
	bool bHeatmapVisible = true;

	// Query for every Mass entity's transform: built on the first sample (the entity manager may not be ready in BeginPlay),
	// not on every sample
	FMassEntityQuery AgentQuery;
	bool bAgentQueryReady = false;

};
