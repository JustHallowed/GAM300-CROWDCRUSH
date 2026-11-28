#include "CrowdDwellFacts.h"
#include "CrowdDensityField.h"
#include "CrowdDensitySubsystem.h"
#include "CrowdLaneSettings.h"
#include "CrowdQueueOwner.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"

CrowdDwell::FSpotFacts CrowdDwellFacts::Gather(UWorld& World, const FVector& Place, const FVector& Origin, bool bIsOwnPlace) {
	CrowdDwell::FSpotFacts Facts;
	Facts.DistanceCm = float(FVector::Dist2D(Place, Origin));
	if (const UCrowdQueueDirectory* Queues{ World.GetSubsystem<UCrowdQueueDirectory>() }) Facts.ClearCm = Queues->GetKeepClearDistance(Place);
	if (const UCrowdDensitySubsystem* Density{ World.GetSubsystem<UCrowdDensitySubsystem>() }) {
		// A field no older than the route choice reads (the same crowd the path searches see)
		const FCrowdRouteChoiceTuning& Choice{ UCrowdLaneSettings::Get().RouteChoice };
		if (const TSharedPtr<const FCrowdDensityField> Crowd{ Density->GetField(double(Choice.DensityMaxAgeSamples) * double(Choice.DensitySampleSeconds)) }) {
			Facts.DensityPerM2 = Crowd->DensityAt(Place);
			if (bIsOwnPlace) Facts.DensityPerM2 = FMath::Max(0.f, Facts.DensityPerM2 - Crowd->OwnShareAt(Origin));
		}
	}
	return Facts;
}

void CrowdDwellFacts::AddWall(UWorld& World, const FVector& Place, CrowdDwell::FSpotFacts& Facts) {
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World) };
	const ARecastNavMesh* Recast{ NavSys ? Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance()) : nullptr };
	if (!Recast) return;
	// The engine gives 0 when there is no wall within the reach (and a wall closer than the reach otherwise): either way a wall out of reach has no appeal
	const FVector::FReal Wall{ Recast->FindDistanceToWall(Place, nullptr, FVector::FReal(UCrowdLaneSettings::Get().Dwell.WallReachCm)) };
	if (Wall > 0.) Facts.WallCm = float(Wall);
}
