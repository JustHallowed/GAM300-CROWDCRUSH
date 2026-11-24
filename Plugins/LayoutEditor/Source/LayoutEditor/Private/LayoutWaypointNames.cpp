#include "LayoutWaypointNames.h"

#include "BaseWaypoint.h"
#include "Engine/World.h"
#include "LayoutEditorSystem.h"
#include "LayoutUndoRedoSystem.h"
#include "SpawnerWaypoint.h"

DEFINE_LOG_CATEGORY_STATIC(LogLayoutWaypointNames, Log, All);

namespace {
	// True if the spawner has a NAME step going to the waypoint of that class with that name
	bool HasStepTargeting(const ASpawnerWaypoint& Spawner, const UClass* WaypointClass, const FString& Name) {
		return Spawner.controllers.ContainsByPredicate([WaypointClass, &Name](const FControllerEntry& Step) {
			return Step.Mode == EControllerNameMode::NAME && Step.ActorClass.Get() == WaypointClass && Step.Name == Name;
		});
	}

	// The rename itself, after the checks: the point, then its spawners' steps if it took the name
	bool RenameAndRetarget(ABaseWaypoint& Point, const FString& NewName, TConstArrayView<ASpawnerWaypoint*> Spawners, FString* OutError) {
		const FString OldName = Point.GetWaypointName();
		if (!Point.SetWaypointName(NewName)) {
			if (OutError) {
				*OutError = TEXT("Name in use");	// Another point of its kind has it: nothing changed
			}
			return false;
		}
		LayoutWaypointNames::RetargetSteps(Spawners, Point.GetRegisteredClass(), OldName, NewName);
		return true;
	}

	// Empty: refused. Returns the trimmed name in OutName, and whether there's a rename to do (false also when it's the same)
	bool CheckNewName(const ABaseWaypoint& Point, const FString& NewName, FString& OutName, bool& bOutRefused, FString* OutError) {
		OutName = NewName.TrimStartAndEnd();
		bOutRefused = OutName.IsEmpty();
		if (bOutRefused) {
			if (OutError) {
				*OutError = TEXT("A point needs a name");
			}
			return false;
		}
		return !OutName.Equals(Point.GetWaypointName(), ESearchCase::CaseSensitive);
	}
}

namespace LayoutWaypointNames {
	bool RenameWaypoint(ABaseWaypoint& Point, const FString& NewName, FString* OutError) {
		FString Name;
		bool bRefused = false;
		if (!CheckNewName(Point, NewName, Name, bRefused, OutError)) {
			return !bRefused;
		}
		// The point and every spawner whose steps go to it by name change together, as one undo step
		UWorld* World = Point.GetWorld();
		const ULayoutEditorSystem* Layout = World ? World->GetSubsystem<ULayoutEditorSystem>() : nullptr;
		const TArray<ASpawnerWaypoint*> Spawners = Layout ? FindSpawnersTargeting(*Layout, Point.GetRegisteredClass(), Point.GetWaypointName()) : TArray<ASpawnerWaypoint*>();
		TArray<AActor*> Changed;
		Changed.Add(&Point);
		for (ASpawnerWaypoint* Spawner : Spawners) {
			Changed.AddUnique(Spawner);
		}
		bool bRenamed = false;
		auto Rename = [&]() { bRenamed = RenameAndRetarget(Point, Name, Spawners, OutError); };
		if (ULayoutUndoRedoSystem* UndoRedo = World ? World->GetSubsystem<ULayoutUndoRedoSystem>() : nullptr) {
			UndoRedo->RecordChange(Changed, Rename);	// Records nothing when it was refused: nothing changed
		} else {
			Rename();
		}
		return bRenamed;
	}

	bool RenameWaypointUnrecorded(const ULayoutEditorSystem& Layout, ABaseWaypoint& Point, const FString& NewName, FString* OutError) {
		FString Name;
		bool bRefused = false;
		if (!CheckNewName(Point, NewName, Name, bRefused, OutError)) {
			return !bRefused;
		}
		return RenameAndRetarget(Point, Name, FindSpawnersTargeting(Layout, Point.GetRegisteredClass(), Point.GetWaypointName()), OutError);
	}

	TArray<ASpawnerWaypoint*> FindSpawnersTargeting(const ULayoutEditorSystem& Layout, const UClass* WaypointClass, const FString& Name) {
		TArray<ASpawnerWaypoint*> Spawners;
		for (const FLayoutObject& Object : Layout.GetObjects()) {
			ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Object.Actor);
			if (IsValid(Spawner) && HasStepTargeting(*Spawner, WaypointClass, Name)) {
				Spawners.Add(Spawner);
			}
		}
		return Spawners;
	}

	int32 RetargetSteps(TConstArrayView<ASpawnerWaypoint*> Spawners, const TMap<TPair<const UClass*, FString>, FString>& NewNames) {
		int32 NumChanged = 0;
		for (ASpawnerWaypoint* Spawner : Spawners) {
			if (!Spawner) continue;
			for (FControllerEntry& Step : Spawner->controllers) {
				if (Step.Mode != EControllerNameMode::NAME) {
					continue;	// SET steps pick from a set of waypoints, not one by name
				}
				const FString* NewName = NewNames.Find({ Step.ActorClass.Get(), Step.Name });
				if (NewName && !Step.Name.Equals(*NewName, ESearchCase::CaseSensitive)) {
					Step.Name = *NewName;
					++NumChanged;
				}
			}
		}
		return NumChanged;
	}

	int32 RetargetSteps(TConstArrayView<ASpawnerWaypoint*> Spawners, const UClass* WaypointClass, const FString& OldName, const FString& NewName) {
		TMap<TPair<const UClass*, FString>, FString> NewNames;
		NewNames.Add({ WaypointClass, OldName }, NewName);
		return RetargetSteps(Spawners, NewNames);
	}

	void ApplyWaypointNames(TConstArrayView<TPair<ABaseWaypoint*, FString>> Names) {
		// First try: names nobody holds, or a waypoint of the list holds and gives up further on
		TArray<const TPair<ABaseWaypoint*, FString>*> Retries;
		for (const TPair<ABaseWaypoint*, FString>& WantedName : Names) {
			ABaseWaypoint* Waypoint = WantedName.Key;
			if (!Waypoint || WantedName.Value.IsEmpty() || WantedName.Value.Equals(Waypoint->GetWaypointName(), ESearchCase::CaseSensitive)) {
				continue;
			}
			if (!Waypoint->SetWaypointName(WantedName.Value)) {
				Retries.Add(&WantedName);
			}
		}
		// Every other one has its name now, so these are free, unless the waypoints swapped names among themselves
		TArray<const TPair<ABaseWaypoint*, FString>*> StillTaken;
		for (const TPair<ABaseWaypoint*, FString>* Retry : Retries) {
			if (!Retry->Key->SetWaypointName(Retry->Value)) {
				StillTaken.Add(Retry);
			}
		}
		// Those first move out of each other's way to a free name, then take theirs
		TArray<FString> NamesBefore;
		for (const TPair<ABaseWaypoint*, FString>* Retry : StillTaken) {
			NamesBefore.Add(Retry->Key->GetWaypointName());
			FString FreeName = NamesBefore.Last();
			do {
				FreeName += TEXT("~");
			} while (!Retry->Key->SetWaypointName(FreeName) && FreeName.Len() < 1024);
		}
		for (int32 Index = 0; Index < StillTaken.Num(); ++Index) {
			ABaseWaypoint* Waypoint = StillTaken[Index]->Key;
			if (Waypoint->SetWaypointName(StillTaken[Index]->Value)) {
				continue;
			}
			// Held by a waypoint not in the list: back to the name it had, not the made-up one
			Waypoint->SetWaypointName(NamesBefore[Index]);
			UE_LOG(LogLayoutWaypointNames, Warning, TEXT("%s couldn't get the name '%s' (another waypoint has it); it is called '%s'"),
				*Waypoint->GetName(), *StillTaken[Index]->Value, *Waypoint->GetWaypointName());
		}
	}
}
