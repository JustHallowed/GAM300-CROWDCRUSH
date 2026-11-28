#pragma once

#include "CoreMinimal.h"
#include "DensityHeatmapTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "HeatmapLayoutSubsystem.generated.h"

class ADensityHeatmap;
class ANavigationData;
class AStaticMeshActor;
class UMaterialInterface;
class UStaticMesh;
struct FLayoutObject;

/**
 * The layout's side of the density heatmaps (CrowdHeatmap knows nothing of layouts, escalators or the navmesh):
 * - their settings (Fruin tables, levels, colours, mode, cell size), saved with the layout and edited in the Heatmap panel,
 *   given to every ADensityHeatmap in the world (the runtime one URuntimeHeatmapSubsystem makes, or the level's own);
 * - the kinds of area: every escalator's walkway is a stairway, every Density Area object (ADensityArea) its own kind,
 *   later layout objects winning (ADensityHeatmap::SetAreaBoxes), refreshed every RefreshInterval;
 * - the levels: while bAutoLevels, found in the navmesh's flat walkable heights (HeatmapLevels::Detect) whenever it has
 *   finished building; editing them by hand turns that off, DetectLevels turns it on again;
 * - Show areas (the Heatmap panel): each visible level as a see-through plane in its colour across each heatmap, and the
 *   splits halfway between levels as white planes, as transient StaticMeshActors it owns (gone with the world).
 */
UCLASS()
class LAYOUTEDITOR_API UHeatmapLayoutSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	UHeatmapLayoutSubsystem();

	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** Edits made while paused show at once, and the navmesh rebuilds while paused */
	virtual bool IsTickableWhenPaused() const override { return true; }

	const FDensityHeatmapSettings& GetSettings() const { return Settings; }

	/** Changes the settings (made valid) and gives them to every heatmap. Levels added, removed or moved here count as edited
	 * by hand (bAutoLevels off); renaming or hiding one doesn't. The layout then has unsaved changes */
	void SetSettings(const FDensityHeatmapSettings& NewSettings);

	/** The levels are found in the navmesh (true) or were set by hand (false) */
	bool AreLevelsAuto() const { return bAutoLevels; }

	/** Finds the levels in the navmesh now and keeps doing so after every rebuild (bAutoLevels on). False if the navmesh had
	 * no flat area big enough for a level (the levels are left as they were). bByUser (Detect levels): the layout then has
	 * unsaved changes; the automatic detection after a rebuild doesn't count as one */
	bool DetectLevels(bool bByUser = true);

	/** A loaded layout's settings and whether its levels are found automatically (FLayoutSaveLoad) */
	void ApplyLayoutSettings(const FDensityHeatmapSettings& NewSettings, bool bNewAutoLevels);

	/** Every heatmap in the world */
	TArray<ADensityHeatmap*> GetHeatmaps() const;

	/** The kinds-of-area boxes given to the heatmaps: escalators (stairway), then Density Areas in layout order */
	TArray<FDensityAreaBox> CollectAreaBoxes() const;

	/** A kinds-of-area box and what gave it: an escalator (its walkway, a stairway) or a Density Area */
	struct FAreaBoxSource {
		const AActor* Actor = nullptr;
		/** Its layout object, null if it isn't one; points into ULayoutEditorSystem::GetObjects, so only until the layout changes */
		const FLayoutObject* LayoutObject = nullptr;
		FDensityAreaBox Box;
	};

	/** CollectAreaBoxes with what gave each box, in the same order (the analysis report's areas) */
	TArray<FAreaBoxSource> CollectAreaBoxSources() const;

	/** The flat walkable patches of the navmesh within Bounds (polygons tilted under MaxFlatSlopeDegrees) */
	static TArray<HeatmapLevels::FWalkablePatch> CollectWalkablePatches(const UWorld& World, const FBox& Bounds);

	/** Polygons steeper than this aren't floors (escalator ramps, slopes) */
	static constexpr double MaxFlatSlopeDegrees = 10.0;

	/** Seconds between refreshes of the area boxes and checks for new heatmaps */
	static constexpr float RefreshInterval = 0.5f;

	/** Seconds after the navmesh finished building before the levels are detected (rebuilds come in bursts) */
	static constexpr float DetectDelay = 0.5f;

	/** Shows or removes the level and split planes (session only; the panel draws the outlines and labels itself) */
	void SetShowAreas(bool bShow);
	bool IsShowingAreas() const { return bShowAreas; }

	/** A colour of its own for each level (index in the settings' Levels), for its plane and outline: not a level of
	 * service colour, which means something else */
	static FLinearColor GetLevelColor(int32 LevelIndex);

	/** How see-through the planes are, and how far above its floor a level's plane is (cm, so it doesn't flicker with it) */
	static constexpr float LevelPlaneOpacity = 0.28f;
	static constexpr float SplitPlaneOpacity = 0.14f;
	static constexpr double LevelPlaneLift = 5.0;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** Tells undo the layout has changed (for the unsaved-changes prompts) */
	void MarkLayoutChanged() const;

	/** The settings and area boxes given to every heatmap that hasn't got them yet (new ones), and all of them if bForce */
	void ApplyToHeatmaps(bool bForce);

	/** Makes, moves or removes the planes so there's one per visible level and one per split of every heatmap (none
	 * while not showing) */
	void UpdateAreaPlanes();
	AStaticMeshActor* MakeAreaPlane();
	void DestroyAreaPlanes();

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

	bool bShowAreas = false;

	/** The planes shown, made from the engine's cube and the translucent pass-through material the floorplan picture uses
	 * (hard references, so both are cooked into the .exe) */
	UPROPERTY(Transient)
	TArray<TObjectPtr<AStaticMeshActor>> AreaPlanes;

	UPROPERTY()
	TObjectPtr<UStaticMesh> PlaneMesh;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> PlaneMaterial;
};
