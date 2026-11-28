// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "NavigationData.h"
#include "NavRefinementSettings.h"
#include "NavRefinementSubsystem.generated.h"

class ANavRefinementBlocker;
class ARecastNavMesh;

/**
 * Narrows a deliberately permissive navmesh down to what the layout editor wants. The navmesh is generated with a high
 * AgentMaxSlope and a very small AgentRadius, so everything we might allow exists as polygons and sits close to every
 * obstacle. This subsystem stores the real limits and enforces them with ANavRefinementBlocker boxes (Null area):
 *
 *  - Slope: polygons steeper than the cap are blocked (SetMaxSlope, NotifyNavMeshUpdated, allow zones).
 *  - Tolerance: how far agents keep from an obstacle (its category's tolerance, else the default one). A registered
 *    obstacle gets a box around it that is as much bigger than it as the tolerance is bigger than what the navmesh was
 *    generated with (RegisterObstacle, SetTolerance, SetCategoryTolerance).
 *
 * Both only ever make the navmesh smaller: neither can go below what it was generated with.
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

	// ---- Slope ----

	/**
	 * Slopes steeper than this (degrees from flat, 0-90) are blocked. Lowering it blocks more right away. Raising it removes
	 * every slope blocker, and the ones still needed come back when the navmesh has rebuilt (NotifyNavMeshUpdated).
	 */
	void SetMaxSlope(float degrees);
	float GetMaxSlope() const { return maxSlopeDegrees; }

	/**
	 * Call whenever the navmesh has been updated (the generation-finished callback). Blocks the polygons that are steeper
	 * than the cap and not blocked yet. Safe to call often: it finds nothing new once everything is blocked.
	 */
	UFUNCTION()
	void NotifyNavMeshUpdated(ANavigationData* navData);

	/** Removes every slope blocker and finds them again from the navmesh. For when geometry under a blocker was removed. */
	void RebuildSlopeBlockers();

	/** Slopes inside the zone are left walkable whatever their angle. Removes the slope blockers that touch it. */
	void AddAllowZone(const FBox& zone);

	/** Forgets every allow zone and blocks their steep slopes again. */
	void ClearAllowZones();

	const TArray<FBox>& GetAllowZones() const { return allowZones; }
	int32 GetSlopeBlockerCount() const { return slopeBlockers.Num(); }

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

	/** Steep polygons whose centres fall in the same cell of this size (cm) share one blocker, so there are few actors. */
	float clusterCellSize{ 300.f };

	/** How far (cm) a slope blocker reaches past the polygons it covers, so their edges and heights are inside the box. */
	FVector blockerPadding{ 20.f, 20.f, 50.f };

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

	ARecastNavMesh* GetRecastNavMesh() const;

	// Slope
	void ScanAndBlock();
	void SpawnSlopeBlocker(const FIntVector& key, const FBox& area);
	void ClearSlopeBlockers();
	FIntVector GetCellKey(const FVector& location) const;
	bool IsInAllowZone(const FVector& location) const;

	/** Degrees from flat the polygon (or any list of its vertices, in order) is tilted at */
	static float GetSlopeDegrees(const TArray<FVector>& verts);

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

	//   cell of the steep polygons it covers     blocker
	UPROPERTY()
	TMap<FIntVector, TObjectPtr<ANavRefinementBlocker>> slopeBlockers;

	TArray<FBox> allowZones;
	TArray<FObstacle> obstacles;
};
