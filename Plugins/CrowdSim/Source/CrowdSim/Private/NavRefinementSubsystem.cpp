// Fill out your copyright notice in the Description page of Project Settings.

#include "NavRefinementSubsystem.h"
#include "NavRefinementBlocker.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"
#include "Stats/Stats.h"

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
	slopeBlockers.Empty();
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
// Slope
// ---------------------------------------------------------------------------------------------------------------------

void UNavRefinementSubsystem::SetMaxSlope(float degrees)
{
	degrees = FMath::Clamp(degrees, 0.f, 90.f);
	if (FMath::IsNearlyEqual(degrees, maxSlopeDegrees)) return;

	const bool bRaised{ degrees > maxSlopeDegrees };
	maxSlopeDegrees = degrees;

	if (bRaised) {
		RebuildSlopeBlockers();
	}
	else {
		ScanAndBlock();
	}
}

void UNavRefinementSubsystem::NotifyNavMeshUpdated(ANavigationData*)
{
	UE_LOG(LogTemp, Log, TEXT("[NAV REFINEMENT] Navmesh update detected, running scan to update refinement\n"));
	ScanAndBlock();
}

void UNavRefinementSubsystem::RebuildSlopeBlockers()
{
	const bool bHadBlockers{ !slopeBlockers.IsEmpty() };
	ClearSlopeBlockers();

	// Removing blockers rebuilds the tiles under them, and NotifyNavMeshUpdated then runs the scan. With none to remove, nothing
	// will rebuild, so scan now
	if (!bHadBlockers) {
		ScanAndBlock();
	}
}

void UNavRefinementSubsystem::AddAllowZone(const FBox& zone)
{
	allowZones.Add(zone);

	// The blockers touching it go; the rest of their steep slopes come back when the navmesh has rebuilt (the scan skips the zone)
	for (auto it{ slopeBlockers.CreateIterator() }; it; ++it) {
		ANavRefinementBlocker* blocker{ it.Value() };
		if (!IsValid(blocker)) {
			it.RemoveCurrent();
		}
		else if (blocker->GetBlockedBox().Intersect(zone)) {
			blocker->Destroy();
			it.RemoveCurrent();
		}
	}
}

void UNavRefinementSubsystem::ClearAllowZones()
{
	allowZones.Reset();

	// Those polygons are on the navmesh already, so no rebuild is needed to find them
	ScanAndBlock();
}

void UNavRefinementSubsystem::ScanAndBlock()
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

	// Blockers destroyed by something else (e.g. a level unloading) no longer count
	for (auto it{ slopeBlockers.CreateIterator() }; it; ++it) {
		if (!IsValid(it.Value())) {
			it.RemoveCurrent();
		}
	}

	// Cell -> area covered by the steep polygons in it that no blocker covers yet
	TMap<FIntVector, FBox> steep;
	int32 scanned{};
	int32 failedTiles{};
	float steepest{};

	TArray<FNavTileRef> tiles;
	navMesh->GetAllNavMeshTiles(tiles);

	TArray<FNavPoly> polys;
	TArray<FVector> verts;
	for (const FNavTileRef& tile : tiles) {
		polys.Reset();
		if (!navMesh->GetPolysInTile(tile, polys)) {
			++failedTiles;
			continue;
		}

		for (const FNavPoly& poly : polys) {
			if (IsInAllowZone(poly.Center)) continue;

			const FIntVector key{ GetCellKey(poly.Center) };
			if (slopeBlockers.Contains(key)) continue;

			verts.Reset();
			if (!navMesh->GetPolyVerts(poly.Ref, verts) || verts.Num() < 3) continue;

			++scanned;
			const float slope{ GetSlopeDegrees(verts) };
			steepest = FMath::Max(steepest, slope);
			if (slope <= maxSlopeDegrees) continue;

			FBox& area{ steep.FindOrAdd(key, FBox(ForceInit)) };
			for (const FVector& vert : verts) {
				area += vert;
			}
		}
	}

	UE_LOG(LogTemp, Log, TEXT("[NAV REFINEMENT] Scan: %d tiles (%d failed), %d polygons, steepest %.1f degrees, cap %.1f, navmesh AgentMaxSlope %.1f, %d steep cells"),
		tiles.Num(), failedTiles, scanned, steepest, maxSlopeDegrees, navMesh->AgentMaxSlope, steep.Num());

	for (const TPair<FIntVector, FBox>& cell : steep) {
		SpawnSlopeBlocker(cell.Key, cell.Value);
	}

	if (!steep.IsEmpty()) {
		UE_LOG(LogTemp, Log, TEXT("[NAV REFINEMENT] Blocked %d new areas steeper than %.1f degrees (%d in total)"), steep.Num(), maxSlopeDegrees, slopeBlockers.Num());
	}
}

void UNavRefinementSubsystem::SpawnSlopeBlocker(const FIntVector& key, const FBox& area)
{
	const FBox padded{ area.ExpandBy(blockerPadding) };
	if (ANavRefinementBlocker* blocker{ SpawnBlocker(FTransform(padded.GetCenter()), padded.GetExtent()) }) {
		slopeBlockers.Add(key, blocker);
	}
}

void UNavRefinementSubsystem::ClearSlopeBlockers()
{
	for (const TPair<FIntVector, TObjectPtr<ANavRefinementBlocker>>& blocker : slopeBlockers) {
		if (IsValid(blocker.Value)) {
			blocker.Value->Destroy();
		}
	}
	slopeBlockers.Reset();
}

FIntVector UNavRefinementSubsystem::GetCellKey(const FVector& location) const
{
	const float size{ FMath::Max(clusterCellSize, 1.f) };
	return FIntVector(FMath::FloorToInt32(location.X / size), FMath::FloorToInt32(location.Y / size), FMath::FloorToInt32(location.Z / size));
}

bool UNavRefinementSubsystem::IsInAllowZone(const FVector& location) const
{
	for (const FBox& zone : allowZones) {
		if (zone.IsInside(location)) return true;
	}
	return false;
}

float UNavRefinementSubsystem::GetSlopeDegrees(const TArray<FVector>& verts)
{
	// Newell's method: the polygon's average normal, even if the merged polygon isn't perfectly flat
	FVector normal{ FVector::ZeroVector };
	for (int32 i{}; i < verts.Num(); ++i) {
		const FVector& current{ verts[i] };
		const FVector& next{ verts[(i + 1) % verts.Num()] };
		normal.X += (current.Y - next.Y) * (current.Z + next.Z);
		normal.Y += (current.Z - next.Z) * (current.X + next.X);
		normal.Z += (current.X - next.X) * (current.Y + next.Y);
	}

	normal = normal.GetSafeNormal();
	if (normal.IsNearlyZero()) return 0.f;

	return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FMath::Abs(normal.Z), 0.f, 1.f)));
}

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

	if (bSlopeRaised) {
		RebuildSlopeBlockers();
	}
	else if (bSlopeLowered) {
		ScanAndBlock();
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
