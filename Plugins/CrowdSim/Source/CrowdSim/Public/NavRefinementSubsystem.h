// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "NavigationData.h"
#include "NavBlockRegion.h"
#include "NavRefinementSettings.h"
#include "NavRefinementSubsystem.generated.h"

class ANavRefinementBlocker;
class ARecastNavMesh;

/**
 * Narrows a deliberately permissive navmesh down to what the layout editor wants. The navmesh is generated with a high
 * AgentMaxSlope, fine cells and a very small AgentRadius, so everything we might allow exists as polygons and sits close
 * to every obstacle. This subsystem stores the real limits and enforces them with ANavRefinementBlocker boxes (Null area):
 *
 *  - Slope regions: every slope on the navmesh is found once and kept as an FNavBlockRegion, a row of rotated boxes that
 *    follows it. A region blocks while its slope is steeper than the cap, unless the user decided otherwise
 *    (SetRegionMode). Regions aren't forgotten by themselves, so a decision stays with its slope. A region at least half
 *    of whose boxes are in allow zones never blocks in Auto: slopes built to be walked whatever their angle, e.g.
 *    escalators, which add themselves (AddAllowZone). An Auto region its allow zone moves off or leaves is forgotten,
 *    and found again by the next scan wherever its slope still is.
 *  - Tolerance: how far agents keep from an obstacle (its category's tolerance, else the default one). A registered
 *    obstacle gets a box around it that is as much bigger than it as the tolerance is bigger than what the navmesh was
 *    generated with (RegisterObstacle, SetTolerance, SetCategoryTolerance).
 *
 * Both only ever make the navmesh smaller: neither can go below what it was generated with.
 *
 * Console: nav.refine.debug 1 draws the regions, nav.refine.list lists them, nav.refine.region <id> <auto|block|allow>
 * sets one, nav.refine.rediscover finds the slopes again.
 */
UCLASS()
class CROWDSIM_API UNavRefinementSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual TStatId GetStatId() const override;

	// ---- Slope regions ----

	/**
	 * Slopes steeper than this (degrees from flat, 0-90) block, except regions the user decided about. Takes effect at
	 * once, and every region that changes does so in this call, so the navmesh rebuilds them together.
	 */
	void SetMaxSlope(float degrees);
	float GetMaxSlope() const { return maxSlopeDegrees; }

	/**
	 * The generation-finished callback. Finds the slopes that aren't part of a region yet and makes regions of them.
	 * Safe to call often: it finds nothing once every slope has one.
	 */
	UFUNCTION()
	void NotifyNavMeshUpdated(ANavigationData* navData);

	/** Every slope found so far, blocking or not. The user's choices are in each one's Mode. */
	const TArray<FNavBlockRegion>& GetSlopeRegions() const { return slopeRegions; }

	/** Changes what decides whether the region blocks. Takes effect at once. False if there is no region with that ID. */
	bool SetRegionMode(int32 regionId, ENavBlockMode mode);

	/** ID of the region whose boxes contain the point (the nearest-looking one if several do), or INDEX_NONE. For picking. */
	int32 FindRegionAt(const FVector& worldPosition) const;

	/** True while the region has its boxes in the world, i.e. agents can't use that slope. */
	bool IsRegionBlocking(const FNavBlockRegion& region) const;

	int32 GetBlockingRegionCount() const;

	/**
	 * Forgets every region, and with them the user's choices, and finds the slopes again once the navmesh has rebuilt.
	 * For when the geometry changed so much that the old regions no longer fit.
	 */
	void RediscoverSlopes();

	// ---- Allow zones (slopes walkable whatever their angle) ----

	/**
	 * A region at least half of whose boxes lie in allow zones never blocks in Auto (ForceBlock still does). Takes effect
	 * at once. Returns the zone's handle for RemoveAllowZone.
	 */
	int32 AddAllowZone(const FBox& zone);

	/**
	 * The same for an actor's parts (its colliding components' box in its own frame, turned with it) grown by marginCm.
	 * Read again at every refresh (after each navmesh rebuild, and when the cap, a region's mode or the zones change), so
	 * the zone follows an actor whose moves rebuild the navmesh. Adding the same actor again only changes its margin.
	 * Remove it in EndPlay: a destroyed actor's zone allows nothing, but only its removal forgets its regions at once.
	 */
	int32 AddAllowZone(const AActor* actor, float marginCm = 0.f);

	/**
	 * Removes an allow zone, by handle or by actor. False if there was none. The regions it allowed are forgotten at once,
	 * and found again (and blocked if steep) by the next scan, after the next navmesh rebuild: an actor's removal or move
	 * brings one, a fixed box's removal doesn't. Not rescanned at once, as a removed actor's slope is still in the navmesh
	 * until that rebuild, and would be blocked where it no longer is.
	 */
	bool RemoveAllowZone(int32 handle);
	bool RemoveAllowZone(const AActor* actor);

	/** Every allow zone's box where it is now (an actor's turned with it and grown by its margin). */
	TArray<FNavBlockBox> GetAllowZoneBoxes() const;

	/** How many allow zones were added and not removed (an actor's counts until it's removed, even once it's gone) */
	int32 GetAllowZoneCount() const { return allowZones.Num(); }

	// ---- Tolerance ----

	/** Everything enforced right now. */
	FNavRefinementSettings GetSettings() const;

	/**
	* Applies a whole set of settings at once (the settings panel's Apply button). Only what changed is touched, and all the
	* boxes are changed in this call, so the navigation system rebuilds their tiles together.
	*/
	void ApplySettings(const FNavRefinementSettings& settings);

	/** The slope (degrees) the navmesh itself was generated with: a cap at or above it blocks nothing. 90 without a navmesh. */
	float GetGeneratedSlope() const;

	/** The distinct categories (not NAME_None) of the registered obstacles, sorted by name: the ones with a tolerance to tune. */
	TArray<FName> GetObstacleCategories() const;

	/** Distance (cm) agents keep from obstacles whose category has no tolerance of its own. */
	void SetTolerance(float centimetres);
	float GetTolerance() const { return defaultTolerance; }

	/** Distance (cm) agents keep from obstacles of this category, e.g. a type name like "Pillar" or "Wall". */
	void SetCategoryTolerance(FName category, float centimetres);
	void ClearCategoryTolerance(FName category);

	/** The tolerance in use for the category: its own, or the default one. */
	float GetToleranceFor(FName category) const;

	/**
	 * Keeps agents the category's tolerance away from Actor (a block, a wall, an imported model: not floors or waypoints).
	 * Its box follows the actor once it has stood still for SettleTime. Registering it again changes its category.
	 */
	void RegisterObstacle(AActor* actor, FName category = NAME_None);

	/** Removes the obstacle's box. Destroyed obstacles are dropped by themselves, this is for ones that stay in the world. */
	void UnregisterObstacle(AActor* actor);

	int32 GetObstacleCount() const { return obstacles.Num(); }

	/**
	 * The clearance (cm) the navmesh has around obstacles by itself: its AgentRadius rounded up to whole cells, as Recast
	 * does. A tolerance at or below it needs no box. 0 if there is no navmesh.
	 */
	float GetGeneratedClearance() const;

	// ---- Tuning ----

	/** Polygons tilted at least this much (degrees) belong to a slope region, blocking or not, so the user can see and decide about them */
	float detectionAngle{ 10.f };

	/** Touching polygons join the same region when their tilts differ by less than this (degrees) */
	float regionNormalTolerance{ 12.f };

	/** Slopes smaller than this (cm squared) are ignored: the slivers left at the edge of a cut, not slopes */
	float minRegionArea{ 5000.f };

	/** Longest box (cm) along a slope. Steeper slopes get shorter ones, see maxSliceRise */
	float sliceLength{ 100.f };

	/** No box rises more than this (cm) along its slope, which keeps the boxes thin on steep slopes */
	float maxSliceRise{ 50.f };

	/** Added to each slope box's half size (cm): along the slope (boxes overlap), across it, and vertically */
	FVector boxPadding{ 15.f, 15.f, 20.f };

	/** How far (cm) an obstacle's box reaches above and below the obstacle, so the floor it stands on is inside it. */
	float blockerHeightPadding{ 20.f };

	/** Seconds an obstacle must stand still before its box follows it: a drag would rebuild the navmesh every frame. */
	static constexpr float SettleTime{ 0.2f };

private:
	/** An obstacle and the box that keeps agents away from it */
	struct FObstacle {
		TWeakObjectPtr<AActor> actor;
		FName category;
		TWeakObjectPtr<ANavRefinementBlocker> blocker;
		FTransform lastSeen;	// where the actor was last tick
		float stillTime{};		// seconds it has been there
		bool bDirty{ true };	// its box doesn't match the actor / the tolerance yet
	};

	/** An allow zone: a fixed box, or an actor's parts where they are now */
	struct FAllowZone {
		int32 handle{ INDEX_NONE };
		FNavBlockBox fixedBox;					// unless it follows an actor
		TWeakObjectPtr<const AActor> actor;
		bool bFollowsActor{ false };
		float marginCm{};						// only for an actor
	};

	ARecastNavMesh* GetRecastNavMesh() const;

	// Slope regions
	void ScanSlopes();
	void RefreshSlopeBlockers();
	/** Works out which regions are in the allow zones now, and forgets the Auto ones an allow zone moved off or left */
	void UpdateAllowZoneRegions();
	void SpawnRegionBlockers(FNavBlockRegion& region);
	void DestroyRegionBlockers(FNavBlockRegion& region);
	bool IsInsideAnyRegion(const FVector& worldPosition) const;
	void DrawDebug() const;

	// Tolerance
	void ApplyObstacle(FObstacle& obstacle);
	void DestroyBlocker(FObstacle& obstacle);
	void MarkAllObstaclesDirty();

	/** Where the actor's solid parts are, in a frame with its location and rotation but not its scale. False if it has none. */
	static bool GetLocalObstacleBox(const AActor& actor, FBox& outBox);

	ANavRefinementBlocker* SpawnBlocker(const FTransform& transform, const FVector& halfExtent) const;

	float maxSlopeDegrees{ 45.f };
	float defaultTolerance{ 50.f };
	TMap<FName, float> categoryTolerance;

	/** Logged once: a cap at or above the navmesh's own slope blocks nothing, as the steeper polygons were never generated */
	bool bWarnedAboveGeneration{ false };

	TArray<FNavBlockRegion> slopeRegions;
	int32 nextRegionId{ 1 };

	TArray<FAllowZone> allowZones;
	int32 nextAllowZoneHandle{ 1 };

	TArray<FObstacle> obstacles;
};
