#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "CrowdHeatmapSettings.generated.h"

/** The Fruin level from which a crowd counts as congested, or Off */
UENUM()
enum class ECongestionLevel : uint8 {
	Off,
	D,
	E,
	F
};

/**
 * The level as FFruinScale::GetLevelValue counts (D 3, E 4, F 5): a cell is congested when its density's level value by
 * its own kind of area's table reaches it. Off: TNumericLimits<float>::Max(), so nothing reaches it
 */
CROWDHEATMAP_API float GetCongestionThreshold(ECongestionLevel Level);

/** 'D', 'E' or 'F'; 0 for Off */
CROWDHEATMAP_API TCHAR GetCongestionLetter(ECongestionLevel Level);

/** "Off", "D", "E" or "F": for menus, metrics and labels */
CROWDHEATMAP_API FString GetCongestionLevelName(ECongestionLevel Level);

/**
 * Settings for the density heatmap's congestion detection (Project Settings -> Game -> Crowd Heatmap). Baked into the
 * packaged .exe.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Crowd Heatmap"))
class CROWDHEATMAP_API UCrowdHeatmapSettings : public UDeveloperSettings {
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Game"); }

	static const UCrowdHeatmapSettings* Get() { return GetDefault<UCrowdHeatmapSettings>(); }

	// A crowd is congested where a cell reaches this Fruin level by its kind of area's table (walkway E: 1.08 people/m²,
	// stairway E: 1.54, queuing E: 3.59 with the standard tables): the analysis report's problem areas. The replay
	// timeline marks every level D to F in its own colour, whatever this is
	UPROPERTY(Config, EditAnywhere, Category = "Congestion")
	ECongestionLevel CongestionLevel = ECongestionLevel::E;

	// Shorter stretches at or above the level aren't counted as congestion
	UPROPERTY(Config, EditAnywhere, Category = "Congestion", meta = (ClampMin = "0", Units = "s"))
	float MinCongestionSeconds = 2.f;

	// Stretches of congestion with a shorter gap between them count as one
	UPROPERTY(Config, EditAnywhere, Category = "Congestion", meta = (ClampMin = "0", Units = "s"))
	float CongestionMergeGap = 1.f;
};
