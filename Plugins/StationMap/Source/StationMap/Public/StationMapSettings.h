// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "StationMapSettings.generated.h"

/** One clickable station on the OSM station map and the station it opens. */
USTRUCT()
struct STATIONMAP_API FStationMapEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Station")
	FString StationName;

	// OSM building whose footprint is highlighted: the "Way" number of the building on openstreetmap.org.
	// It must be inside the map's database (Content/OsmData).
	UPROPERTY(EditAnywhere, Category = "Station")
	int64 OsmBuildingId = 0;

	// Station opened on click: the name of its layout in StationLayouts/ (as listed in the start menu), e.g. "DemoWalk".
	// Empty = no simulation yet (shown grey).
	UPROPERTY(EditAnywhere, Category = "Station")
	FString TargetStation;
};

/**
 * The OSM station map level, which stations it shows and the station each one opens (Project Settings -> Game ->
 * Station Map). Saved in DefaultGame.ini, so it ships in the .exe. Adding a station is one row here:
 * UStationBrowserSubsystem spawns a marker for it on the map, or updates the marker already placed on that building.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Station Map"))
class STATIONMAP_API UStationMapSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UStationMapSettings();

	// Level the start menu's Station Map button opens (game mode override: AStationBrowserGameMode)
	UPROPERTY(Config, EditAnywhere, Category = "Map")
	TSoftObjectPtr<UWorld> MapLevel;

	UPROPERTY(Config, EditAnywhere, Category = "Stations")
	TArray<FStationMapEntry> Stations;
};
