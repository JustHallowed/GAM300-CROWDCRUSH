#pragma once

#include "CoreMinimal.h"
#include "CrowdLaneSettings.h"
#include "CrowdZoneFlow.h"
#include "CrowdZoneSubsystem.h"
#include "NavCorridor.h"
#include "NavigationData.h"

// What CrowdZoneSubsystem.cpp (zones, flow, belts, waiting and stuck agents) and CrowdZoneRouting.cpp (routes) share.
// Private to CrowdSim. Tuning values: UCrowdLaneSettings

// Zones built (Log) and why each route took a lane or not (Verbose: Log LogCrowdZones Verbose)
DECLARE_LOG_CATEGORY_EXTERN(LogCrowdZones, Log, All);

namespace CrowdZones {
	// A zone's entrance depth (FCrowdRouteTuning::EntranceDepthFor its length): agents less deep in are at its entrance
	inline double EntranceDepthOf(TConstArrayView<FVector> CentreLine) {
		double Length2D{};
		for (int32 i{ 1 }; i < CentreLine.Num(); ++i) Length2D += FVector::Dist2D(CentreLine[i - 1], CentreLine[i]);
		return UCrowdLaneSettings::Get().Routes.EntranceDepthFor(Length2D);
	}

	// A navmesh path (null if there's none, or it has fewer than 2 points), maybe partial
	inline FNavPathSharedPtr FindNavPath(const ANavigationData& NavData, const FNavAgentProperties& Agent, const FVector& From, const FVector& To,
		const FSharedConstNavQueryFilter& Filter, const UObject* Querier) {
		const FPathFindingQuery Query(Querier, NavData, From, To, Filter);
		const FPathFindingResult Result{ NavData.FindPath(Agent, Query) };
		if (!Result.IsSuccessful()) return nullptr;
		Result.Path->RemoveOverlappingPoints(FNavCorridor::OverlappingPointTolerance);
		return Result.Path->GetPathPoints().Num() >= 2 ? Result.Path : nullptr;
	}

	// The speed (cm/s) a lane claim is timed at: the agent's own, or, where claims keep a zone from turning while agents are
	// on their way (CrowdZoneFlow::ClaimsAtCrowdPace), the slowest walk (MinClaimSpeed: a crowd is slower than agents' own
	// speed), so they don't run out before a slowed agent gets there; those end when the agent comes out of the zone
	// instead (UCrowdZoneSubsystem::CountAgents)
	inline float ClaimSpeed(const FCrowdZone& Zone, const FCrowdRouteAgent& Agent, const FCrowdLaneChoiceTuning& Tuning) {
		return CrowdZoneFlow::ClaimsAtCrowdPace(Zone.BuiltSettings.Flow) ? Tuning.MinClaimSpeed : Agent.Speed;
	}

	// A navmesh path's points
	inline TArray<FVector> PathPoints(const FNavigationPath& Path) {
		TArray<FVector> Points;
		for (const FNavPathPoint& Point : Path.GetPathPoints()) Points.Add(Point.Location);
		return Points;
	}
}
