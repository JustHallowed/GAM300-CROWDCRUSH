// Fill out your copyright notice in the Description page of Project Settings.

#include "NavRefinementSubsystem.h"
#include "NavRefinementBlocker.h"
#include "NavSlopeFit.h"
#include "Components/PrimitiveComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"
#include "Stats/Stats.h"

static TAutoConsoleVariable<int32> CVarNavRefinementDebug(TEXT("nav.refine.debug"), 0,
	TEXT("1: draw the slope regions every frame (red: blocking, orange: not blocking, magenta: forced, green: allowed)"));

void UNavRefinementSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);

	UE_LOG(LogCore, Display, TEXT("[NAV REFINEMENT] Nav Refinement Subssytem initialized"));
}

void UNavRefinementSubsystem::OnWorldBeginPlay(UWorld& InWorld) {
	Super::OnWorldBeginPlay(InWorld);

	// The navigation system exists by now (also the one URuntimeNavigationSubsystem adds to levels without navigation)
	if (UNavigationSystemV1 * navSys{ Cast<UNavigationSystemV1>(InWorld.GetNavigationSystem()) }) {
		navSys->OnNavigationGenerationFinishedDelegate.AddUniqueDynamic(this, &UNavRefinementSubsystem::NotifyNavMeshUpdated);
	}
}

void UNavRefinementSubsystem::Deinitialize()
{
	// The world is going away and takes the blockers with it
	slopeRegions.Empty();
	obstacles.Empty();
	allowZones.Empty();

	if (UWorld * world{ GetWorld() }) {
		if (UNavigationSystemV1 * navSys{ Cast<UNavigationSystemV1>(world->GetNavigationSystem()) }) {
			navSys->OnNavigationGenerationFinishedDelegate.RemoveDynamic(this, &UNavRefinementSubsystem::NotifyNavMeshUpdated);
		}
	}

	Super::Deinitialize();
}

TStatId UNavRefinementSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UNavRefinementSubsystem, STATGROUP_Tickables);
}

ARecastNavMesh* UNavRefinementSubsystem::GetRecastNavMesh() const
{
	UWorld* world{ GetWorld() };
	UNavigationSystemV1* navSys{ world ? Cast<UNavigationSystemV1>(world->GetNavigationSystem()) : nullptr };
	return navSys ? Cast<ARecastNavMesh>(navSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate)) : nullptr;
}

ANavRefinementBlocker* UNavRefinementSubsystem::SpawnBlocker(const FTransform& transform, const FVector& halfExtent) const
{
	UWorld* world{ GetWorld() };
	if (!world) return nullptr;

	// Deferred: the size is set before the blocker registers with navigation, so the navmesh only rebuilds once for it
	ANavRefinementBlocker* blocker{ world->SpawnActorDeferred<ANavRefinementBlocker>(ANavRefinementBlocker::StaticClass(), transform, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn) };
	if (!blocker) return nullptr;

	blocker->SetExtent(halfExtent);
	blocker->FinishSpawning(transform);
	return blocker;
}

// ---------------------------------------------------------------------------------------------------------------------
// Slope regions
// ---------------------------------------------------------------------------------------------------------------------

void UNavRefinementSubsystem::SetMaxSlope(float degrees)
{
	degrees = FMath::Clamp(degrees, 0.f, 90.f);
	if (FMath::IsNearlyEqual(degrees, maxSlopeDegrees)) return;

	maxSlopeDegrees = degrees;
	RefreshSlopeBlockers();
}

void UNavRefinementSubsystem::NotifyNavMeshUpdated(ANavigationData*)
{
	ScanSlopes();
}

bool UNavRefinementSubsystem::SetRegionMode(int32 regionId, ENavBlockMode mode)
{
	for (FNavBlockRegion& region : slopeRegions) {
		if (region.Id == regionId) {
			region.Mode = mode;
			RefreshSlopeBlockers();
			return true;
		}
	}
	return false;
}

int32 UNavRefinementSubsystem::FindRegionAt(const FVector& worldPosition) const
{
	// A skin so a point on the surface the boxes follow (which is inside them) or just beside it still finds its slope
	constexpr float Skin{ 10.f };

	int32 found{ INDEX_NONE };
	float foundDistance{ TNumericLimits<float>::Max() };
	for (const FNavBlockRegion& region : slopeRegions) {
		for (const FNavBlockBox& box : region.Boxes) {
			if (!box.Contains(worldPosition, Skin)) continue;

			const float distance{ static_cast<float>(FVector::Dist(box.Transform.GetLocation(), worldPosition)) };
			if (distance < foundDistance) {
				foundDistance = distance;
				found = region.Id;
			}
		}
	}
	return found;
}

bool UNavRefinementSubsystem::IsRegionBlocking(const FNavBlockRegion& region) const
{
	if (region.Blockers.IsEmpty()) return false;

	for (const TWeakObjectPtr<ANavRefinementBlocker>& blocker : region.Blockers) {
		if (!blocker.IsValid()) return false;
	}
	return true;
}

int32 UNavRefinementSubsystem::GetBlockingRegionCount() const
{
	int32 count{};
	for (const FNavBlockRegion& region : slopeRegions) {
		count += IsRegionBlocking(region);
	}
	return count;
}

void UNavRefinementSubsystem::RediscoverSlopes()
{
	bool bHadBlockers{ false };
	for (FNavBlockRegion& region : slopeRegions) {
		bHadBlockers |= !region.Blockers.IsEmpty();
		DestroyRegionBlockers(region);
	}
	slopeRegions.Reset();

	// Removing blockers rebuilds the tiles under them, and NotifyNavMeshUpdated then scans. With none to remove, nothing
	// will rebuild, so scan now
	if (!bHadBlockers) {
		ScanSlopes();
	}
}

void UNavRefinementSubsystem::ScanSlopes()
{
	const UWorld* world{ GetWorld() };
	ARecastNavMesh* navMesh{ GetRecastNavMesh() };
	if (!world || world->bIsTearingDown) return;
	if (!navMesh) {
		UE_LOG(LogTemp, Warning, TEXT("[NAV REFINEMENT] Scan skipped: no recast navmesh found"));
		return;
	}

	if (!bWarnedAboveGeneration && maxSlopeDegrees >= navMesh->AgentMaxSlope) {
		bWarnedAboveGeneration = true;
		UE_LOG(LogTemp, Warning, TEXT("[NAV REFINEMENT] Slope cap %.1f is not below the navmesh's own AgentMaxSlope (%.1f): nothing steeper was generated, so nothing is blocked"),
			maxSlopeDegrees, navMesh->AgentMaxSlope);
	}

	// First, so a slope an allow zone has just moved off is found again in this scan rather than counted as known
	UpdateAllowZoneRegions();

	// Every tilted polygon that isn't inside a region yet. Polygons inside one (blocking or not) are already dealt with
	// Never below a few degrees: flat floor is not a slope, whatever the cap
	const float threshold{ FMath::Max(FMath::Min(detectionAngle, maxSlopeDegrees), 3.f) };
	TArray<NavSlopeFit::FSteepPoly> steep;
	int32 scanned{};
	int32 known{};
	float steepest{};

	TArray<FNavTileRef> tiles;
	navMesh->GetAllNavMeshTiles(tiles);

	TArray<FNavPoly> polys;
	TArray<FVector> verts;
	for (const FNavTileRef& tile : tiles) {
		polys.Reset();
		if (!navMesh->GetPolysInTile(tile, polys)) continue;	// empty tile slots fail

		for (const FNavPoly& poly : polys) {
			verts.Reset();
			NavSlopeFit::FSteepPoly steepPoly;
			if (!navMesh->GetPolyVerts(poly.Ref, verts) || !NavSlopeFit::MakePoly(verts, steepPoly)) continue;

			++scanned;
			steepest = FMath::Max(steepest, steepPoly.AngleDegrees);
			if (steepPoly.AngleDegrees < threshold) continue;

			if (IsInsideAnyRegion(steepPoly.Centre)) {
				++known;
				continue;
			}
			steep.Add(MoveTemp(steepPoly));
		}
	}

	TArray<TArray<int32>> clusters;
	NavSlopeFit::Cluster(steep, regionNormalTolerance, clusters);

	NavSlopeFit::FFitSettings fitSettings;
	fitSettings.SliceLength = sliceLength;
	fitSettings.MaxSliceRise = maxSliceRise;
	fitSettings.Padding = boxPadding;

	int32 added{};
	for (const TArray<int32>& cluster : clusters) {
		NavSlopeFit::FFitResult fit;
		if (!NavSlopeFit::FitBoxes(steep, cluster, fitSettings, fit) || fit.Area < minRegionArea) continue;

		FNavBlockRegion region;
		region.Id = nextRegionId++;
		region.AngleDegrees = fit.AngleDegrees;
		region.AreaSquareMetres = fit.Area / 10000.f;
		region.Boxes = MoveTemp(fit.Boxes);
		slopeRegions.Add(MoveTemp(region));
		++added;
	}

	UE_LOG(LogTemp, Log, TEXT("[NAV REFINEMENT] Scan: %d polygons, steepest %.1f degrees, %d tilted polygons in known regions, %d outside; %d new regions (%d in total, %d blocking)"),
		scanned, steepest, known, steep.Num(), added, slopeRegions.Num(), GetBlockingRegionCount());

	// Always: an allow zone's actor moved onto a known slope changes whether it blocks, with no new region
	RefreshSlopeBlockers();
}

void UNavRefinementSubsystem::UpdateAllowZoneRegions()
{
	const TArray<FNavBlockBox> allowZoneBoxes{ GetAllowZoneBoxes() };
	for (int32 i{ slopeRegions.Num() - 1 }; i >= 0; --i) {
		FNavBlockRegion& region{ slopeRegions[i] };
		const bool bWasIn{ region.bInAllowZone };
		region.bInAllowZone = region.IsAtLeastHalfInZones(allowZoneBoxes);

		// An Auto region whose allow zone moved or went is forgotten, not blocked: its slope may have gone with the zone's
		// actor (a deleted escalator would leave blockers over bare floor), or moved with it (an old region over a moved
		// escalator's new landing would cut it off). The move or deletion rebuilds the navmesh, and the scan then finds
		// whatever slope is still there and judges it afresh
		if (bWasIn && !region.bInAllowZone && region.Mode == ENavBlockMode::Auto) {
			DestroyRegionBlockers(region);
			slopeRegions.RemoveAt(i);
		}
	}
}

void UNavRefinementSubsystem::RefreshSlopeBlockers()
{
	// RemoveAllowZone runs from actors' EndPlay, also while the world tears down: a refresh then would spawn blockers
	// into a dying world
	const UWorld* world{ GetWorld() };
	if (!world || world->bIsTearingDown) return;

	UpdateAllowZoneRegions();

	// All of it happens in this call, so the navigation system gets every change as one batch of dirty tiles
	for (FNavBlockRegion& region : slopeRegions) {
		const bool bShouldBlock{ region.ShouldBlock(maxSlopeDegrees) };
		if (bShouldBlock && !IsRegionBlocking(region)) {
			DestroyRegionBlockers(region);	// any that are left of a region that lost some
			SpawnRegionBlockers(region);
		}
		else if (!bShouldBlock && !region.Blockers.IsEmpty()) {
			DestroyRegionBlockers(region);
		}
	}
}

void UNavRefinementSubsystem::SpawnRegionBlockers(FNavBlockRegion& region)
{
	for (const FNavBlockBox& box : region.Boxes) {
		if (ANavRefinementBlocker* blocker{ SpawnBlocker(box.Transform, box.HalfExtent) }) {
			region.Blockers.Add(blocker);
		}
	}
}

void UNavRefinementSubsystem::DestroyRegionBlockers(FNavBlockRegion& region)
{
	for (const TWeakObjectPtr<ANavRefinementBlocker>& blocker : region.Blockers) {
		if (ANavRefinementBlocker* actor{ blocker.Get() }) {
			actor->Destroy();
		}
	}
	region.Blockers.Reset();
}

bool UNavRefinementSubsystem::IsInsideAnyRegion(const FVector& worldPosition) const
{
	// A skin, as a polygon at the very edge of a box still belongs to it
	constexpr float Skin{ 5.f };

	for (const FNavBlockRegion& region : slopeRegions) {
		if (region.Contains(worldPosition, Skin)) return true;
	}
	return false;
}

int32 UNavRefinementSubsystem::AddAllowZone(const FBox& zone)
{
	FAllowZone& added{ allowZones.AddDefaulted_GetRef() };
	added.handle = nextAllowZoneHandle++;
	added.fixedBox.Transform = FTransform(zone.GetCenter());
	added.fixedBox.HalfExtent = zone.GetExtent();
	RefreshSlopeBlockers();
	return added.handle;
}

int32 UNavRefinementSubsystem::AddAllowZone(const AActor* actor, float marginCm)
{
	if (!actor) return INDEX_NONE;

	FAllowZone* zone{ allowZones.FindByPredicate([actor](const FAllowZone& z) { return z.bFollowsActor && z.actor.Get() == actor; }) };
	if (!zone) {
		zone = &allowZones.AddDefaulted_GetRef();
		zone->handle = nextAllowZoneHandle++;
		zone->actor = actor;
		zone->bFollowsActor = true;
	}
	zone->marginCm = FMath::Max(marginCm, 0.f);
	RefreshSlopeBlockers();
	return zone->handle;
}

bool UNavRefinementSubsystem::RemoveAllowZone(int32 handle)
{
	if (allowZones.RemoveAll([handle](const FAllowZone& z) { return z.handle == handle; }) == 0) return false;
	RefreshSlopeBlockers();
	return true;
}

bool UNavRefinementSubsystem::RemoveAllowZone(const AActor* actor)
{
	if (!actor || allowZones.RemoveAll([actor](const FAllowZone& z) { return z.bFollowsActor && z.actor.Get() == actor; }) == 0) return false;
	RefreshSlopeBlockers();
	return true;
}

TArray<FNavBlockBox> UNavRefinementSubsystem::GetAllowZoneBoxes() const
{
	TArray<FNavBlockBox> boxes;
	for (const FAllowZone& zone : allowZones) {
		if (!zone.bFollowsActor) {
			boxes.Add(zone.fixedBox);
			continue;
		}

		// Gone (destroyed without EndPlay, or being destroyed): it allows nothing any more
		const AActor* actor{ zone.actor.Get() };
		if (!actor || actor->IsActorBeingDestroyed()) continue;

		// Its parts' box in its own frame, turned with it: a turned actor's world-aligned box would be far bigger than it.
		// The local box has no scale, so the scale goes on its size and the box's transform has none
		const FBox local{ actor->CalculateComponentsBoundingBoxInLocalSpace(/*bNonColliding*/ false) };
		if (!local.IsValid) continue;

		const FTransform& actorTransform{ actor->GetActorTransform() };
		FNavBlockBox& box{ boxes.AddDefaulted_GetRef() };
		box.Transform = FTransform(actorTransform.GetRotation(), actorTransform.TransformPosition(local.GetCenter()));
		box.HalfExtent = local.GetExtent() * actorTransform.GetScale3D().GetAbs() + FVector(zone.marginCm);
	}
	return boxes;
}

void UNavRefinementSubsystem::DrawDebug() const
{
	UWorld* world{ GetWorld() };
	if (!world) return;

	for (const FNavBlockRegion& region : slopeRegions) {
		const bool bBlocking{ IsRegionBlocking(region) };

		FColor colour{ bBlocking ? FColor::Red : FColor::Orange };	// Auto: blocking now, or gentle enough to walk
		const TCHAR* note{ TEXT("") };
		if (region.Mode == ENavBlockMode::ForceBlock) {
			colour = FColor::Magenta;
			note = TEXT(" (forced)");
		}
		else if (region.Mode == ENavBlockMode::ForceAllow) {
			colour = FColor::Green;
			note = TEXT(" (allowed)");
		}
		else if (region.bInAllowZone) {
			colour = FColor::Green;
			note = TEXT(" (allow zone)");
		}

		for (const FNavBlockBox& box : region.Boxes) {
			DrawDebugBox(world, box.Transform.GetLocation(), box.HalfExtent, box.Transform.GetRotation(), colour, false, -1.f, 0, bBlocking ? 3.f : 1.f);
		}

		FVector middle;
		if (region.GetMiddleLocation(middle)) {
			DrawDebugString(world, middle + FVector(0.0, 0.0, 60.0),
				FString::Printf(TEXT("#%d  %.0f deg%s"), region.Id, region.AngleDegrees, note), nullptr, colour, 0.f, true);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Console commands
// ---------------------------------------------------------------------------------------------------------------------

static FAutoConsoleCommandWithWorldAndArgs CmdSetRegionMode(TEXT("nav.refine.region"),
	TEXT("nav.refine.region <id> <auto|block|allow>: what decides whether a slope region blocks"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& args, UWorld* world) {
		UNavRefinementSubsystem* refinement{ world ? world->GetSubsystem<UNavRefinementSubsystem>() : nullptr };
		if (!refinement || args.Num() < 2) {
			UE_LOG(LogTemp, Warning, TEXT("[NAV REFINEMENT] Usage: nav.refine.region <id> <auto|block|allow>"));
			return;
		}

		ENavBlockMode mode{ ENavBlockMode::Auto };
		if (args[1].Equals(TEXT("block"), ESearchCase::IgnoreCase)) {
			mode = ENavBlockMode::ForceBlock;
		}
		else if (args[1].Equals(TEXT("allow"), ESearchCase::IgnoreCase)) {
			mode = ENavBlockMode::ForceAllow;
		}
		else if (!args[1].Equals(TEXT("auto"), ESearchCase::IgnoreCase)) {
			UE_LOG(LogTemp, Warning, TEXT("[NAV REFINEMENT] Usage: nav.refine.region <id> <auto|block|allow>"));
			return;
		}

		if (!refinement->SetRegionMode(FCString::Atoi(*args[0]), mode)) {
			UE_LOG(LogTemp, Warning, TEXT("[NAV REFINEMENT] No region with ID %s"), *args[0]);
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs CmdListRegions(TEXT("nav.refine.list"), TEXT("Lists the slope regions"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* world) {
		const UNavRefinementSubsystem* refinement{ world ? world->GetSubsystem<UNavRefinementSubsystem>() : nullptr };
		if (!refinement) return;

		UE_LOG(LogTemp, Log, TEXT("[NAV REFINEMENT] Slope cap %.1f degrees, %d regions, %d blocking"),
			refinement->GetMaxSlope(), refinement->GetSlopeRegions().Num(), refinement->GetBlockingRegionCount());
		for (const FNavBlockRegion& region : refinement->GetSlopeRegions()) {
			UE_LOG(LogTemp, Log, TEXT("  #%d: %.1f degrees, %.1f m2, %d boxes, mode %s%s, %s"), region.Id, region.AngleDegrees, region.AreaSquareMetres, region.Boxes.Num(),
				region.Mode == ENavBlockMode::Auto ? TEXT("auto") : region.Mode == ENavBlockMode::ForceBlock ? TEXT("block") : TEXT("allow"),
				region.bInAllowZone ? TEXT(" (allow zone)") : TEXT(""),
				refinement->IsRegionBlocking(region) ? TEXT("BLOCKING") : TEXT("walkable"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs CmdRediscover(TEXT("nav.refine.rediscover"), TEXT("Forgets every slope region and finds the slopes again"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* world) {
		if (UNavRefinementSubsystem* refinement{ world ? world->GetSubsystem<UNavRefinementSubsystem>() : nullptr }) {
			refinement->RediscoverSlopes();
		}
	}));

// ---------------------------------------------------------------------------------------------------------------------
// Tolerance
// ---------------------------------------------------------------------------------------------------------------------

FNavRefinementSettings UNavRefinementSubsystem::GetSettings() const
{
	FNavRefinementSettings settings;
	settings.MaxSlopeDegrees = maxSlopeDegrees;
	settings.DefaultTolerance = defaultTolerance;
	settings.CategoryTolerance = categoryTolerance;
	return settings;
}

void UNavRefinementSubsystem::ApplySettings(const FNavRefinementSettings& settings)
{
	const float newSlope{ FMath::Clamp(settings.MaxSlopeDegrees, 0.f, 90.f) };
	const float newDefault{ FMath::Max(settings.DefaultTolerance, 0.f) };
	TMap<FName, float> newCategories;
	for (const TPair<FName, float>& pair : settings.CategoryTolerance) {
		newCategories.Add(pair.Key, FMath::Max(pair.Value, 0.f));
	}

	const bool bSlopeRaised{ newSlope > maxSlopeDegrees + KINDA_SMALL_NUMBER };
	const bool bSlopeLowered{ newSlope < maxSlopeDegrees - KINDA_SMALL_NUMBER };
	const bool bToleranceChanged{ !FMath::IsNearlyEqual(newDefault, defaultTolerance) || !newCategories.OrderIndependentCompareEqual(categoryTolerance) };

	maxSlopeDegrees = newSlope;
	defaultTolerance = newDefault;
	categoryTolerance = MoveTemp(newCategories);

	// Obstacle boxes are redone right here, not on the next ticks, so all the changes reach the navigation system together
	if (bToleranceChanged) {
		for (FObstacle& obstacle : obstacles) {
			obstacle.bDirty = false;
			ApplyObstacle(obstacle);
		}
	}

	// Regions that change do so in this same call, together with the obstacle boxes above
	if (bSlopeRaised || bSlopeLowered) {
		RefreshSlopeBlockers();
	}
}

float UNavRefinementSubsystem::GetGeneratedSlope() const
{
	const ARecastNavMesh* navMesh{ GetRecastNavMesh() };
	return navMesh ? navMesh->AgentMaxSlope : 90.f;
}

TArray<FName> UNavRefinementSubsystem::GetObstacleCategories() const
{
	TArray<FName> categories;
	for (const FObstacle& obstacle : obstacles) {
		if (!obstacle.category.IsNone()) {
			categories.AddUnique(obstacle.category);
		}
	}
	categories.Sort([](const FName& a, const FName& b) { return a.LexicalLess(b); });
	return categories;
}

void UNavRefinementSubsystem::SetTolerance(float centimetres)
{
	defaultTolerance = FMath::Max(centimetres, 0.f);
	MarkAllObstaclesDirty();
}

void UNavRefinementSubsystem::SetCategoryTolerance(FName category, float centimetres)
{
	categoryTolerance.Add(category, FMath::Max(centimetres, 0.f));
	MarkAllObstaclesDirty();
}

void UNavRefinementSubsystem::ClearCategoryTolerance(FName category)
{
	if (categoryTolerance.Remove(category) > 0) {
		MarkAllObstaclesDirty();
	}
}

float UNavRefinementSubsystem::GetToleranceFor(FName category) const
{
	const float* own{ categoryTolerance.Find(category) };
	return own ? *own : defaultTolerance;
}

float UNavRefinementSubsystem::GetGeneratedClearance() const
{
	const ARecastNavMesh* navMesh{ GetRecastNavMesh() };
	if (!navMesh) return 0.f;

	// Recast erodes by whole cells: radius / cell size, rounded up
	const float cell{ FMath::Max(navMesh->GetCellSize(ENavigationDataResolution::Default), 1.f) };
	return FMath::CeilToFloat(navMesh->AgentRadius / cell) * cell;
}

void UNavRefinementSubsystem::RegisterObstacle(AActor* actor, FName category)
{
	if (!IsValid(actor)) return;

	for (FObstacle& obstacle : obstacles) {
		if (obstacle.actor == actor) {
			obstacle.category = category;
			obstacle.bDirty = true;
			return;
		}
	}

	FObstacle obstacle;
	obstacle.actor = actor;
	obstacle.category = category;
	obstacle.lastSeen = actor->GetActorTransform();
	obstacle.stillTime = SettleTime;	// no drag to wait out: its box is made on the next tick
	obstacles.Add(MoveTemp(obstacle));
}

void UNavRefinementSubsystem::UnregisterObstacle(AActor* actor)
{
	for (int32 i{}; i < obstacles.Num(); ++i) {
		if (obstacles[i].actor == actor) {
			DestroyBlocker(obstacles[i]);
			obstacles.RemoveAtSwap(i);
			return;
		}
	}
}

void UNavRefinementSubsystem::MarkAllObstaclesDirty()
{
	for (FObstacle& obstacle : obstacles) {
		obstacle.bDirty = true;
	}
}

void UNavRefinementSubsystem::Tick(float DeltaTime)
{
	//Super::Tick(DeltaTime);

	if (CVarNavRefinementDebug.GetValueOnGameThread() > 0) {
		DrawDebug();
	}

	for (int32 i{ obstacles.Num() - 1 }; i >= 0; --i) {
		FObstacle& obstacle{ obstacles[i] };

		const AActor* actor{ obstacle.actor.Get() };
		if (!IsValid(actor)) {
			DestroyBlocker(obstacle);
			obstacles.RemoveAtSwap(i);
			continue;
		}

		const FTransform current{ actor->GetActorTransform() };
		if (!current.Equals(obstacle.lastSeen, 0.1f)) {
			obstacle.lastSeen = current;
			obstacle.stillTime = 0.f;
			obstacle.bDirty = true;
		}
		else {
			obstacle.stillTime += DeltaTime;
		}

		if (obstacle.bDirty && obstacle.stillTime >= SettleTime) {
			obstacle.bDirty = false;
			ApplyObstacle(obstacle);
		}
	}
}

void UNavRefinementSubsystem::ApplyObstacle(FObstacle& obstacle)
{
	AActor* actor{ obstacle.actor.Get() };
	if (!actor) return;

	// The navmesh already keeps GetGeneratedClearance away, and a Null area erodes by that much again on its own side, so the
	// box has to reach (tolerance - clearance) past the obstacle for agents to end up a whole tolerance away from it
	const float margin{ GetToleranceFor(obstacle.category) - GetGeneratedClearance() };

	FBox localBox;
	if (margin <= 0.f || !GetLocalObstacleBox(*actor, localBox)) {
		DestroyBlocker(obstacle);
		return;
	}

	const FQuat rotation{ actor->GetActorQuat() };
	const FTransform frame{ rotation, actor->GetActorLocation() };
	const FTransform transform{ rotation, frame.TransformPosition(localBox.GetCenter()) };
	const FVector halfExtent{ localBox.GetExtent() + FVector(margin, margin, blockerHeightPadding) };

	if (ANavRefinementBlocker* blocker{ obstacle.blocker.Get() }) {
		blocker->SetActorTransform(transform);
		blocker->SetExtent(halfExtent);
	}
	else {
		obstacle.blocker = SpawnBlocker(transform, halfExtent);
	}
}

void UNavRefinementSubsystem::DestroyBlocker(FObstacle& obstacle)
{
	if (ANavRefinementBlocker* blocker{ obstacle.blocker.Get() }) {
		blocker->Destroy();
	}
	obstacle.blocker.Reset();
}

bool UNavRefinementSubsystem::GetLocalObstacleBox(const AActor& actor, FBox& outBox)
{
	// Location and rotation only: the blocker's extents are in world units, so the actor's scale stays in the box
	const FTransform frame{ actor.GetActorQuat(), actor.GetActorLocation() };

	outBox = FBox(ForceInit);

	TArray<UPrimitiveComponent*> components;
	actor.GetComponents(components);
	for (const UPrimitiveComponent* component : components) {
		if (!component->IsRegistered() || !component->CanEverAffectNavigation()
			|| component->GetCollisionEnabled() == ECollisionEnabled::NoCollision) continue;

		const FTransform relative{ component->GetComponentTransform().GetRelativeTransform(frame) };
		outBox += component->CalcBounds(FTransform::Identity).GetBox().TransformBy(relative);
	}

	return outBox.IsValid != 0;
}
