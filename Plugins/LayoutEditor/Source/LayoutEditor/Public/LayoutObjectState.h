#pragma once

#include "CoreMinimal.h"
#include "SpawnerWaypoint.h"
#include "CrowdZoneTypes.h"
#include "FruinScale.h"

class ACrowdLaneZone;
class ULayoutEditorSystem;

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
	TArray<FControllerEntry> Steps;

	// Lane zones (ACrowdLaneZone's panel settings, as it holds them: belt speed in m/s)
	ECrowdLaneFlow LaneFlow = ECrowdLaneFlow::TwoWay;
	bool bFlowMandatory = true;
	int32 LaneCount = 0;
	float BeltSpeed = 0.f;
	float MaxHoldSeconds = 10.f;	//The zone's default
	int32 MaxAgentsInside = 0;	//0: no limit
	bool bEscalatorDown = false;	//Escalators: runs down

	EFruinAreaType DensityAreaType = EFruinAreaType::Queuing;	//Density Areas (ADensityArea): the kind of area it marks

	// Read the object into this photo. Returns true if anything changed
	bool Refresh(const AActor& Actor);

	// Put this photo back onto the object. A waypoint is renamed to the photo's name (ABaseWaypoint::SetWaypointName);
	// returns false if another waypoint holds that name, leaving the name as it was (everything else is applied).
	// Spawner steps aimed at the name are the spawners' own photos, not changed here
	bool ApplyTo(AActor& Actor) const;

	// True if the spawner has a NAME step going to the waypoint of that class with that name
	static bool HasStepTargeting(const ASpawnerWaypoint& Spawner, const UClass* WaypointClass, const FString& Name);

	// The layout's spawners (placed and the level's) with a NAME step going to that waypoint: the ones a rename changes
	static TArray<ASpawnerWaypoint*> FindSpawnersTargeting(const ULayoutEditorSystem& Layout, const UClass* WaypointClass, const FString& Name);

	// Points the spawners' NAME steps at other waypoints: (waypoint class, old name) -> new name (a rename, or paste aiming
	// pasted spawners at the copies of waypoints pasted with them). SET steps are left alone. Returns how many steps changed
	static int32 RetargetSteps(TConstArrayView<ASpawnerWaypoint*> Spawners, const TMap<TPair<const UClass*, FString>, FString>& NewNames);
	static int32 RetargetSteps(TConstArrayView<ASpawnerWaypoint*> Spawners, const UClass* WaypointClass, const FString& OldName, const FString& NewName);

	// Before a new object starts (undoing a delete, or a paste): give it the saved name, sets, spawner and lane zone settings
	void ApplyBeforeBeginPlay(AActor& Actor) const;

	void ApplySpawnerSettings(ASpawnerWaypoint& Spawner) const;

	// Gives a waypoint or spawner this photo's arrival area and arrival tolerance
	void ApplyArrivalSettings(ABaseWaypoint& Waypoint) const;

	// Gives a lane zone this photo's settings. Only what differs is set, so an unchanged zone doesn't restart its settle time
	// (and its lane rebuild)
	void ApplyLaneZoneSettings(ACrowdLaneZone& Zone) const;

	// Same photo (tiny rounding differences ignored)
	bool operator==(const FLayoutObjectState& Other) const;

	// Writes or reads every field (replay files). Steps by path (FControllerEntryPaths); a damaged count sets Ar's error.
	// FileVersion: the file's FLayoutReplayTrack::Version (lane zone settings from 2 on, arrival from 3, Density Area kind from
	// 4); writing, always the current one
	void Serialize(FArchive& Ar, int32 FileVersion);
};
