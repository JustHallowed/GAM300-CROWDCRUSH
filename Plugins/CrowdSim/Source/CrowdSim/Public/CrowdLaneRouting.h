#pragma once

#include "CoreMinimal.h"

struct FNavCorridor;
struct FNavCorridorPortal;
struct FZoneGraphStorage;

// Where a path runs through a zone, and a lane it can take there (CrowdLaneRouting::LanesForRun)
struct FCrowdLaneCrossing {
	int32 ZoneId{ INDEX_NONE };
	int32 LaneIndex{ INDEX_NONE };
	// Where the lane is joined and left: the lane segment (from its first point) and the point on it
	int32 EntrySegment{};
	int32 ExitSegment{};
	FVector Entry{ FVector::ZeroVector };
	FVector Exit{ FVector::ZeroVector };
	// How far (cm) the lane is from the path where it's joined plus where it's left: the detour of taking it
	double PathDistance{};
};

// Where a sampled path first runs along a zone: where it comes in and goes out, and which way along the zone's line
struct FCrowdZoneRun {
	FVector PathIn{ FVector::ZeroVector };
	FVector PathOut{ FVector::ZeroVector };
	// +1: along the zone's centre line (from its first point to its last), -1: against it
	int32 Direction{};
};

/**
 * How an agent picks among the lanes going its way: the nearest one, or one further from its path that fewer agents are
 * heading into. Neutral for every agent for now; phase 4 sets it from the agent's personality (an impatient agent moves to
 * the emptiest lane, a patient one keeps to its own). Queueing (waiting, cutting in) is separate.
 */
struct FCrowdLanePreference {
	// How much further (cm, joining plus leaving) an agent goes to have one agent fewer in its lane. 0: always the nearest
	// lane. With the default, the next lane out (a lane width further at each end, 150 cm) is taken once three more agents
	// are heading into the nearest one (at two it's a tie, which keeps the nearest)
	float DetourPerAgent{ 75.f };
};

/**
 * The geometry of hybrid routes (no world needed): where a path runs along a zone, which of its lanes go the path's way,
 * and lane stretches as path corridor portals. UCrowdZoneSubsystem::BuildRoute puts them together with the navmesh.
 */
namespace CrowdLaneRouting {
	// A path that runs through a zone for less than this (cm) walks the navmesh there: crossing a corridor, not along it
	constexpr float MinLaneStretch{ 150.f };

	// Zones one route goes through along their lanes at most
	constexpr int32 MaxZonesPerRoute{ 4 };

	// Path points (cm) PathSampleStep apart along it, for FindZoneRun
	CROWDSIM_API TArray<FVector> SamplePath(TConstArrayView<FVector> Path);

	// How far along Path (cm) its point nearest Point is (2D)
	CROWDSIM_API double DistanceAlong(TConstArrayView<FVector> Path, const FVector& Point);

	// Where the sampled path first runs along a zone (its line and width) for at least MinLaneStretch. False if it runs along
	// none (crossing it isn't running along it)
	CROWDSIM_API bool FindZoneRun(TConstArrayView<FVector> Samples, TConstArrayView<FVector> CentreLine, float Width, FCrowdZoneRun& OutRun);

	// The zone's lanes going a run's way, best (nearest the path) first. None: none go its way (a one-way zone against it)
	CROWDSIM_API TArray<FCrowdLaneCrossing> LanesForRun(const FCrowdZoneRun& Run, const FZoneGraphStorage& Storage);

	// FindZoneRun then LanesForRun (tests): false if the path runs along the zone nowhere, or no lane there goes its way
	CROWDSIM_API bool FindCrossingsInZone(TConstArrayView<FVector> Samples, TConstArrayView<FVector> CentreLine, float Width,
		const FZoneGraphStorage& Storage, TArray<FCrowdLaneCrossing>& OutBestFirst);

	// Whether Point is in a zone (within half its width of its line, on its floor, between its ends), and the line's
	// direction there (3D: up or down an escalator)
	CROWDSIM_API bool IsInZone(TConstArrayView<FVector> CentreLine, float Width, const FVector& Point, FVector* OutTangent = nullptr);

	// How far (cm, along the line, 2D) Point is into a zone from the end a walker going Direction (+1 along the line, -1
	// against) comes in by
	CROWDSIM_API double DepthInZone(TConstArrayView<FVector> CentreLine, const FVector& Point, int32 Direction);

	// What taking a crossing's lane costs an agent with this preference when Load agents are heading into it (lower is better)
	CROWDSIM_API double LaneCost(const FCrowdLaneCrossing& Crossing, int32 Load, const FCrowdLanePreference& Preference);

	// Sorts crossings cheapest first (LaneCost, with each lane's load from LoadOf); ties keep their order (nearest first)
	CROWDSIM_API void SortByCost(TArray<FCrowdLaneCrossing>& InOutCrossings, TFunctionRef<int32(const FCrowdLaneCrossing&)> LoadOf,
		const FCrowdLanePreference& Preference);

	// The length (cm) of a walk through points
	CROWDSIM_API double Length(TConstArrayView<FVector> Points);

	// A lane claim lasts the walk at the agent's speed, but at least this slow (cm/s), so a stopped agent's claim still ends
	constexpr float MinClaimSpeed{ 50.f };

	// How long (s) an agent's claim on a lane lasts: until it should be through it, having walked WalkBefore (cm: its route up
	// to the walk to this lane), then ToLane to the lane, then the lane's Stretch, at Speed (cm/s)
	CROWDSIM_API double ClaimSeconds(double WalkBefore, double ToLane, double Stretch, float Speed);

	// The points a walker goes through along a crossing's lane stretch: its entry, the lane's points between, its exit
	CROWDSIM_API TArray<FVector> StretchPoints(const FZoneGraphStorage& Storage, const FCrowdLaneCrossing& Crossing);

	// Adds a crossing's lane stretch to a path corridor: a portal at each stretch point, its sides the lane's edges
	CROWDSIM_API void AppendLaneStretch(const FZoneGraphStorage& Storage, const FCrowdLaneCrossing& Crossing, FNavCorridor& InOutCorridor);

	// Adds portals to a path corridor, joined where they meet (a portal at the last one's place, in 2D, is dropped)
	CROWDSIM_API void AppendPortals(TConstArrayView<FNavCorridorPortal> Portals, FNavCorridor& InOutCorridor);

	// A whole lane as a path corridor (debugging and tests). False for a lane with fewer than 2 points
	CROWDSIM_API bool MakeLaneCorridor(const FZoneGraphStorage& Storage, int32 LaneIndex, FNavCorridor& OutCorridor);
}
