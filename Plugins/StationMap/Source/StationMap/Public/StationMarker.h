// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "StationMarker.generated.h"

class AOsmMapActor;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UProceduralMeshComponent;
class UTextRenderComponent;

/**
 * A clickable station on the OSM station map. It highlights the station's real footprint with a tinted block and a
 * name label: the building OsmBuildingId, or else the station's own outline (StationId), or else a round pad where the
 * marker stands. Hovering brightens it; clicking opens the station's simulation (TargetStation) through
 * UStationBrowserSubsystem, which remembers the map so the simulation can return to it.
 *
 * UStationBrowserSubsystem spawns one for each station the map shows (MakeStationMarkerSpecs) and fills these in from
 * the station list (Project Settings -> Game -> Station Map); a marker placed in the level on the same building is
 * updated instead.
 *
 * Needs a player controller with click events on; hover comes from the controller calling SetHovered
 * (AStationBrowserController).
 */
UCLASS()
class STATIONMAP_API AStationMarker : public AActor
{
	GENERATED_BODY()

public:
	AStationMarker();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Station")
	FString StationName = TEXT("Punggol MRT");

	// OSM building whose footprint is highlighted (default: Punggol MRT). 0 = none (StationId's outline, or a pad).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Station")
	int64 OsmBuildingId = 35091648;

	// The station in the map's database (FOsmStation::Id), whose outline, or else a pad at the marker, is shown when
	// there is no building. Set by UStationBrowserSubsystem: it's a row number in this database, which changes when the
	// database is rebuilt. 0 = none (a station only from the station list: without its building nothing is shown).
	UPROPERTY(VisibleInstanceOnly, Transient, BlueprintReadOnly, Category = "Station")
	int64 StationId = 0;

	// Station opened on click: the name of its layout in StationLayouts/. Empty = no simulation yet (shown grey).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Station")
	FString TargetStation;

	// Map the footprint is read from. Empty = the first OSM map in the level.
	UPROPERTY(EditAnywhere, Category = "Station")
	TObjectPtr<AOsmMapActor> Map;

	// Height of the highlight block above street level, in cm
	UPROPERTY(EditAnywhere, Category = "Station", meta = (ClampMin = "100"))
	float HighlightHeightCm = 1500.f;

	// Radius of the round pad shown for a station with neither a building nor an outline, in cm
	UPROPERTY(EditAnywhere, Category = "Station", meta = (ClampMin = "100"))
	float PadRadiusCm = 3000.f;

	// Label text height in cm
	UPROPERTY(EditAnywhere, Category = "Station", meta = (ClampMin = "100"))
	float LabelSizeCm = 2500.f;

	// A station without a simulation shows its label only while hovered or with the camera below this height (m), so
	// a map with many stations isn't covered in labels. Stations with a simulation always show theirs.
	UPROPERTY(EditAnywhere, Category = "Station", meta = (ClampMin = "0"))
	float LabelMaxAltitudeM = 1200.f;

	// Tint colours; alpha is the opacity
	UPROPERTY(EditAnywhere, Category = "Station")
	FLinearColor Color = FLinearColor(0.1f, 0.55f, 1.f, 0.45f);

	UPROPERTY(EditAnywhere, Category = "Station")
	FLinearColor HoverColor = FLinearColor(0.35f, 0.85f, 1.f, 0.75f);

	UPROPERTY(EditAnywhere, Category = "Station")
	FLinearColor NoSimulationColor = FLinearColor(0.5f, 0.5f, 0.5f, 0.35f);

	// Translucent material with "Color" and "Opacity" parameters (default: the throughput gate's M_ThroughputTint)
	UPROPERTY(EditAnywhere, Category = "Station")
	TObjectPtr<UMaterialInterface> TintMaterial;

	UFUNCTION(BlueprintPure, Category = "Station")
	bool HasSimulation() const { return !TargetStation.IsEmpty(); }

	// Opens TargetStation (does nothing when there is none)
	UFUNCTION(BlueprintCallable, Category = "Station")
	void OpenSimulation();

	// Brighter tint and a hand cursor while the mouse is over the station (called by AStationBrowserController)
	void SetHovered(bool bInHovered);

	// False when there was nothing to highlight (its building isn't in the map's database and it has no station point);
	// such a marker is hidden
	bool HasFootprint() const { return bHasFootprint; }

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;
	virtual void NotifyActorOnClicked(FKey ButtonPressed) override;

private:
	void BuildHighlight();
	// The footprint to highlight, in world space: the building, else the station's outline, else (for a station in the
	// database) a pad around the marker. Empty if there's none of these.
	TArray<FVector> FindFootprint();
	void UpdateTint();
	void UpdateLabelVisibility();

	UPROPERTY(VisibleAnywhere, Category = "Station")
	TObjectPtr<UProceduralMeshComponent> Highlight;

	UPROPERTY(VisibleAnywhere, Category = "Station")
	TObjectPtr<UTextRenderComponent> Label;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> TintMID;

	bool bHovered = false;
	bool bHasFootprint = false;
};
