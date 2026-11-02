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

	// How close sideways to its destination an agent has arrived, in cm. Well over an agent radius: agents can't overlap
	// (UCrowdCollisionProcessor), so with a tighter radius only one of a group heading to the same waypoint could ever arrive
	static constexpr float ArrivalRadius{ 150.f };

	// How close in height to its destination an agent has arrived, in cm: closer than a floor above or below
	static constexpr float SameFloorHeight{ 100.f };

	// An agent that stops making progress this close to its destination (cm, sideways) has arrived: the crowd at the
	// waypoint is in the way (bArrivedInCrowd, set by Walk To Destination)
	static constexpr float CrowdArrivalRadius{ 400.f };

	// An agent at Location has reached the waypoint it claimed. False while it has no waypoint, as Destination is then the old one's.
	// The one arrival test: the At Destination condition and Walk To Destination task must agree, or Walk succeeds where
	// Arrived can't be entered and the state tree loops
	bool IsAtDestination(const FVector& Location) const {
		return TargetWaypoint.IsValid()
			&& (bArrivedInCrowd || IsWithin(Location, ArrivalRadius));
	}

	// Within Radius of Destination sideways, and on the same floor
	bool IsWithin(const FVector& Location, float Radius) const {
		return FVector::Dist2D(Location, Destination) <= Radius
			&& FMath::Abs(Location.Z - Destination.Z) <= SameFloorHeight;
	}
};
