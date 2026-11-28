#include "LayoutUndoRedoSystem.h"

#include "Engine/World.h"
#include "LayoutEditorSystem.h"

bool ULayoutUndoRedoSystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void ULayoutUndoRedoSystem::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);
	if (ULayoutEditorSystem* Layout = Collection.InitializeDependency<ULayoutEditorSystem>()) {
		Layout->OnObjectTypeRemoved.AddUObject(this, &ULayoutUndoRedoSystem::HandleObjectTypeRemoved);
	}
}

void ULayoutUndoRedoSystem::Deinitialize() {
	if (ULayoutEditorSystem* Layout = GetLayout()) {
		Layout->OnObjectTypeRemoved.RemoveAll(this);
	}
	Super::Deinitialize();
}

ULayoutEditorSystem* ULayoutUndoRedoSystem::GetLayout() const {
	const UWorld* World = GetWorld();
	return World ? World->GetSubsystem<ULayoutEditorSystem>() : nullptr;
}

void ULayoutUndoRedoSystem::HandleObjectTypeRemoved(int32 TypeIndex) {
	// Steps that re-create objects of the type can't be done any more, and the slot may be reused by another model.
	// Fired before the type's objects are destroyed; the next Update watches the selection as it is after that.
	ClearHistory();
	// Its objects are about to be deleted: the layout no longer matches the file
	MarkChanged();
}

void ULayoutUndoRedoSystem::ClearHistory() {
	UndoSteps.Reset();
	RedoSteps.Reset();
	// Objects still there keep their ids, so lists of ids still find them after e.g. removing a model. Ids aren't reused
	// (NextId isn't reset), so a kept one can't name another object
	for (auto It = ActorOfId.CreateIterator(); It; ++It) {
		if (!It.Value().IsValid()) {
			It.RemoveCurrent();
		}
	}
	IdOfActor.Reset();
	for (const TPair<int32, TWeakObjectPtr<AActor>>& Entry : ActorOfId) {
		IdOfActor.Add(Entry.Value.Get(), Entry.Key);
	}
	GroupChanges.Reset();
	// The next Update watches the selection again, from how it is then
	WatchedSelection.Reset();
	Watched.Reset();
	ClearChangesMade();
}

void ULayoutUndoRedoSystem::Update(const TArray<TWeakObjectPtr<AActor>>& Selection, bool bUserEditing) {
	// A new selection (also while editing: a click selects): what the old one changed is recorded, even if it hasn't
	// settled, then the new one is watched
	if (Selection != WatchedSelection) {
		RecordChangesMade();
		StartWatching(Selection);
	}

	// Mid-drag or mid-typing: wait for the end, so the whole edit is one step
	if (bUserEditing) {
		StableFrames = 0;
		return;
	}

	bool bChanged = false;
	for (FWatchedObject& Object : Watched) {
		if (const AActor* Actor = Object.Actor.Get()) {
			bChanged |= Object.LastSeen.Refresh(*Actor);
		}
	}

	// The gizmo moves the object a frame or two before the UI sees the mouse button, and multi-selections follow one
	// frame later: record once nothing has changed for a few frames
	if (bChanged) {
		bPendingChange = true;
		StableFrames = 0;
	} else if (bPendingChange && ++StableFrames >= SettleFrames) {
		RecordChangesMade();
	}
}

void ULayoutUndoRedoSystem::RecordPlaced(AActor* Actor) {
	RecordPlaced(MakeArrayView(&Actor, 1));
}

void ULayoutUndoRedoSystem::RecordPlaced(TConstArrayView<AActor*> Actors) {
	const ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout) {
		return;
	}

	// An edit not recorded yet is a step of its own, before this one
	RecordChangesMade();

	const TMap<const AActor*, int32> TypeOfActor = Layout->MapActorsToTypes();
	TArray<FObjectChange> Changes;
	for (AActor* Actor : Actors) {
		const int32* TypeIndex = Actor ? TypeOfActor.Find(Actor) : nullptr;
		if (!TypeIndex) {
			continue;	// Not a layout object
		}
		FLayoutObjectState State;
		State.Refresh(*Actor);
		Changes.Add({ GetOrAssignId(*Actor), *TypeIndex, {}, MoveTemp(State) });
	}
	if (!Changes.IsEmpty()) {
		PushStep(MoveTemp(Changes));
	}
}

void ULayoutUndoRedoSystem::RecordDeleting(TConstArrayView<AActor*> Actors) {
	const ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout) {
		return;
	}

	// A move just before deleting is undone on its own, after the delete
	RecordChangesMade();

	const TMap<const AActor*, int32> TypeOfActor = Layout->MapActorsToTypes();
	TArray<FObjectChange> Changes;
	for (AActor* Actor : Actors) {
		const int32* TypeIndex = Actor ? TypeOfActor.Find(Actor) : nullptr;
		// Level objects are left out: undo can't make them again (they were the level's own actors)
		if (!TypeIndex || !Layout->IsPlaceableType(*TypeIndex)) {
			continue;
		}
		FLayoutObjectState State;
		State.Refresh(*Actor);
		Changes.Add({ GetOrAssignId(*Actor), *TypeIndex, MoveTemp(State), {} });
	}
	if (!Changes.IsEmpty()) {
		PushStep(MoveTemp(Changes));
	} else if (!Actors.IsEmpty()) {
		RedoSteps.Reset();	// Only level objects: not a step, but still a change that replaces what was undone
		MarkChanged();
	}
}

void ULayoutUndoRedoSystem::RecordChange(TConstArrayView<AActor*> Actors, TFunctionRef<void()> Change) {
	const ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout) {
		Change();
		return;
	}

	// An edit of the selection not recorded yet is a step of its own, before this one
	RecordChangesMade();

	const TMap<const AActor*, int32> TypeOfActor = Layout->MapActorsToTypes();
	TArray<FObjectChange> Changes;
	for (AActor* Actor : Actors) {
		if (const int32* TypeIndex = Actor ? TypeOfActor.Find(Actor) : nullptr) {
			FLayoutObjectState Before;
			Before.Refresh(*Actor);
			Changes.Add({ GetOrAssignId(*Actor), *TypeIndex, MoveTemp(Before), {} });
		}
	}

	Change();

	for (int32 Index = Changes.Num() - 1; Index >= 0; --Index) {
		const TWeakObjectPtr<AActor>* Found = ActorOfId.Find(Changes[Index].Id);
		const AActor* Actor = Found ? Found->Get() : nullptr;
		FLayoutObjectState After;
		if (Actor) {
			After.Refresh(*Actor);
		}
		// Gone (Change isn't meant to delete: that's RecordDeleting) or not changed
		if (!Actor || After == *Changes[Index].Before) {
			Changes.RemoveAt(Index);
		} else {
			Changes[Index].After = MoveTemp(After);
		}
	}
	if (!Changes.IsEmpty()) {
		PushStep(MoveTemp(Changes));
	}
	// The selected objects' new "before": what Change did is in the step above, not an edit of the selection
	ClearChangesMade();
}

int32 ULayoutUndoRedoSystem::GetOrAssignId(AActor& Actor) {
	if (const int32* Id = IdOfActor.Find(&Actor)) {
		return *Id;
	}
	const int32 Id = NextId++;
	IdOfActor.Add(&Actor, Id);
	ActorOfId.Add(Id, &Actor);
	return Id;
}

void ULayoutUndoRedoSystem::StartWatching(const TArray<TWeakObjectPtr<AActor>>& Selection) {
	WatchedSelection = Selection;
	Watched.Reset();

	const ULayoutEditorSystem* Layout = GetLayout();
	if (Layout && !Selection.IsEmpty()) {
		const TMap<const AActor*, int32> TypeOfActor = Layout->MapActorsToTypes();
		for (const TWeakObjectPtr<AActor>& Selected : Selection) {
			AActor* Actor = Selected.Get();
			if (const int32* TypeIndex = Actor ? TypeOfActor.Find(Actor) : nullptr) {
				Watched.Add({ Actor, *TypeIndex });
			}
		}
	}
	ClearChangesMade();
}

//Called after RecordChangesMade (and undo / redo and when selection changes) is done, 
//ClearChangesMade is called to update the "before" state of the objects to how they are now, and wait for the next change
void ULayoutUndoRedoSystem::ClearChangesMade() {
	// New "before" photos of the selected objects
	for (FWatchedObject& Object : Watched) {
		if (const AActor* Actor = Object.Actor.Get()) {
			Object.LastSeen.Refresh(*Actor);
			Object.AtLastStep = Object.LastSeen;
		}
	}
	// And nothing waiting to be recorded
	bPendingChange = false;
	StableFrames = 0;
}

void ULayoutUndoRedoSystem::RecordChangesMade() {
	TArray<FObjectChange> Changes;
	for (FWatchedObject& Object : Watched) {
		AActor* Actor = Object.Actor.Get();
		if (!Actor) {
			continue;	// Deleted: RecordDeleting made that step
		}
		Object.LastSeen.Refresh(*Actor);
		if (Object.AtLastStep != Object.LastSeen) {
			Changes.Add({ GetOrAssignId(*Actor), Object.TypeIndex, Object.AtLastStep, Object.LastSeen });
		}
	}
	// None if it was moved and moved back
	if (!Changes.IsEmpty()) {
		PushStep(MoveTemp(Changes));
	}
	// After changed is saved, update each object "before" VS to how it is now, then wait for new next changes
	ClearChangesMade();
}

void ULayoutUndoRedoSystem::BeginStepGroup() {
	// An edit still settling is undone on its own, after the group
	RecordChangesMade();
	bGroupingSteps = true;
	GroupChanges.Reset();
}

void ULayoutUndoRedoSystem::EndStepGroup() {
	if (!bGroupingSteps) {
		return;
	}
	bGroupingSteps = false;
	if (!GroupChanges.IsEmpty()) {
		PushStep(MoveTemp(GroupChanges));
	}
	GroupChanges.Reset();
}

AActor* ULayoutUndoRedoSystem::FindObjectById(int32 Id) const {
	const TWeakObjectPtr<AActor>* Found = ActorOfId.Find(Id);
	return Found ? Found->Get() : nullptr;
}

void ULayoutUndoRedoSystem::MarkSaved() {
	RecordChangesMade();
	SavedRevision = EditRevision;
}

void ULayoutUndoRedoSystem::PushStep(TArray<FObjectChange>&& Changes) {
	MarkChanged();
	if (bGroupingSteps) {
		// One step at EndStepGroup; what was undone can't be redone from now on, as for any new change
		GroupChanges.Append(MoveTemp(Changes));
		RedoSteps.Reset();
		return;
	}
	UndoSteps.AddDefaulted_GetRef().Changes = MoveTemp(Changes);
	if (UndoSteps.Num() > MaxSteps) {
		UndoSteps.RemoveAt(0);
	}
	// A new change replaces what was undone
	RedoSteps.Reset();
}

FLayoutUndoResult ULayoutUndoRedoSystem::ApplyStep(bool bUndo) {
	FLayoutUndoResult Result;
	ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout) {
		return Result;
	}

	// A change made in the last few frames isn't a step yet: record it now, so Undo takes back what the user just did
	// (and a new change clears Redo)
	RecordChangesMade();
	TArray<FUndoStep>& From = bUndo ? UndoSteps : RedoSteps;
	TArray<FUndoStep>& To = bUndo ? RedoSteps : UndoSteps;

	// Normally the last (newest) step is applied. One that can't be any more (e.g. it moved a level object that was deleted
	// since) would make Ctrl+Z seem to do nothing: it is dropped and the one before it is tried
	TArray<TWeakObjectPtr<AActor>> Changed;
	while (!Result.bApplied && !From.IsEmpty()) {
		FUndoStep Step = From.Pop();
		// Deletes first, then the rest in order: a waypoint or spawner made again takes back its name only once the one
		// holding it is gone (undoing a floorplan Generate re-makes the old ones while the new ones of those names exist)
		for (const bool bDeletes : { true, false }) {
			for (const FObjectChange& Change : Step.Changes) {
				if ((bUndo ? Change.Before : Change.After).IsSet() == bDeletes) {
					continue;
				}
				if (AActor* ChangedActor = ApplyChange(*Layout, Change, bUndo, Result.bApplied)) {
					Changed.Add(ChangedActor);
				}
			}
		}
		if (Result.bApplied) {
			To.Push(MoveTemp(Step));
			MarkChanged();
		}
	}

	// What undo just did isn't an edit to record
	ClearChangesMade();
	for (const TWeakObjectPtr<AActor>& Actor : Changed) {
		if (Actor.IsValid()) {
			Result.Changed.Add(Actor.Get());
		}
	}
	return Result;
}

AActor* ULayoutUndoRedoSystem::ApplyChange(ULayoutEditorSystem& Layout, const FObjectChange& Change, bool bUndo, bool& bApplied) {
	const TOptional<FLayoutObjectState>& Target = bUndo ? Change.Before : Change.After;
	const TWeakObjectPtr<AActor>* Found = ActorOfId.Find(Change.Id);
	AActor* Actor = Found ? Found->Get() : nullptr;

	if (!Target.IsSet()) {
		// It didn't exist on that side: delete it
		if (Actor) {
			bApplied |= Layout.DeleteObject(Actor);
		}
		return nullptr;
	}
	if (Actor) {
		Target->ApplyTo(*Actor);
		bApplied = true;
		return Actor;
	}
	if (!Layout.IsPlaceableType(Change.TypeIndex)) {
		return nullptr;	// A deleted level object: it was the level's own actor, it can't be made again
	}

	// Deleted: make it again
	AActor* NewActor = Layout.SpawnObjectAt(Change.TypeIndex, Target->Transform, [&Target](AActor& SpawnedActor) {
		Target->ApplyBeforeBeginPlay(SpawnedActor);
	});
	if (!NewActor) {
		return nullptr;
	}
	Target->ApplyTo(*NewActor);
	// The same id as before, so older steps that change this object find the new actor
	IdOfActor.Add(NewActor, Change.Id);
	ActorOfId.Add(Change.Id, NewActor);
	bApplied = true;
	return NewActor;
}
