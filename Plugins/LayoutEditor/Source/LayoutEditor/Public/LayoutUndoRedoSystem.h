#pragma once
#include "CoreMinimal.h"
#include "LayoutObjectState.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "LayoutUndoRedoSystem.generated.h"

class ULayoutEditorSystem;

// What Undo / Redo did, for the UI
struct FLayoutUndoResult {
	// False if there was nothing to undo or redo
	bool bApplied = false;

	// The objects it changed or brought back, so the UI can select them
	TArray<AActor*> Changed;
};

// Undo and redo (Ctrl+Z / Ctrl+Y) for the layout editor. It finds out about changes in four ways:
// - Placing: call RecordPlaced after placing
// - Deleting: call RecordDeleting before deleting
// - Moving and editing: Update watches only the selected objects, every frame, and saves a step when an edit is finished
// - Changing objects that may not be selected (e.g. the layout agent): do it inside RecordChange
// IMPORTANT : Anything else that changes objects must call one of these, or it can't be undone.
// Loading a layout or removing a model clears the history. A deleted level object (e.g. the floor) can't come back.
UCLASS()
class LAYOUTEDITOR_API ULayoutUndoRedoSystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	// Call every frame. Selection: the selected objects. bUserEditing: a drag or typing is in progress, so wait
	void Update(const TArray<TWeakObjectPtr<AActor>>& Selection, bool bUserEditing);

	// Call after placing an object: undo will delete it
	void RecordPlaced(AActor* Actor);

	// Call after placing several objects at once (e.g. a paste): one undo deletes them all
	void RecordPlaced(TConstArrayView<AActor*> Actors);

	// Call before deleting objects: undo will bring them back, all in one step. Level objects are skipped
	void RecordDeleting(TConstArrayView<AActor*> Actors);

	// Between these two, RecordPlaced and RecordDeleting add to one step instead of making one each. For a replace:
	// deleting the old objects and placing the new ones is then one Ctrl+Z (generated walls, USiteImportSubsystem).
	// An edit not recorded yet stays a step of its own, before the group. Not nested
	void BeginStepGroup();
	void EndStepGroup();

	// The object's id, given a new one the first time. The actor undo or redo makes again in its place gets the same id,
	// so a list of ids keeps finding objects that a list of actors would lose. Ids aren't reused. Replay seeks and replay
	// files re-make objects with new ids: a mark that must survive them goes in FLayoutObjectState (as bFromFloorplan)
	int32 GetObjectId(AActor& Actor) { return GetOrAssignId(Actor); }

	// The object with this id now (the re-made actor after an undo or redo), or null if it doesn't exist (undone or
	// deleted). ClearHistory keeps the ids of objects that are still there
	AActor* FindObjectById(int32 Id) const;

	// Changes objects some other way than through the selection (e.g. the layout agent): Change runs between a "before"
	// and an "after" photo of Actors, and one undo puts all of them back
	void RecordChange(TConstArrayView<AActor*> Actors, TFunctionRef<void()> Change);

	// For a change that isn't undoable but alters the selected objects (deleting a personality re-points its spawners):
	// RecordPendingChanges before it keeps an edit still settling as its own step, ForgetPendingChanges after it takes
	// the objects as they are now as their "before"
	void RecordPendingChanges() { RecordChangesMade(); }
	void ForgetPendingChanges() { ClearChangesMade(); }

	// Is there something to undo / redo
	bool CanUndo() const { return !UndoSteps.IsEmpty() || bPendingChange; }
	bool CanRedo() const { return !bPendingChange && !RedoSteps.IsEmpty(); }

	// Number of steps that can be undone / redone (used by the tests)
	int32 GetUndoStepCount() const { return UndoSteps.Num(); }
	int32 GetRedoStepCount() const { return RedoSteps.Num(); }

	// Undo the last step. Take the gizmo off first: the objects it is on may be deleted
	FLayoutUndoResult Undo() { return ApplyStep(true); }

	// Redo the last undone step. A new change clears what can be redone
	FLayoutUndoResult Redo() { return ApplyStep(false); }

	// Forget every step (after loading a layout or removing a model). Objects still there keep their ids
	void ClearHistory();

	// Has the layout changed since it was last saved or loaded (FLayoutSaveLoad calls MarkSaved). Every recorded step,
	// undo and redo counts, so undoing back to the saved layout still counts as a change. An edit still settling counts too.
	// A replay seek that changed objects counts too, even one back to Live with the layout as saved (asking once too often
	// is the safe side)
	bool HasUnsavedChanges() const { return EditRevision != SavedRevision || bPendingChange; }

	// The layout was just saved or loaded: records an edit still settling first, so it is part of what was saved
	void MarkSaved();

	// Something saved with the layout changed without an undo step (heatmap or floorplan settings, a replay seek)
	void MarkChanged() { ++EditRevision; }

	// Most steps kept; older ones are dropped
	static constexpr int32 MaxSteps = 100;

	// Frames the objects must stay still after an edit before it is saved as a step
	static constexpr int32 SettleFrames = 5;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

private:
	// A selected object being watched
	struct FWatchedObject {
		TWeakObjectPtr<AActor> Actor;
		int32 TypeIndex = INDEX_NONE;
		FLayoutObjectState AtLastStep;	//The "before" photo: how it was at its last step, or when it was selected
		FLayoutObjectState LastSeen;	//How it was last frame, to tell if it is still moving
	};

	// One object's before and after. No Before: it was placed. No After: it was deleted
	struct FObjectChange {
		int32 Id = INDEX_NONE;	//Which object (see GetOrAssignId)
		int32 TypeIndex = INDEX_NONE;	//What to make if it has to be made again
		TOptional<FLayoutObjectState> Before;
		TOptional<FLayoutObjectState> After;
	};

	// What one Ctrl+Z undoes: one change for a drag, many for Delete all
	struct FUndoStep {
		TArray<FObjectChange> Changes;
	};

	ULayoutEditorSystem* GetLayout() const;

	// The object's id, given a new one the first time.
	// Ids, not actors: undoing a delete makes a new actor, which gets the old id so older steps still find it.
	int32 GetOrAssignId(AActor& Actor);

	// Start watching the selected objects
	void StartWatching(const TArray<TWeakObjectPtr<AActor>>& Selection);

	// Take a new "before" photo of each selected object and clear the change waiting to be saved
	void ClearChangesMade();

	// Save what the selected objects changed as a step (if anything), then ClearChangesMade
	void RecordChangesMade();

	// Add a step and clear what can be redone
	void PushStep(TArray<FObjectChange>&& Changes);

	// Apply the last undo step (Before) or redo step (After) and move it to the other list.
	// A step that can't be applied any more is dropped, and the one before it is tried.
	FLayoutUndoResult ApplyStep(bool bUndo);

	// Apply one change. Returns the object it changed or made again. Sets bApplied to true if it did anything
	AActor* ApplyChange(ULayoutEditorSystem& Layout, const FObjectChange& Change, bool bUndo, bool& bApplied);

	void HandleObjectTypeRemoved(int32 TypeIndex);

	// The selection from last frame, and the selected objects being watched
	TArray<TWeakObjectPtr<AActor>> WatchedSelection;
	TArray<FWatchedObject> Watched;

	// Object <-> id, both ways. ClearHistory drops only the entries of objects that are gone
	TMap<TObjectKey<AActor>, int32> IdOfActor;
	TMap<int32, TWeakObjectPtr<AActor>> ActorOfId;
	int32 NextId = 0;

	// Something changed and isn't saved as a step yet
	bool bPendingChange = false;

	// Frames in a row nothing has changed
	int32 StableFrames = 0;

	TArray<FUndoStep> UndoSteps;
	TArray<FUndoStep> RedoSteps;

	// Bumped by every change (MarkChanged); SavedRevision is its value at the last save or load
	uint64 EditRevision = 0;
	uint64 SavedRevision = 0;

	// Between BeginStepGroup and EndStepGroup: the changes PushStep collects into the group's one step
	bool bGroupingSteps = false;
	TArray<FObjectChange> GroupChanges;
};
