// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "DensityProbe.h"
#include "GameFramework/Actor.h"
#include "MassEntityQuery.h"
#include "DensityHeatmap.generated.h"

class UBoxComponent;
class UDecalComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UTexture2D;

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
	// Fruin walkway Level of Service bands A-F
	FruinLOS
};

/**
 * Counts agents inside the Area box on a grid, converts to people per square metre,
 * and projects the result onto the floor with a decal. The grid maths is an FDensityProbe, so a probe made with
 * FDensityProbe::FromHeatmap measures the same numbers.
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

	// Gradient scale: density (people/m^2) drawn as full red
	UPROPERTY(EditAnywhere, Category = "Heatmap", meta = (ClampMin = "0.1"))
	float MaxDensity = 2.5f;

	// Deferred decal material with a "HeatmapTex" texture parameter
	UPROPERTY(EditAnywhere, Category = "Heatmap")
	TObjectPtr<UMaterialInterface> HeatmapMaterial;

	UFUNCTION(BlueprintCallable, Category = "Heatmap")
	void SetHeatmapVisible(bool bVisible);

	// Moves and resizes the measured area 
	void SetArea(const FVector& Center, const FVector& HalfSize);

	// Displayed density (people/m^2) at a world location, 0 if outside the area
	UFUNCTION(BlueprintPure, Category = "Heatmap")
	float GetDensityAt(const FVector& WorldLocation) const;

	// Highest displayed density (people/m^2) in any cell at the last sample
	UFUNCTION(BlueprintPure, Category = "Heatmap")
	float GetPeakDensity() const { return PeakDensity; }

	// Fruin walkway level of service, 'A' (free) to 'F' (jammed), of a density in people/m^2 (the FruinLOS colours)
	static TCHAR GetFruinLevel(float Density) { return FruinLOS::GetLevel(Density); }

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
	void InitGrid();
	// The probe keeps the Area's transform from InitGrid: set it up again if the area has been moved, turned or resized
	// since (e.g. SetActorLocation), so the heatmap always measures where it is
	void SyncGridWithArea();
	void Sample(float DeltaTime);

	void UploadTexture();
	float GetShownDensity(int32 Cell) const;
	FColor DensityToColor(float Value) const;

	// The grid over Area, set up by InitGrid: the counts of the last sample (each agent split across the 4 nearest
	// cells) and the cell maths
	FDensityProbe Probe;

	TArray<float> LiveDensity;
	TArray<double> DensityTimeSum;
	double SampledTime = 0.0;

	float PeakDensity = 0.f;
	float TimeSinceSample = 0.f;

	// Query for every Mass entity's transform: built on the first sample (the entity manager may not be ready in BeginPlay),
	// not on every sample
	FMassEntityQuery AgentQuery;
	bool bAgentQueryReady = false;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> HeatmapTexture;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> HeatmapMID;
};
