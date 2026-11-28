#pragma once

#include "CoreMinimal.h"
#include "SpawnerWaypoint.h"
#include "CrowdZoneTypes.h"
#include "FruinScale.h"

class ACrowdLaneZone;
class ACrowdLift;

// A "photo" of one layout object: its transform and the settings the editor can change.
// Used by undo / redo (ULayoutUndoRedoSystem), copy / paste (ULayoutClipboard) and the replay timeline (FLayoutReplayTrack).
// Every setting the panel can edit must be here (Refresh, ApplyTo, operator==, Serialize) and in the layout file, or
// undo, copy and replays will miss it
struct LAYOUTEDITOR_API FLayoutObjectState {
	FTransform Transform;
	FString WaypointName;	//Waypoints and spawners: the name steps find them by
	TArray<FString> WaypointSets;	//Waypoints and spawners: the sets SET steps pick from
	//Waypoints and spawners: length and width (m) of the area arriving agents each pick a spot in, and how close (m) to it has arrived
	FVector2D ArrivalArea = FVector2D(ABaseWaypoint::DefaultArrivalAreaSize);
	float ArrivalTolerance = ABaseWaypoint::DefaultArrivalTolerance;
	FVector2D PlaneSize = FVector2D::ZeroVector;	//Throughput gates

	// Spawners
	int32 BatchCount = 0;
	float SpawnDelay = 0.f;
	float SpawnLength = 0.f;
	float SpawnWidth = 0.f;
	FSoftObjectPath Personality;	//By path: the profile may be unloaded while no spawner uses it
	TArray<TPair<FSoftObjectPath, float>> PersonalityMix;	//A mixed crowd: each profile's weight (percent), by path; empty: not mixed
	TArray<FControllerEntry> Steps;

	// Lane zones (ACrowdLaneZone's panel settings, as it holds them: belt speed in m/s)
	ECrowdLaneFlow LaneFlow = ECrowdLaneFlow::TwoWay;
	bool bFlowMandatory = true;
	int32 LaneCount = 0;
	float BeltSpeed = 0.f;
	float MaxHoldSeconds = 10.f;	//The zone's default
	int32 MaxAgentsInside = 0;	//0: no limit
	bool bEscalatorDown = false;	//Escalators: runs down

	// Lifts (ACrowdLift): how many floors it serves, how far apart (m) and how fast the cabin goes (m/s)
	int32 LiftStops = 2;
	float LiftSpacing = 4.5f;
	float LiftSpeed = 1.5f;
	int32 LiftRearDoors = 0;	//Lifts: a bit for each floor whose door is at the back (the cabin has doors at both ends)

	EFruinAreaType DensityAreaType = EFruinAreaType::Queuing;	//Density Areas (ADensityArea): the kind of area it marks

	// Read the object into this photo. Returns true if anything changed
	bool Refresh(const AActor& Actor);

	// Put this photo back onto the object (not the name: only a new object can take it)
	void ApplyTo(AActor& Actor) const;

	// Before a new object starts (undoing a delete, or a paste): give it the saved name, sets, spawner and lane zone settings
	void ApplyBeforeBeginPlay(AActor& Actor) const;

	void ApplySpawnerSettings(ASpawnerWaypoint& Spawner) const;

	// Gives a waypoint or spawner this photo's arrival area and arrival tolerance
	void ApplyArrivalSettings(ABaseWaypoint& Waypoint) const;

	// Gives a lane zone this photo's settings. Only what differs is set, so an unchanged zone doesn't restart its settle time
	// (and its lane rebuild)
	void ApplyLaneZoneSettings(ACrowdLaneZone& Zone) const;

	// Gives a lift this photo's floors, spacing and speed. Only what differs is set (each setter fits its parts and links again)
	void ApplyLiftSettings(ACrowdLift& Lift) const;

	// Same photo (tiny rounding differences ignored)
	bool operator==(const FLayoutObjectState& Other) const;

	// Writes or reads every field (replay files). Steps by path (FControllerEntryPaths); a damaged count sets Ar's error.
	// FileVersion: the file's FLayoutReplayTrack::Version (lane zone settings from 2 on, arrival from 3, Density Area kind from
	// 4, a lift's settings from 5, its back doors from 6, a spawner's personality mix from 7); writing, always the current one
	void Serialize(FArchive& Ar, int32 FileVersion);
};
