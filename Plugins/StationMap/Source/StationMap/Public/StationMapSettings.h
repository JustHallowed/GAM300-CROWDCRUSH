// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "StationMapSettings.generated.h"

/** A station on the OSM station map and the station layout it opens. */
USTRUCT()
struct STATIONMAP_API FStationMapEntry
{
	GENERATED_BODY()

	// The station's name on the map, matched to a station in the map's database (OSM name, e.g. "Punggol").
	// Case and a trailing "MRT", "LRT" or "Station" don't matter: "Punggol MRT" matches "Punggol".
	UPROPERTY(EditAnywhere, Category = "Station")
	FString StationName;

	// Optional: the OSM building to highlight (its "Way" number on openstreetmap.org), instead of the one the database
	// gives the station. Needed for a station the database doesn't have (e.g. one built without stations). 0 = from
	// the database.
	UPROPERTY(EditAnywhere, Category = "Station")
	int64 OsmBuildingId = 0;

	// Station opened on click: the name of its layout in StationLayouts/ (as listed in the start menu), e.g. "DemoWalk".
	// Empty = no simulation yet (shown grey).
	UPROPERTY(EditAnywhere, Category = "Station")
	FString TargetStation;
};

/**
 * The OSM station map level and the station layout each station opens (Project Settings -> Game -> Station Map).
 * Saved in DefaultGame.ini, so it ships in the .exe. UStationBrowserSubsystem puts a marker on every station in the
 * map's database (bShowAllStations), grey until a row here gives it a layout; making a station clickable is one row.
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

	// Show every station in the map's database, grey when it has no row below. Off: only the stations listed below.
	UPROPERTY(Config, EditAnywhere, Category = "Stations")
	bool bShowAllStations = true;

	UPROPERTY(Config, EditAnywhere, Category = "Stations")
	TArray<FStationMapEntry> Stations;

	// True if two station names are the same station: case and a trailing "MRT", "LRT" or "Station" ignored
	static bool StationNamesMatch(const FString& A, const FString& B);
};
