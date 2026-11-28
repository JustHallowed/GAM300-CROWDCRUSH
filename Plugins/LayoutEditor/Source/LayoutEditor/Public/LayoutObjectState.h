#pragma once

#include "CoreMinimal.h"
#include "SpawnerWaypoint.h"
#include "CrowdZoneTypes.h"
#include "FruinScale.h"

class ACrowdLaneZone;
class ACrowdLift;

// One personality of a spawner's mix in a FLayoutObjectState: referred to as FLayoutObjectState::Personality is (its id in
// the shared personalities, and its asset), with its weight
struct LAYOUTEDITOR_API FPersonalityMixRef {
	FGuid Id;
	FSoftObjectPath Asset;
	float Weight = 0.f;

	bool operator==(const FPersonalityMixRef& Other) const { return Id == Other.Id && Asset == Other.Asset && Weight == Other.Weight; }
};

// A "photo" of one layout object: its transform, the settings the editor can change and where it came from (made by
// the floorplan importer).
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
	FGuid Personality;	//Its personality's id in the shared personalities (UCrowdPersonalityLibrary): a rename keeps it. Invalid: none
	FSoftObjectPath PersonalityAsset;	//The PP_* asset: the personality's source, or the asset itself held instead of a copy. Used when the library doesn't have the id (a personality made on another machine, or a layout track before version 5)
	// A mixed crowd: each personality (referred to as Personality and PersonalityAsset are) and its weight (percent); empty: not mixed
	TArray<FPersonalityMixRef> PersonalityMix;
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

	// Made by the floorplan importer (USiteImportSubsystem), which replaces such objects on the next Generate or Clear.
	// Kept on the actor as FromFloorplanTag, so undo, redo and replay seeks, which re-make objects as new actors, keep it.
	// A paste is hand-placed: ULayoutClipboard copies with it off
	bool bFromFloorplan = false;

	static const FName FromFloorplanTag;
	static bool IsFromFloorplan(const AActor& Actor) { return Actor.Tags.Contains(FromFloorplanTag); }
	/**
	 * Tags the actor as made by the floorplan importer (or not). A generated block standing more than MaxStepUpCm above the
	 * level's floor (Z = 0: a wall or slab of an upper floor) also stops filling collision underneath for the navmesh, which
	 * would make the floor below it unwalkable; at or near the floor it fills, as its type does. Hand-placed objects keep
	 * their type's setting. Called with the actor at its place (Generate, undo/redo and seeks through ApplyTo, loading)
	 */
	static void SetFromFloorplan(AActor& Actor, bool bIsFromFloorplan);

	/** How far above the level's floor a generated block's bottom may be and still fill underneath for the navmesh (cm) */
	static constexpr double MaxStepUpCm = 35.0;

	// Read the object into this photo. Returns true if anything changed
	bool Refresh(const AActor& Actor);

	// Put this photo back onto the object. A waypoint is renamed to the photo's name (ABaseWaypoint::SetWaypointName);
	// returns false if another waypoint holds that name, leaving the name as it was (everything else is applied).
	// Spawner steps aimed at the name are the spawners' own photos, not changed here (renaming with them: LayoutWaypointNames)
	bool ApplyTo(AActor& Actor) const;

	// Before a new object starts (undoing a delete, or a paste): give it the saved name, sets, spawner and lane zone settings
	void ApplyBeforeBeginPlay(AActor& Actor) const;

	void ApplySpawnerSettings(ASpawnerWaypoint& Spawner) const;

	// The spawner's personality in this photo: the library's with its id (one deleted this session: what its spawners
	// were given instead, maybe none, with one warning per id), else the shared copy of PersonalityAsset
	UCrowdPersonalityProfile* FindPersonality(const ASpawnerWaypoint& Spawner, bool bWarn = true) const;

	// Is Live (Refresh of Actor) what ApplyTo would leave Actor in: this photo with its personality as it resolves now.
	// What a seek compares with, so a personality deleted or renumbered since isn't a difference every time
	bool MatchesApplied(const FLayoutObjectState& Live, const AActor& Actor) const;

	// How a state refers to a personality: its id if it's one of the shared ones (UCrowdPersonalityLibrary), and its
	// asset (a copy's source, or the asset itself held instead of a copy). Both empty for none
	static void GetPersonalityRef(const UCrowdPersonalityProfile* Profile, FGuid& OutId, FSoftObjectPath& OutAsset);

	// A personality referred to by id and asset (as Personality / PersonalityAsset, or a mix entry), resolved as FindPersonality does
	static UCrowdPersonalityProfile* ResolvePersonality(const ASpawnerWaypoint& Spawner, const FGuid& Id, const FSoftObjectPath& Asset, bool bWarn);

	// The spawner's mix refs (only entries that have a profile, as saving and loading keep)
	static TArray<FPersonalityMixRef> GetMixRefs(const ASpawnerWaypoint& Spawner);

	// This photo's mix as ApplyTo would give it to Spawner (entries that no longer resolve dropped)
	TArray<FPersonalityMixEntry> FindPersonalityMix(const ASpawnerWaypoint& Spawner, bool bWarn = true) const;

	// Gives a waypoint or spawner this photo's arrival area and arrival tolerance
	void ApplyArrivalSettings(ABaseWaypoint& Waypoint) const;

	// Gives a lane zone this photo's settings. Only what differs is set, so an unchanged zone doesn't restart its settle time
	// (and its lane rebuild)
	void ApplyLaneZoneSettings(ACrowdLaneZone& Zone) const;

	// Gives a lift this photo's floors, spacing and speed. Only what differs is set (each setter fits its parts and links again)
	void ApplyLiftSettings(ACrowdLift& Lift) const;

	// Same photo (tiny rounding differences ignored)
	bool operator==(const FLayoutObjectState& Other) const;

	// The same but for the personality fields
	bool SameExceptPersonality(const FLayoutObjectState& Other) const;

	// Writes or reads every field (replay files). Steps by path (FControllerEntryPaths); a damaged count sets Ar's error.
	// FileVersion: the file's FLayoutReplayTrack::Version (lane zone settings from 2 on, arrival from 3, Density Area kind from
	// 4, the personality's id from 5 (before, its asset path), made by the floorplan importer from 6, a lift's settings from 7,
	// its back doors from 8, a spawner's personality mix from 9); writing, always the current one
	void Serialize(FArchive& Ar, int32 FileVersion);
};
