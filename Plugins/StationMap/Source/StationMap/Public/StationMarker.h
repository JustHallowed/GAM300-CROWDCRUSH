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
 * A clickable station on the OSM station map. It highlights the station's real footprint (OsmBuildingId, read
 * from the map's database) with a tinted block and a name label. Hovering brightens it; clicking opens the
 * station's simulation (TargetStation) through UStationBrowserSubsystem, which remembers the map so the
 * simulation can return to it.
 *
 * StationName and TargetStation are replaced by the station list (Project Settings -> Game -> Station Map) when the
 * list has this building, and the list spawns markers for buildings without one.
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

	// OSM building whose footprint is highlighted (default: Punggol MRT)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Station")
	int64 OsmBuildingId = 35091648;

	// Station opened on click: the name of its layout in StationLayouts/. Empty = no simulation yet (shown grey).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Station")
	FString TargetStation;

	// Map the footprint is read from. Empty = the first OSM map in the level.
	UPROPERTY(EditAnywhere, Category = "Station")
	TObjectPtr<AOsmMapActor> Map;

	// Height of the highlight block above street level, in cm
	UPROPERTY(EditAnywhere, Category = "Station", meta = (ClampMin = "100"))
	float HighlightHeightCm = 1500.f;

	// Label text height in cm
	UPROPERTY(EditAnywhere, Category = "Station", meta = (ClampMin = "100"))
	float LabelSizeCm = 2500.f;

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

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;
	virtual void NotifyActorOnClicked(FKey ButtonPressed) override;

private:
	void BuildHighlight();
	void UpdateTint();

	UPROPERTY(VisibleAnywhere, Category = "Station")
	TObjectPtr<UProceduralMeshComponent> Highlight;

	UPROPERTY(VisibleAnywhere, Category = "Station")
	TObjectPtr<UTextRenderComponent> Label;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> TintMID;

	bool bHovered = false;
};
