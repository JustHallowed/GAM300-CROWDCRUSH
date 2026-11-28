// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "DensityHeatmapTypes.h"
#include "FloorplanImage.h"
#include "SiteImportSubsystem.h"
#include "LayoutSaveLoad.generated.h"

class ULayoutEditorSystem;

/** One step of a spawner (FControllerEntry) as stored in a layout file. Types are saved by path, e.g. "/Script/CrowdSim.Waypoint".
 *  Files saved before the plugin migration (version 7) have /Script/Gam300.* paths, which FromSaveStep redirects. */
USTRUCT()
struct FLayoutSaveStep {
	GENERATED_BODY()

	UPROPERTY()
	FString StepType;	//Step struct: "/Script/CrowdSim.ControllerFloorFragment" (walk to the target), "/Script/CrowdSim.ControllerEndFragment" (despawn)...

	UPROPERTY()
	FString TargetClass;	//Class the target registered under, e.g. "/Script/CrowdSim.Waypoint". Empty for steps without a target

	UPROPERTY()
	FString Mode;	//EControllerNameMode: "NAME" (the waypoint called Target) or "SET" (a random one from the set called Target)

	UPROPERTY()
	FString Target;
};

/** One personality of a mixed spawner's crowd, referred to as FLayoutSaveObject's Personality is (id, name and asset) */
USTRUCT()
struct FLayoutSaveMixEntry {
	GENERATED_BODY()

	UPROPERTY()
	FString PersonalityId;	//Its id in the shared personalities. Empty: an asset held instead of a copy (Path)

	UPROPERTY()
	FString PersonalityName;	//Its name when saved, to find it by if the shared file doesn't have that id

	UPROPERTY()
	FString Path;	//Its PP_* asset: a copy's source, or the asset itself

	UPROPERTY()
	float Weight = 0.f;
};

/**
 * One placed object as stored in a layout file: its type and transform, plus a few per-type settings (a gate's Plane
 * Size, a waypoint's name, a spawner's batch, personality and steps). Other settings of actor classes come back with their class defaults.
 */
USTRUCT()
struct FLayoutSaveObject {
	GENERATED_BODY()

	UPROPERTY()
	FString Type;	//Type name, e.g. "Wall". Saved by name so adding new types doesn't break old files

	UPROPERTY()
	FVector Location = FVector::ZeroVector;	//Unreal units (cm)

	UPROPERTY()
	FRotator Rotation = FRotator::ZeroRotator;	//Degrees

	UPROPERTY()
	FVector Scale = FVector::OneVector;

	UPROPERTY()
	FString LevelActor;	//Level objects only: the actor's name in the level, found again on load instead of spawning a new one

	UPROPERTY()
	FVector2D PlaneSize = FVector2D::ZeroVector;	//Throughput gates only: width and height in cm before scaling. Zero keeps the default

	UPROPERTY()
	FString WaypointName;	//Waypoints and spawners only: the name spawner steps target it by. Empty gives a new <Class>_<n>

	UPROPERTY()
	TArray<FString> WaypointSets;	//Waypoints and spawners only: the sets it's in, which SET steps pick a random member of

	UPROPERTY()
	FVector2D ArrivalArea = FVector2D(-1.f, -1.f);	//Waypoints and spawners only: length and width (m) of the area arriving agents each pick a point in. Negative keeps the default

	UPROPERTY()
	float ArrivalTolerance = -1.f;	//Waypoints and spawners only: how close (m) to its point an agent has arrived. Negative keeps the default

	UPROPERTY()
	int32 BatchCount = -1;	//Spawners only: agents per batch. -1 keeps the default

	UPROPERTY()
	float SpawnDelay = -1.f;	//Spawners only: seconds between batches. -1 keeps the default

	UPROPERTY()
	FVector2D SpawnArea = FVector2D(-1.f, -1.f);	//Spawners only: length and width of the area agents start in, in m. Negative keeps the default

	UPROPERTY()
	FString PersonalityId;	//Spawners only (version 14): the Id of its personality in the shared personality file (UCrowdPersonalityLibrary). Empty: by Personality, else none

	UPROPERTY()
	FString PersonalityName;	//Spawners only (version 14): its personality's name, to find it by if the shared file doesn't have its id (UCrowdPersonalityLibrary::ResolveSaved)

	UPROPERTY()
	FString Personality;	//Spawners only: a PP_* asset's path, e.g. "/Game/Mass/Config/Personalities/PP_Tourist.PP_Tourist". Before version 14 its personality; from 14 the asset its personality was made from (to find it by if the shared file doesn't have its id), or the asset it holds instead of a copy. Empty: none

	UPROPERTY()
	TArray<FLayoutSaveMixEntry> PersonalityMix;	//Spawners only: a mixed crowd, each personality (id, name, asset) and its relative weight. Empty: not mixed

	UPROPERTY()
	TArray<FLayoutSaveStep> Steps;	//Spawners only: the steps its agents go through

	UPROPERTY()
	FString LaneFlow;	//Lane zones only: "TwoWay", "OneWay" or "Alternating" (ECrowdLaneFlow). Empty keeps the default (two-way)

	UPROPERTY()
	int32 LaneCount = -1;	//Lane zones only (version 10): lines of traffic, 0 as many as fit its width. Negative keeps the default (0)

	UPROPERTY()
	int32 FlowMandatory = -1;	//Lane zones only (version 10): 1 nobody goes against its flow, 0 agents may (by personality). -1 keeps the default (mandatory)

	UPROPERTY()
	float BeltSpeed = -1.f;	//Lane zones only: escalator / travelator speed in m/s, 0 for none. Negative keeps the default

	UPROPERTY()
	float MaxHoldSeconds = -1.f;	//Lane zones only: an alternating zone's hold before it switches, in s. Negative keeps the default

	UPROPERTY()
	int32 MaxAgentsInside = -1;	//Lane zones only: how many agents may be in it at a time, 0 no limit. Negative keeps the default (no limit)

	UPROPERTY()
	int32 EscalatorDown = -1;	//Escalators only: 1 runs down, 0 up. Negative keeps the default (up)

	UPROPERTY()
	int32 LiftStops = -1;	//Lifts only (version 14): how many floors it serves. Negative keeps the default (2)

	UPROPERTY()
	float LiftSpacing = -1.f;	//Lifts only: how far apart its floors are, in m. Negative keeps the default (4.5)

	UPROPERTY()
	float LiftSpeed = -1.f;	//Lifts only: the cabin's speed in m/s. Negative keeps the default (1)

	UPROPERTY()
	int32 LiftRearDoors = -1;	//Lifts only (version 15): a bit for each floor whose door is at the back. Negative keeps the default (none)

	UPROPERTY()
	bool bFromFloorplan = false;	//Walls made by the floorplan importer: generating again replaces them (USiteImportSubsystem)

	UPROPERTY()
	FString DensityAreaType;	//Density Areas only (version 13): "Walkway", "Stairway" or "Queuing" (EFruinAreaType). Empty keeps the default (queuing)
};

/**
 * An imported model (UModelImportSubsystem) used by the layout's objects. A copy of its files is saved next to the
 * layout, so the layout still loads after the model was removed from the palette, or on another computer.
 */
USTRUCT()
struct FLayoutSaveModel {
	GENERATED_BODY()

	UPROPERTY()
	FString Name;	//Type name the objects use (FLayoutSaveObject::Type). The model may have another name when loaded

	UPROPERTY()
	FString Hash;	//MD5 of the model's files (32 hex digits), to find it in the palette even if it was renamed. Empty if unknown

	UPROPERTY()
	FString File;	//Model file in the layout's model folder, e.g. "Duck/Duck.glb". Empty if it couldn't be copied there
};

/**
 * The floorplan the layout's walls were generated from (USiteImportSubsystem): a picture or a DXF drawing, and the
 * settings used, so the station reopens with it under its walls and can be generated again. The file is copied to
 * <name>_Reference next to the layout file.
 */
USTRUCT()
struct FLayoutSaveFloorplan {
	GENERATED_BODY()

	UPROPERTY()
	FString File;	//The picture or .dxf in the layout's reference folder, e.g. "Punggol.png". Empty: the layout has no floorplan

	UPROPERTY()
	FFloorplanSettings Settings;	//What a picture's walls were generated with (scale, threshold, angle...); applied on load even without a picture

	UPROPERTY()
	FDxfSettings Drawing;	//What a drawing's walls were generated with (wall layers, units, origin, ...). An older build keeps the .dxf (unread) but drops these when it re-saves; loading then guesses them again

	UPROPERTY()
	float Opacity = USiteImportSubsystem::DefaultPictureOpacity;	//How the picture is shown under the walls (AFloorplanUnderlay)

	UPROPERTY()
	bool bShowPicture = true;
};

/**
 * The density heatmap's settings (UHeatmapLayoutSubsystem, the Heatmap panel): Fruin tables, levels, colours, mode, cell
 * size. A file without them (before version 13) gets the defaults: Fruin's standard tables, levels found in the navmesh.
 */
USTRUCT()
struct FLayoutSaveHeatmap {
	GENERATED_BODY()

	UPROPERTY()
	FDensityHeatmapSettings Settings;

	UPROPERTY()
	bool bAutoLevels = true;	//The levels are found in the navmesh (false: Settings.Levels were set by hand)
};

/**
 * Everything in a layout file. Unreal's reflection (UPROPERTY) converts this to JSON and back,
 * so adding a field to the file is just adding a UPROPERTY here.
 */
USTRUCT()
struct FLayoutSaveFile {
	GENERATED_BODY()

	UPROPERTY()
	int32 Version = 19;	//Current format version. Bump when the format changes. 2: waypoints are saved too. 3: the level's own objects too. 4/5: (two branches) throughput gates, crowd spawners, imported models copied to <name>_Models. 6: all of them. 7: waypoint names, and spawners are ASpawnerWaypoint ("Spawner") with their steps. 8: same as 7, step types saved under /Script/CrowdSim (plugin migration), so older builds refuse the file instead of dropping the steps. 9: lane zones' flow, belt speed and hold. 10: lane zones' FlowMandatory and LaneCount (a version 9 build would drop them), so older builds refuse the file Fields added since without a bump (older builds ignore them): spawner Personality and SpawnArea, waypoint WaypointSets, ArrivalArea and ArrivalTolerance, lane zone MaxAgentsInside, Floorplan and bFromFloorplan (floorplan import). 11: the Escalator type and its EscalatorDown (an older build would leave escalators out and drop them on saving), so older builds refuse the file. 12: the Gantry types (the same reason). 13: the Density Area type and its DensityAreaType, and the Heatmap settings (the same reason). 14 (three branches): on improved-smart-navigation, the Lift type and its LiftStops, LiftSpacing and LiftSpeed; on ui, spawners refer to the shared personalities (UCrowdPersonalityLibrary's file, not the layout) by PersonalityId; on weixuan-v2, the floorplan drawing's layer roles Barriers, Boxes and Pillars (EDxfLayerRole, saved by name: an older build's JSON reader can't read a role name it doesn't know and would call the whole file invalid), so older builds refuse the file. 15 (two branches): on improved-smart-navigation, LiftRearDoors; on weixuan-v2, the roles Gantries and Escalators (the same reason). 16 (weixuan-v2): the role Labels (the same reason; the spawners and waypoints made from it are ordinary objects). 17 (weixuan-v2): the role Stairs (the same reason; its stairs are ordinary Boxes). 18: both merged (personality ids and every layer role), so builds of either branch refuse the file. 19: the Lift type merged in too, and a spawner's PersonalityMix entries by PersonalityId like its Personality, so builds of any of those branches refuse the file

	UPROPERTY()
	TArray<FLayoutSaveObject> Objects;

	UPROPERTY()
	TArray<FLayoutSaveModel> Models;

	UPROPERTY()
	FLayoutSaveFloorplan Floorplan;

	UPROPERTY()
	FLayoutSaveHeatmap Heatmap;
};

/**
 * Saves and loads layouts as JSON files, with copies of the imported models they use in <name>_Models next to the file.
 * Named layouts (the Save / Load dialog; a station's layout is the named layout of its name) are saved in
 * GetLayoutDirectory and looked for in GetLayoutSearchDirectories; a project folder's layout is a file in its own folder
 * (SaveToFile / LoadFromFile). Only handles files: the objects themselves are owned by ULayoutEditorSystem.
 */
class LAYOUTEDITOR_API FLayoutSaveLoad {
public:
	/**
	 * Folder named layouts are saved in: the team's folder in the editor (incl. PIE), so they're committed, and the
	 * user's folder in the game (.exe, -game), which can't write to its install folder.
	 */
	static FString GetLayoutDirectory();

	/**
	 * Tests only: GetLayoutDirectory returns Directory instead, until this is called again with an empty one. Keeps test
	 * layouts out of StationLayouts/, where every file is a station in the start menu and ships with the .exe.
	 */
	static void SetLayoutDirectoryOverride(const FString& Directory);

	/**
	 * The team's named layouts, tracked in git and staged with the .exe as loose files: <Project>/StationLayouts
	 * (RuntimeDependencies in LayoutEditor.Build.cs). Not in Content, where the editor would offer to import their models.
	 */
	static FString GetTeamLayoutDirectory();

	/** Named layouts saved in the game, per user: %LOCALAPPDATA%/CrowdCrush/StationLayouts */
	static FString GetUserLayoutDirectory();

	/** Where named layouts were kept until 2026-10-31: <Project>/Saved/Layouts. Still listed and loaded, never saved to. */
	static FString GetLegacyLayoutDirectory();

	/** Folders named layouts are looked for in, the first one with the file wins: GetLayoutDirectory, the team's, the legacy one */
	static TArray<FString> GetLayoutSearchDirectories();

	/** Full path a named layout is saved to: <GetLayoutDirectory>/<LayoutName>.json */
	static FString GetLayoutFilePath(const FString& LayoutName);

	/** Folder a named layout's imported models are saved to: <GetLayoutDirectory>/<LayoutName>_Models */
	static FString GetModelDirectory(const FString& LayoutName);

	/** Folder the imported models of the layout file at FilePath are copied to: the file's path without .json, plus _Models */
	static FString GetModelDirectoryForFile(const FString& FilePath);

	/** Folder the floorplan picture of the layout file at FilePath is copied to: the file's path without .json, plus _Reference */
	static FString GetReferenceDirectoryForFile(const FString& FilePath);

	/** How many earlier saves of each layout file are kept as backups */
	static constexpr int32 BackupsKeptPerFile = 5;

	/** Where every layout's backups are: Saved/LayoutBackups in the editor (git-ignored); beside the user's layouts in the game */
	static FString GetBackupDirectory();

	/**
	 * Where the layout file at FilePath is backed up: GetBackupDirectory()/Stations/<name>/ for a named layout,
	 * GetBackupDirectory()/Projects/<project folder's name>/ for a project's. Each save puts the file as it was in a folder
	 * of its own there, named by the local time ("2026-11-28 11h15m42s"): the file and its _Reference copied before
	 * writing, its old _Models moved in after, and From.txt with the file's full path. The last BackupsKeptPerFile of
	 * each file are kept. Each is a layout set like the original: copying it back restores it.
	 */
	static FString GetBackupDirectoryForFile(const FString& FilePath);

	/** The backups of the layout file at FilePath (each its copy of the file), newest first; not another file's of the same name */
	static TArray<FString> FindBackups(const FString& FilePath);

	/** Backs up the layout file at FilePath with its models and floorplan, as a save does (e.g. before deleting it). False if there's nothing to back up or any of it couldn't be copied. */
	static bool BackUpLayoutFile(const FString& FilePath);

	/**
	 * FilePath exists, or a save that stopped between deleting it and renaming its .tmp (FolderUtils::SaveTextReplacing)
	 * left only the .tmp, which is then put in its place. True if FilePath exists afterwards.
	 */
	static bool RecoverInterruptedSave(const FString& FilePath);

	/** The named layout's file in the first of Directories that has it, or empty if none has. */
	static FString FindLayoutFile(const FString& LayoutName, const TArray<FString>& Directories);
	static FString FindLayoutFile(const FString& LayoutName) { return FindLayoutFile(LayoutName, GetLayoutSearchDirectories()); }

	/** Names (without .json) of the layout files in any of Directories, sorted, each once. */
	static TArray<FString> FindSavedLayouts(const TArray<FString>& Directories);
	static TArray<FString> FindSavedLayouts() { return FindSavedLayouts(GetLayoutSearchDirectories()); }

	/**
	 * The name as it will be used for the file: spaces trimmed, characters not allowed in file names removed, and Windows'
	 * folder rules applied (no trailing dots; device names like CON get " layout" added).
	 */
	static FString CleanLayoutName(const FString& LayoutName);

	/**
	 * Writes every placed object to <LayoutName>.json, and copies the imported models they use to <LayoutName>_Models
	 * (replacing what was there). A model with no complete copy in the cache is copied from the layout's previous copy.
	 * Returns false if nothing was saved, and also if the file was saved but some models couldn't be copied with it.
	 * OutMessage describes the result for the UI.
	 */
	static bool Save(const ULayoutEditorSystem& Layout, const FString& LayoutName, FString& OutMessage);

	/**
	 * Replaces the placed objects with the ones in <LayoutName>.json, and moves the level's own objects to where the file
	 * has them (deleting the ones it doesn't have). Keeps the current layout if the file can't be read.
	 * Imported models are found in the palette by hash; ones that aren't there are imported from <LayoutName>_Models.
	 */
	static bool Load(ULayoutEditorSystem& Layout, const FString& LayoutName, FString& OutMessage);

	/**
	 * Save, to the layout file at FilePath (its folder is created if needed) and its _Models folder. Models with no
	 * complete cache copy are copied from PreviousFilePath's models: the file the layout was loaded from, if it isn't
	 * FilePath (a station's user copy saved for the first time). Empty: FilePath itself.
	 */
	static bool SaveToFile(const ULayoutEditorSystem& Layout, const FString& FilePath, FString& OutMessage, const FString& PreviousFilePath = FString());

	/** Load, from the layout file at FilePath and its _Models folder. */
	static bool LoadFromFile(ULayoutEditorSystem& Layout, const FString& FilePath, FString& OutMessage);

private:
	/** SetLayoutDirectoryOverride's folder, or empty */
	static FString LayoutDirectoryOverride;
};
