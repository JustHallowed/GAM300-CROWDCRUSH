#pragma once

#include "CoreMinimal.h"
#include "CrowdReportTypes.h"
#include "Engine/DeveloperSettings.h"
#include "CrowdReportSettings.generated.h"

/**
 * Settings for the pedestrian flow analysis report (Project Settings -> Game -> Crowd Report). Baked into the packaged
 * .exe. The congestion level, minimum duration and merge gap come from Crowd Heatmap, as for the timeline markers. The
 * station as a whole is graded spot by spot with its heatmaps' own Fruin tables; the tables here grade areas. Defaults: FCrowdReportParams's (the constructor copies them).
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Crowd Report"))
class CROWDREPORT_API UCrowdReportSettings : public UDeveloperSettings {
	GENERATED_BODY()

public:
	UCrowdReportSettings();

	virtual FName GetCategoryName() const override { return TEXT("Game"); }

	static const UCrowdReportSettings* Get() { return GetDefault<UCrowdReportSettings>(); }

	// Fruin walkway by default
	UPROPERTY(Config, EditAnywhere, Category = "LOS thresholds")
	FCrowdLOSTable Circulation;

	// Fruin queuing by default
	UPROPERTY(Config, EditAnywhere, Category = "LOS thresholds")
	FCrowdLOSTable Waiting;

	// Fruin stairway by default
	UPROPERTY(Config, EditAnywhere, Category = "LOS thresholds")
	FCrowdLOSTable Staircase;

	// Fruin queuing by default (the landing)
	UPROPERTY(Config, EditAnywhere, Category = "LOS thresholds")
	FCrowdLOSTable Escalator;

	// Fruin queuing by default (the lobby)
	UPROPERTY(Config, EditAnywhere, Category = "LOS thresholds")
	FCrowdLOSTable Lift;

	// A problem area lasting at least this long is sustained, otherwise temporary
	UPROPERTY(Config, EditAnywhere, Category = "Report", meta = (ClampMin = "0", Units = "s"))
	float SustainedSeconds;

	// The peak surge KPI: the largest rise in agents within a window this long
	UPROPERTY(Config, EditAnywhere, Category = "Report", meta = (ClampMin = "1", Units = "s"))
	float SurgeWindowSeconds;

	// Length of one point of the density-over-time charts
	UPROPERTY(Config, EditAnywhere, Category = "Report", meta = (ClampMin = "0.5", Units = "s"))
	float BucketSeconds;

	// Journeys: moving slower than this between two recorded samples counts as waiting
	UPROPERTY(Config, EditAnywhere, Category = "Journeys", meta = (ClampMin = "0", Units = "cm/s"))
	float WaitingSpeed;

	// Gates: how far above or below the plane's centre height a crossing still counts (recorded positions are agents' origins)
	UPROPERTY(Config, EditAnywhere, Category = "Gates", meta = (ClampMin = "0", Units = "cm"))
	float GateHeightTolerance;

	// Gates: an agent counts at most once per gate within this time (jitter on the plane)
	UPROPERTY(Config, EditAnywhere, Category = "Gates", meta = (ClampMin = "0", Units = "s"))
	float RecrossSeconds;

	// Gates: Fruin walkway flow levels, people per metre of width per minute (the fields read as the lowest flow of B to F)
	UPROPERTY(Config, EditAnywhere, Category = "Gates")
	FCrowdLOSTable GateFlowTable;

	const FCrowdLOSTable& GetTable(ECrowdAreaType Type) const;
};
