#pragma once

#include "CoreMinimal.h"
#include "CrowdLift.h"
#include "CrowdZoneTypes.h"

/**
 * One zone as an agent's path search sees it (FCrowdAgentCostFilter): what its cost depends on, copied from the zone subsystem
 * so the search, which asks about every polygon it looks at, reads plain numbers: no claims or gates to look up. The same for
 * every agent; each agent's own weights are applied to it (FCrowdRoutePreference).
 */
struct FCrowdZoneCost {
	int32 ZoneId{ INDEX_NONE };
	// Its built centre line (cm) and width (wall to wall): what makes a polygon part of it (CrowdLaneRouting::IsInZone)
	TArray<FVector> CentreLine;
	float Width{};
	// The box a polygon's centre must be in to be in the zone: the line's box grown by half its width and the floor tolerance
	// (a cheap test before the exact one)
	FBox Bounds{ ForceInit };
	// The line's length (cm): the lane agents queue to fill
	float LengthCm{};
	// Whether agents must go its way (FCrowdZoneSettings::bFlowMandatory): off, agents with Defiance may go against it
	bool bFlowMandatory{ true };

	// How fast its belt carries along its lanes (cm/s); 0 without one
	float BeltCmPerSecond{};

	// What kinds of zone it is (CrowdZoneFlow::KindsOf): a personality may be kept out of some (FCrowdRoutePreference::BlockedZones)
	ECrowdZoneKind Kinds{ ECrowdZoneKind::None };

	// Going through it one way: 0 along its centre line, 1 against it
	struct FWay {
		// Not closed to that way for now. If it is closed: bClosedForNow says it will open (an alternating zone facing the other
		// way, holding or switching: FCrowdRouteChoiceTuning::SwitchWaitSeconds), otherwise it stays closed (a one-way zone the
		// other way, nothing gets through: a path never goes that way where the zone's flow is mandatory (bFlowMandatory) and for an
		// agent that doesn't consider it (FCrowdRouteChoiceTuning::AgainstFlowChanceByDefiance), and elsewhere pays AgainstFlowSeconds).
		// A way closed for now pays the wait for it to turn
		bool bOpen{ true };
		bool bClosedForNow{ false };
		// Whether it has lanes to walk on that way (a one-lane escalator has only standing ones)
		bool bHasWalkingLanes{ true };
		// Agents heading into the lane it would take, per lane: the emptiest walking lane's and the emptiest standing lane's
		// (their routes' claims)
		float WalkLoad{};
		float StandLoad{};
		// A zone with a Max inside (a gantry): how long (s) the queue at its gate takes to get through, those queued and those on
		// their way (FCrowdZoneGate::EstimateWait); 0 without a Max inside. And the same with one agent fewer ahead: an agent that
		// already heads into the zone (planning again) is not its own queue
		float GateWaitSeconds{};
		float GateWaitIfOneFewer{};
		// How fast the belt carries along that way (cm/s; against it where no lane goes that way)
		float BeltCmPerSecond{};
	};
	FWay Ways[2];
};

/**
 * One lift's link as an agent's path search sees it (a lift joins every two of its stops by a link): the trip along it each way, from the
 * lower stop up and from the upper stop down, for an agent who is not disabled and one who is: the cabin's state and the queue now, the same
 * for every agent; each agent's own weights are applied to it (CrowdLift::TripCostSeconds)
 */
struct FCrowdLiftLinkCost {
	int32 LiftId{ INDEX_NONE };
	int32 LowStop{ INDEX_NONE };
	int32 HighStop{ INDEX_NONE };
	// Where its two ends are (the lobbies, world cm): how a path's step over a link is known for this one
	FVector LowLobby{ FVector::ZeroVector };
	FVector HighLobby{ FVector::ZeroVector };
	CrowdLift::FTrip& TripOf(CrowdLift::ELiftDirection Direction, bool bDisabled) { return Trips[int32(Direction)][bDisabled ? 1 : 0]; }
	const CrowdLift::FTrip& TripOf(CrowdLift::ELiftDirection Direction, bool bDisabled) const { return Trips[int32(Direction)][bDisabled ? 1 : 0]; }

private:
	// [direction][disabled]: use TripOf
	CrowdLift::FTrip Trips[2][2];
};

// A navmesh polygon's zones (IDs): the one it is in (CrowdLaneRouting::IsPolygonInZone), INDEX_NONE for none, and every one it overlaps
// (MeasurePolygonInZone; the one it is in too), which a step through it may go along. Copied out of the cache for each step: room for
// a bank of gantries without allocating
struct FCrowdZonesOfPolygon {
	int32 InZoneId{ INDEX_NONE };
	TArray<int32, TInlineAllocator<8>> OverlappedZoneIds;
};

/**
 * Each navmesh polygon's zones, found as the searches reach polygons and kept: they depend only on the navmesh and the zones' shapes,
 * so they outlive the snapshots (the zone subsystem starts them again when either changes). Under its own lock: searches look polygons
 * up as they go.
 */
struct FCrowdPolygonZones {
	mutable FCriticalSection Lock;
	// Polygon (navmesh node reference) -> its zones
	mutable TMap<uint64, FCrowdZonesOfPolygon> ZonesOf;
};

/**
 * The zones' costs at one time, shared by every path search made while it's current (UCrowdZoneSubsystem::GetZoneCostSnapshot:
 * made again every FCrowdRouteChoiceTuning::ZoneCostRefreshSeconds, whenever agents claim or release lanes (the queues just
 * changed), and when the zones or the navmesh change).
 */
struct FCrowdZoneCostSnapshot {
	double Time{};
	// A point further above or below a zone's line than this is on another floor (FCrowdLaneLayoutTuning::FloorTolerance)
	double FloorTolerance{};
	TArray<FCrowdZoneCost> Zones;
	// A zone's index in Zones by its ID
	TMap<int32, int32> IndexOfZone;
	// The fastest belt of any zone (cm/s): the search's heuristic can't assume faster than walking along it
	float MaxBeltCmPerSecond{};
	// The lifts' links
	TArray<FCrowdLiftLinkCost> LiftLinks;
	// Where polygons' zones are kept (shared with the snapshots before and after)
	TSharedPtr<FCrowdPolygonZones> Polygons;
};
