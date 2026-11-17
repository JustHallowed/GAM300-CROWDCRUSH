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

/** Lowest density (people/m²) of the level; Off: TNumericLimits<float>::Max(), so nothing reaches it */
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

	// A crowd is congested where the peak density reaches this Fruin walkway level (D 0.72, E 1.08, F 2.17 people/m²)
	UPROPERTY(Config, EditAnywhere, Category = "Congestion")
	ECongestionLevel CongestionLevel = ECongestionLevel::E;

	// Shorter stretches at or above the level aren't counted as congestion
	UPROPERTY(Config, EditAnywhere, Category = "Congestion", meta = (ClampMin = "0", Units = "s"))
	float MinCongestionSeconds = 2.f;

	// Stretches of congestion with a shorter gap between them count as one
	UPROPERTY(Config, EditAnywhere, Category = "Congestion", meta = (ClampMin = "0", Units = "s"))
	float CongestionMergeGap = 1.f;
};
