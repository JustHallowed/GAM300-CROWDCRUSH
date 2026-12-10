#pragma once

#include "CoreMinimal.h"
#include "CrowdAgentDiagnostics.h"
#include "CrowdLiftRiding.h"
#include "CrowdLiftSubsystem.h"
#include "MassEntityTypes.h"

class AActor;
class ASpawnerWaypoint;
class UCrowdPersonalityProfile;

/**
 * What one spawner agent is doing now, read from its fragments, its ST_Crowd state and the zone, lift and diagnostics subsystems, for
 * debugging tools (the layout agent's get_agents). A copy: nothing in it points into Mass.
 */
struct CROWDSIM_API FCrowdAgentSnapshot {
	FMassEntityHandle Entity;

	// The spawner that made it (null for an agent no spawner lists, e.g. one being made again by the replay)
	TWeakObjectPtr<const ASpawnerWaypoint> Spawner;
	TWeakObjectPtr<const UCrowdPersonalityProfile> Profile;
	bool bDisabled{ false };
	// Hurried on its current step (CrowdHurry::IsHurried)
	bool bHurried{ false };

	FVector Location{ FVector::ZeroVector };
	// Flat speed, cm/s
	float Speed{};

	// The leaf of its active ST_Crowd states (Walk, Queue, Retry, Dwell, ...), and the whole active path ("Root/Floor/Walk")
	FString State;
	FString StatePath;

	// Its step (0-based) of its spawner's steps, how many there are, and whether it has done them all
	int32 StepIndex{};
	int32 StepCount{};
	bool bStepsDone{ false };

	// The waypoint its step walks to (null while it has none) and the spot in its area it heads for
	TWeakObjectPtr<AActor> Target;
	FVector Destination{ FVector::ZeroVector };

	// Its last walk failed and it hasn't arrived anywhere since; seconds until it may plan again after a refused route (0: may now)
	bool bLastWalkFailed{ false };
	bool bArrivedInCrowd{ false };
	double RetryInSeconds{};

	// In a queue (a gantry's or a lift's: UCrowdQueueDirectory), and in a gantry's queue or let into one (UCrowdZoneSubsystem::IsAtGate)
	bool bQueued{ false };
	bool bAtGate{ false };

	// The ids of the zones its route takes lanes in (its claims) and of the zones it avoids for now (stuck there, or moved to another gantry)
	TArray<int32> RouteZoneIds;
	TArray<int32> AvoidedZoneIds;

	// Its lift ride: what its walk does next on it (NotOnALift without one) and the ride it asked for
	CrowdLift::ELegStep LiftStep{ CrowdLift::ELegStep::NotOnALift };
	FCrowdPlannedRide Ride;

	// Its last failed walk (Reason None if it has had none)
	FCrowdAgentLastFailure LastFailure;
};

namespace CrowdAgentInspector {
	// The names of ST_Crowd's states that tools tell apart (FCrowdAgentSnapshot::State is the active leaf's name): walking to a step's
	// waypoint, waiting to plan again after a failed walk, stopping between steps. Renaming one of them in ST_Crowd must rename it here
	inline const TCHAR* const WalkStateName = TEXT("Walk");
	inline const TCHAR* const RetryStateName = TEXT("Retry");
	inline const TCHAR* const DwellStateName = TEXT("Dwell");

	// Every spawner agent in World now. False (and OutAgents empty) while Mass is processing, when its entities can't be read. Game thread
	CROWDSIM_API bool CollectAgents(UWorld& World, TArray<FCrowdAgentSnapshot>& OutAgents);
}
