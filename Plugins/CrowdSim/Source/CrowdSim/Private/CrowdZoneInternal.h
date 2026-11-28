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
	// How far along a zone's line a path must go for it to run along the zone (FCrowdRouteTuning::MinLaneStretch), at most half the zone's
	// own length for a lane-only zone (a gantry, an escalator): a gantry is about as long as MinLaneStretch, and a path covers less of a
	// line than its length (IsInZone leaves out its ends), so none could be run along
	inline double MinStretchOf(const FCrowdZone& Zone, double Configured) {
		if (!CrowdZoneFlow::IsLaneOnly(Zone.BuiltSettings)) return Configured;
		double Length2D{};
		for (int32 i{ 1 }; i < Zone.BuiltCentreLine.Num(); ++i) Length2D += FVector::Dist2D(Zone.BuiltCentreLine[i - 1], Zone.BuiltCentreLine[i]);
		// Never under a few centimetres: a single sample is not a stretch
		constexpr double LeastStretchCm{ 20. };
		return FMath::Min(Configured, FMath::Max(Length2D * 0.5, LeastStretchCm));
	}

	// Whether Samples (a sampled path) run along Zone (CrowdLaneRouting::FindZoneRun with MinStretchOf): the one place that is asked, so no
	// caller can pass the raw MinLaneStretch
	inline bool RunsAlong(const FCrowdZone& Zone, TConstArrayView<FVector> Samples, FCrowdZoneRun& OutRun) {
		const UCrowdLaneSettings& Tuning{ UCrowdLaneSettings::Get() };
		return CrowdLaneRouting::FindZoneRun(Samples, Zone.BuiltCentreLine, Zone.BuiltWidth, MinStretchOf(Zone, Tuning.Routes.MinLaneStretch),
			Tuning.Layout.FloorTolerance, OutRun);
	}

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
