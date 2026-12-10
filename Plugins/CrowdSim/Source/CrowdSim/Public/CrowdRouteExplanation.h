#pragma once

#include "CoreMinimal.h"
#include "CrowdPathFailure.h"
#include "CrowdLift.h"
#include "CrowdZoneTypes.h"

// A zone a path runs along (UCrowdZoneSubsystem::FindZoneHit): which, which way (+1 along its line, -1 against), whether that is
// against the way its lanes go now and whether its flow is mandatory, and what kinds of zone it is (a standard gantry, an escalator)
struct FCrowdRouteZoneRun {
	int32 ZoneId{ INDEX_NONE };
	int32 Direction{ 1 };
	bool bAgainstFlow{ false };
	bool bFlowMandatory{ false };
	ECrowdZoneKind Kinds{ ECrowdZoneKind::None };
};

/**
 * What UBaseControllerProcessor::ExplainPath found: the path an agent would search for between two points, or why there is none.
 * Debugging and validation only (the layout agent's explain_route and validate_layout).
 */
struct CROWDSIM_API FCrowdRouteExplanation {
	// Where the search starts and ends, on the navmesh where it was found near enough (as an agent and a waypoint are put on it)
	FVector Start{ FVector::ZeroVector };
	FVector End{ FVector::ZeroVector };
	bool bStartOnNavmesh{ false };
	bool bEndOnNavmesh{ false };

	// Searched with the agent's own costs (smart pathing on, zones placed); otherwise the plain shortest path, which knows no zone rules
	bool bCostSearch{ false };

	// Whether its path gets to End and, if not, why
	bool bReached{ false };
	ECrowdPathFailure Failure{ ECrowdPathFailure::None };

	// Its path (cm; to where it ends when it falls short), its length (cm) and what it costs the agent (the search's cost: cm of walking
	// at its pace as its weights see it)
	TArray<FVector> Points;
	double Length{};
	double Cost{};

	// The zones it runs along, in order
	TArray<FCrowdRouteZoneRun> ZoneRuns;

	// The lift it rides, if its path goes over a lift's link (the route ends at its lobby, and goes on from where it comes out)
	CrowdLift::FLeg Lift;

	// Not reached: whether it would be without the kinds of zone its personality never uses, and whether it would be ignoring every
	// zone's rules (the plain shortest path): which of its rules stands in the way, or that the navmesh doesn't connect at all
	bool bReachedWithoutBlockedZones{ false };
	bool bReachedIgnoringZoneRules{ false };
};
