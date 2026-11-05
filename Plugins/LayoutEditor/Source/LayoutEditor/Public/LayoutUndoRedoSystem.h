#pragma once
#include "CoreMinimal.h"
#include "SpawnerWaypoint.h"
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

// Undo and redo (Ctrl+Z / Ctrl+Y) for the layout editor. It finds out about changes in three ways:
// - Placing: call RecordPlaced after placing
// - Deleting: call RecordDeleting before deleting
// - Moving and editing: Update watches only the selected objects, every frame, and saves a step when an edit is finished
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

	// Call before deleting objects: undo will bring them back, all in one step. Level objects are skipped
	void RecordDeleting(TConstArrayView<AActor*> Actors);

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

	// Forget every step (after loading a layout or removing a model)
	void ClearHistory();

	// Most steps kept; older ones are dropped
	static constexpr int32 MaxSteps = 100;

	// Frames the objects must stay still after an edit before it is saved as a step
	static constexpr int32 SettleFrames = 5;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

private:
	// A "photo" of one object: its transform and the settings the editor can change.
	// A new setting the panel can edit must be added here (and to save/load), or it can't be undone.
	struct FObjectState {
		FTransform Transform;
		FString WaypointName;	//Waypoints and spawners: the name steps find them by
		FVector2D PlaneSize = FVector2D::ZeroVector;	//Throughput gates

		// Spawners
		int32 BatchCount = 0;
		float SpawnDelay = 0.f;
		float SpawnLength = 0.f;
		float SpawnWidth = 0.f;
		FSoftObjectPath Personality;	//By path: the profile may be unloaded while no spawner uses it
		TArray<FControllerEntry> Steps;

		// Read the object into this photo. Returns true if anything changed
		bool Refresh(const AActor& Actor);

		// Put this photo back onto the object (not the name: only a new object can take it)
		void ApplyTo(AActor& Actor) const;

		// For an object undo makes again, before it starts: its name and spawner settings
		void ApplyBeforeBeginPlay(AActor& Actor) const;

		void ApplySpawnerSettings(ASpawnerWaypoint& Spawner) const;

		// Same photo (tiny rounding differences ignored)
		bool operator==(const FObjectState& Other) const;
	};

	// A selected object being watched
	struct FWatchedObject {
		TWeakObjectPtr<AActor> Actor;
		int32 TypeIndex = INDEX_NONE;
		FObjectState AtLastStep;	//The "before" photo: how it was at its last step, or when it was selected
		FObjectState LastSeen;	//How it was last frame, to tell if it is still moving
	};

	// One object's before and after. No Before: it was placed. No After: it was deleted
	struct FObjectChange {
		int32 Id = INDEX_NONE;	//Which object (see GetOrAssignId)
		int32 TypeIndex = INDEX_NONE;	//What to make if it has to be made again
		TOptional<FObjectState> Before;
		TOptional<FObjectState> After;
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

	// Object <-> id, both ways. Kept until ClearHistory
	TMap<TObjectKey<AActor>, int32> IdOfActor;
	TMap<int32, TWeakObjectPtr<AActor>> ActorOfId;
	int32 NextId = 0;

	// Something changed and isn't saved as a step yet
	bool bPendingChange = false;

	// Frames in a row nothing has changed
	int32 StableFrames = 0;

	TArray<FUndoStep> UndoSteps;
	TArray<FUndoStep> RedoSteps;
};
