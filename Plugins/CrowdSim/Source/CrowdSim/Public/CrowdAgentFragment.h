#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "CrowdPersonality.h"
#include "CrowdAgentFragment.generated.h"

class ACrowdSpawner;
class UCrowdPersonalityProfile;

USTRUCT()
struct CROWDSIM_API FCrowdAgentFragment : public FMassFragment {
	GENERATED_BODY()

	UPROPERTY()
	TWeakObjectPtr<ACrowdSpawner> Spawner;

	// How the agent is: its baseline. How it walks, queues and chooses a route on this step is CrowdHurry::TraitsOf(this), which shifts it while the agent is
	// hurried: read that, not this, for those. (What a hurried agent never does, Dwell and Hesitate, and what is not about walking, reads this)
	UPROPERTY()
	FCrowdPersonality Personality;

	// The profile Personality was rolled from (its name and colour for the debug view), null for the neutral personality
	UPROPERTY()
	TWeakObjectPtr<const UCrowdPersonalityProfile> PersonalityProfile;

	// Set by Walk To Destination when it calls the agent arrived although it isn't within ArrivalRadius: it stopped making
	// progress within CrowdArrivalRadius of the waypoint, the crowd there in the way. Cleared when it claims or releases a
	// waypoint, and when its destination moves (UWaypointHandlerSubsystem::RefreshAgentsOf)
	UPROPERTY()
	bool bArrivedInCrowd{ false };

	// Its last Walk To Destination failed (stuck, blocked, no path) and it hasn't arrived anywhere since: it's trying to get
	// somewhere, so it doesn't stop to Linger or Wander (Personality Roll fails) until it does. Wander has no stuck check,
	// and a jammed agent that wandered stayed stuck for good
	UPROPERTY()
	bool bLastWalkFailed{ false };

	// Its route was refused (a zone closed to it, no path): Walk To Destination doesn't plan again before this (world
	// seconds), however soon the StateTree comes back to it (FCrowdWaitTuning::RouteRetryByPatience)
	UPROPERTY()
	double NextRouteAttempt{ 0. };

	UPROPERTY()
	int32 CrowdID{};

	// Index into UCrowdAgentProcessor's waypoint list, INDEX_NONE before the first pick
	UPROPERTY()
	int32 CurrentWaypoint = INDEX_NONE;	// Can be deprecated

	// Seconds left to wait at the current waypoint before picking the next one
	UPROPERTY()
	float IdleTimeLeft{};

	// Only the disabled UControllerFloorProcessor uses it (ST_Crowd's state is the walking state)
	UPROPERTY()
	bool bMovingToWaypoint = false;

	UPROPERTY()
	bool bWander = false;

	// The disabled UCrowdAgentProcessor's path version when the current path was found. A mismatch means the navmesh
	// has been rebuilt (a wall was placed or moved) or the waypoints changed since, so the path is re-planned.
	// (ST_Crowd keeps its own in FWalkToDestinationInstanceData, from UWaypointHandlerSubsystem::GetNavVersion.)
	UPROPERTY()
	int32 PathVersion{};

	UPROPERTY()
	FVector Destination{};

	// Waypoint the current Floor step walks to (Claim Waypoint in ST_Crowd), null while it has none: not picked yet,
	// or the step's target doesn't exist, in which case the agent waits
	UPROPERTY()
	TWeakObjectPtr<AActor> TargetWaypoint;

	// Only the disabled UControllerFloorProcessor uses it: seconds until a path to TargetWaypoint is asked for again after
	// none was found. ST_Crowd waits in its Retry state instead
	UPROPERTY()
	float PathRetryTimeLeft{};

	// The agent's own random numbers: every random choice ST_Crowd makes for it (linger and wander rolls, durations, the
	// waypoint of a SET step, the point in a waypoint's area) draws from here, never FMath. Seeded by its spawner
	// (ASpawnerWaypoint::SpawnRandom). Its seed is mutable, so a const fragment can draw too
	UPROPERTY()
	FRandomStream Random;

	// Random's seed at the agent's last decision point (MarkDecisionPoint): when it claimed or released a waypoint, or
	// spawned. The replay records it, and Run from Here, which restarts the StateTree from its root, puts Random back to
	// it, so the agent makes the same choices again from there
	UPROPERTY()
	int32 DecisionSeed{};

	// Call after changing what the replay records of an agent (step, target, destination), once its random draws are done
	void MarkDecisionPoint() { DecisionSeed = Random.GetCurrentSeed(); }

	// Seeds Random and starts a decision point there (spawning, restoring)
	void SeedRandom(int32 Seed) { Random.Initialize(Seed); MarkDecisionPoint(); }
};
