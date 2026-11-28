#include "LayoutClipboard.h"

#include "BaseWaypoint.h"
#include "Engine/World.h"
#include "LayoutEditorSystem.h"
#include "LayoutUndoRedoSystem.h"
#include "LayoutWaypointNames.h"
#include "WaypointHandlerSubsystem.h"

const FVector ULayoutClipboard::PasteOffset(100.0, 100.0, 0.0);

bool ULayoutClipboard::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void ULayoutClipboard::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);
	ULayoutEditorSystem* Layout = Collection.InitializeDependency<ULayoutEditorSystem>();
	if (Layout) {
		Layout->OnObjectTypeRemoved.AddUObject(this, &ULayoutClipboard::HandleObjectTypeRemoved);
	}
}

void ULayoutClipboard::Deinitialize() {
	ULayoutEditorSystem* Layout = GetLayout();
	if (Layout) {
		Layout->OnObjectTypeRemoved.RemoveAll(this);
	}
	Super::Deinitialize();
}

ULayoutEditorSystem* ULayoutClipboard::GetLayout() const {
	const UWorld* World = GetWorld();
	return World ? World->GetSubsystem<ULayoutEditorSystem>() : nullptr;
}

void ULayoutClipboard::HandleObjectTypeRemoved(int32 TypeIndex) {
	//Remove copies of the removed model, so they aren't pasted as a different model later
	Copied.RemoveAll([TypeIndex](const FCopiedObject& Object) { //TypeIndex: e.g. 0 for Wall, 1 for Pillar, 2 for Barrier....
		return Object.TypeIndex == TypeIndex;
	});
}

// Copies the selected objects. Returns how many were copied (0 if none could be)
int32 ULayoutClipboard::Copy(TConstArrayView<AActor*> Actors) {
	const ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout) return 0;

	// Table of every layout object and its type, built once so each lookup below is fast
	const TMap<const AActor*, int32> TypeOfActor = Layout->MapActorsToTypes();

	TArray<FCopiedObject> NewCopy;
	for (AActor* Actor : Actors) {
		const int32* TypeIndex = Actor ? TypeOfActor.Find(Actor) : nullptr;	// Find what type the object is
		if (!TypeIndex) continue;	// Not a layout object skip
		if (!Layout->IsPlaceableType(*TypeIndex)) continue;	//Level object: cannot be placed, so cannot be copied

		// Save its type and a photo of its settings
		FCopiedObject& Object = NewCopy.AddDefaulted_GetRef();
		Object.TypeIndex = *TypeIndex;
		Object.State.Refresh(*Actor);
		Object.State.bFromFloorplan = false;	// A paste is hand-placed: the next Generate leaves it alone
	}

	// Replace the clipboard only if something was copied; otherwise keep the last copy
	const int32 NumCopied = NewCopy.Num();
	if (NumCopied > 0) {
		Copied = MoveTemp(NewCopy);
		PasteCount = 0;	// The next paste starts 1 offset away again
	}
	return NumCopied;
}

// Places a copy of everything copied, as one undo step. Returns the new objects
TArray<AActor*> ULayoutClipboard::Paste() {
	TArray<AActor*> Pasted;
	ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout || Copied.IsEmpty()) return Pasted;	// Nothing to paste

	++PasteCount;	//Each paste goes one offset further than the last (e.g. 1m, 2m, 3m, ... away)
	const FVector Offset = PasteOffset * PasteCount;
	const UWaypointHandlerSubsystem* Waypoints = GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>();

	// Old waypoint name -> its copy's new name, used below to point spawner steps at the copies
	TMap<TPair<const UClass*, FString>, FString> NameOfCopy;
	TArray<ASpawnerWaypoint*> PastedSpawners;

	for (const FCopiedObject& Object : Copied) {
		// The copied photo, moved by the offset
		FLayoutObjectState State = Object.State;
		State.Transform.AddToTranslation(Offset);

		// Spawn a new object of the same type. This lambda is called before BeginPlay starts
		AActor* Actor = Layout->SpawnObjectAt(Object.TypeIndex, State.Transform, [&State, Waypoints](AActor& Spawned) {
			State.ApplyBeforeBeginPlay(Spawned);	// Give it the copied name, sets, spawner and lane zone settings

			// The original usually still has this name: clear it so the copy gets its own <Class>_<n> name. Also when it is
			// only the original's old name (an alias, which GetWaypointByName finds): agents walking there by it would be
			// sent to the copy. Cleared in State too, so ApplyTo below doesn't rename the copy back to it
			ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&Spawned);
			const bool bNameTaken = Waypoint && Waypoints && Waypoints->GetWaypointByName(Waypoint->GetRegisteredClass(), Waypoint->WaypointName);
			if (bNameTaken) {
				Waypoint->WaypointName.Reset();
				State.WaypointName.Reset();
			}
		});
		if (!Actor) continue; // The type was removed from the layout, so it cannot be placed

		// Settings that can only be set after it has started (e.g. a gate's plane size)
		State.ApplyTo(*Actor);
		Pasted.Add(Actor);

		// If the pasted object is a waypoint, and it had a name, remember its copy's name for later use
		const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Actor);
		const FString& CopiedName = Object.State.WaypointName;
		if (Waypoint && !CopiedName.IsEmpty()) {
			NameOfCopy.Add({ Waypoint->GetRegisteredClass(), CopiedName }, Waypoint->GetWaypointName());
		}

		// Remember the spawners, to fix their steps after everything is placed
		ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Actor);
		if (Spawner) {
			PastedSpawners.Add(Spawner);
		}
	}

	// Pasted spawners walk to the copies of waypoints copied with them (other steps keep their target).
	LayoutWaypointNames::RetargetSteps(PastedSpawners, NameOfCopy);

	// One undo removes the whole paste. Recorded last, so redo brings back the fixed steps
	ULayoutUndoRedoSystem* UndoRedo = GetWorld()->GetSubsystem<ULayoutUndoRedoSystem>();
	if (UndoRedo) {
		UndoRedo->RecordPlaced(Pasted);
	}
	return Pasted;
}

// Copy + Paste through the clipboard, then the earlier copy (and how far its pastes have gone) is put back
TArray<AActor*> ULayoutClipboard::Duplicate(TConstArrayView<AActor*> Actors) {
	TArray<FCopiedObject> KeptCopy = Copied;
	const int32 KeptPasteCount = PasteCount;
	if (Copy(Actors) == 0) {
		return {};	// Only level objects: Copy left the clipboard as it was
	}
	TArray<AActor*> Duplicates = Paste();
	Copied = MoveTemp(KeptCopy);
	PasteCount = KeptPasteCount;
	return Duplicates;
}
