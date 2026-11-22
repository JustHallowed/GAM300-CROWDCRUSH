#pragma once

#include "CoreMinimal.h"
#include "DensityHeatmapTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "HeatmapLayoutSubsystem.generated.h"

class ADensityHeatmap;
class ANavigationData;

/**
 * The layout's side of the density heatmaps (CrowdHeatmap knows nothing of layouts, escalators or the navmesh):
 * - their settings (Fruin tables, levels, colours, mode, cell size), saved with the layout and edited in the Heatmap panel,
 *   given to every ADensityHeatmap in the world (the runtime one URuntimeHeatmapSubsystem makes, or the level's own);
 * - the kinds of area: every escalator's walkway is a stairway, every Density Area object (ADensityArea) its own kind,
 *   later layout objects winning (ADensityHeatmap::SetAreaBoxes), refreshed every RefreshInterval;
 * - the levels: while bAutoLevels, found in the navmesh's flat walkable heights (HeatmapLevels::Detect) whenever it has
 *   finished building; editing them by hand turns that off, DetectLevels turns it on again.
 */
UCLASS()
class LAYOUTEDITOR_API UHeatmapLayoutSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** Edits made while paused show at once, and the navmesh rebuilds while paused */
	virtual bool IsTickableWhenPaused() const override { return true; }

	const FDensityHeatmapSettings& GetSettings() const { return Settings; }

	/** Changes the settings (made valid) and gives them to every heatmap. Levels added, removed or moved here count as edited
	 * by hand (bAutoLevels off); renaming or hiding one doesn't */
	void SetSettings(const FDensityHeatmapSettings& NewSettings);

	/** The levels are found in the navmesh (true) or were set by hand (false) */
	bool AreLevelsAuto() const { return bAutoLevels; }

	/** Finds the levels in the navmesh now and keeps doing so after every rebuild (bAutoLevels on). False if the navmesh had
	 * no flat area big enough for a level (the levels are left as they were) */
	bool DetectLevels();

	/** A loaded layout's settings and whether its levels are found automatically (FLayoutSaveLoad) */
	void ApplyLayoutSettings(const FDensityHeatmapSettings& NewSettings, bool bNewAutoLevels);

	/** Every heatmap in the world */
	TArray<ADensityHeatmap*> GetHeatmaps() const;

	/** The kinds-of-area boxes given to the heatmaps: escalators (stairway), then Density Areas in layout order */
	TArray<FDensityAreaBox> CollectAreaBoxes() const;

	/** The flat walkable patches of the navmesh within Bounds (polygons tilted under MaxFlatSlopeDegrees) */
	static TArray<HeatmapLevels::FWalkablePatch> CollectWalkablePatches(const UWorld& World, const FBox& Bounds);

	/** Polygons steeper than this aren't floors (escalator ramps, slopes) */
	static constexpr double MaxFlatSlopeDegrees = 10.0;

	/** Seconds between refreshes of the area boxes and checks for new heatmaps */
	static constexpr float RefreshInterval = 0.5f;

	/** Seconds after the navmesh finished building before the levels are detected (rebuilds come in bursts) */
	static constexpr float DetectDelay = 0.5f;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** The settings and area boxes given to every heatmap that hasn't got them yet (new ones), and all of them if bForce */
	void ApplyToHeatmaps(bool bForce);

	UFUNCTION()
	void HandleNavigationGenerationFinished(ANavigationData* NavData);

	FDensityHeatmapSettings Settings;
	bool bAutoLevels = true;

	/** No layout has set the settings yet: the first heatmap seen (a level's own) gives its own */
	bool bSettingsFromLayout = false;

	/** Heatmaps that have the current settings */
	TSet<TWeakObjectPtr<ADensityHeatmap>> HeatmapsWithSettings;

	TArray<FDensityAreaBox> LastAreaBoxes;
	float TimeUntilRefresh = 0.f;

	/** Seconds until a pending detection runs; negative: none pending */
	float TimeUntilDetect = -1.f;
};
