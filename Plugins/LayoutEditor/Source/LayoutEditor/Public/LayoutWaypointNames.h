#pragma once

#include "CoreMinimal.h"

class ABaseWaypoint;
class ASpawnerWaypoint;
class ULayoutEditorSystem;

// Waypoint names in the layout editor, shared by the Name box (UImGuiSystem), the layout agent (LayoutAgent plugin), paste
// (ULayoutClipboard), layout loading and replay seeks (FLayoutReplayTrack), so all rename the same way
namespace LayoutWaypointNames {
	/**
	 * Renames the point (trimmed) and points the NAME steps of every spawner going to it by its old name at the new one, as
	 * one undo step over the point and those spawners. Returns false, changing nothing and recording no step, with the reason
	 * in OutError: "A point needs a name" (empty) or "Name in use" (another point of its class holds it). The same name:
	 * true, nothing done. A name that is only another point's old name (an alias, UWaypointHandlerSubsystem::RenameWaypoint)
	 * may be taken: it was chosen, so steps naming it, agents walking by it included, go to this point from now on.
	 */
	LAYOUTEDITOR_API bool RenameWaypoint(ABaseWaypoint& Point, const FString& NewName, FString* OutError = nullptr);

	// RenameWaypoint without recording an undo step, for a caller recording one step over several changes (the layout
	// agent's batch): its RecordChange must cover the point and FindSpawnersTargeting(its class, its name now)
	LAYOUTEDITOR_API bool RenameWaypointUnrecorded(const ULayoutEditorSystem& Layout, ABaseWaypoint& Point, const FString& NewName, FString* OutError = nullptr);

	// The layout's spawners (placed and the level's) with a NAME step going to that waypoint: the ones a rename changes
	LAYOUTEDITOR_API TArray<ASpawnerWaypoint*> FindSpawnersTargeting(const ULayoutEditorSystem& Layout, const UClass* WaypointClass, const FString& Name);

	// Points the spawners' NAME steps at other waypoints: (waypoint class, old name) -> new name (a rename, or paste aiming
	// pasted spawners at the copies of waypoints pasted with them). SET steps are left alone. Returns how many steps changed
	LAYOUTEDITOR_API int32 RetargetSteps(TConstArrayView<ASpawnerWaypoint*> Spawners, const TMap<TPair<const UClass*, FString>, FString>& NewNames);
	LAYOUTEDITOR_API int32 RetargetSteps(TConstArrayView<ASpawnerWaypoint*> Spawners, const UClass* WaypointClass, const FString& OldName, const FString& NewName);

	/**
	 * Gives several started waypoints their names (a layout load, a replay seek), whatever order they come in: names one of
	 * them still holds are tried again once the others have theirs, and waypoints that swap names among themselves first
	 * move out of each other's way to a free name. Spawner steps are not changed (the names are the ones they were saved
	 * with). An empty name is skipped. A name that stays taken (by a waypoint not in the list) leaves that waypoint with
	 * the name it had, with a warning in the log.
	 */
	LAYOUTEDITOR_API void ApplyWaypointNames(TConstArrayView<TPair<ABaseWaypoint*, FString>> Names);
}
