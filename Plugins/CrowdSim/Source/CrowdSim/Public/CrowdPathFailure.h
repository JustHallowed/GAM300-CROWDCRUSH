#pragma once

#include "CoreMinimal.h"

// Why an agent's walk, or a check of a route, didn't get there. Diagnostics only (the layout agent's get_agents and explain_route
// read it): nothing in the simulation decides by it
enum class ECrowdPathFailure : uint8 {
	None,
	// No navigation data where it starts
	NoNavmesh,
	// The path search found nothing at all
	NoPath,
	// The search only found a path that ends short of the goal: not connected (walled off, a gap too narrow, a slope cut off),
	// or every way is one this agent may not take
	PartialPath,
	// Its goal is in a way it may not take (a zone of a kind it never uses, against a mandatory flow)
	GoalForbidden,
	// Its path rides a lift and routes don't use lifts (Crowd Lanes → Lift → Routes use lifts)
	LiftsNotUsed,
	// Its path rides a lift, but there is no whole path to that lift's lobby
	NoPathToLobby,
	// The path has fewer than two points once overlapping ones are dropped
	PathTooShort,
	// Through a zone closed to it (one-way the other way, against a mandatory flow) with no way round, for now
	ZoneClosed,
	// A walk that must keep out of lane-only zones (Dwell) has no way round them
	NoWayOutsideZones,
	// No corridor came of the route
	NoCorridor,
	// It stopped making progress for several checks in a row (Walk To Destination's stuck check)
	Stuck,
	// It walked to the end of its path and isn't at its goal: its path was a partial one
	EndOfPartialPath,
	// Its route rides a lift that is gone or out of service
	NoLiftToAsk,
	// The waypoint its step walks to is gone (deleted, or not claimed yet): it claims its step's target again
	NoTarget,
};

namespace CrowdPathFailure {
	// A short snake_case name ("partial_path") and a sentence saying what it means for the layout
	CROWDSIM_API const TCHAR* GetName(ECrowdPathFailure Failure);
	CROWDSIM_API const TCHAR* Describe(ECrowdPathFailure Failure);
}
