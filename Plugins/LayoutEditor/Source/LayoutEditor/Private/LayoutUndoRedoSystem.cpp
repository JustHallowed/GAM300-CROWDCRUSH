#include "LayoutUndoRedoSystem.h"

#include "BaseWaypoint.h"
#include "CrowdPersonalityProfile.h"
#include "Engine/World.h"
#include "LayoutEditorSystem.h"
#include "ThroughputTrigger.h"

namespace {
	//Small changes may not be a change, can be due to decimals numbers changes by 0.000001. so need this tolerance to check is it a actual change or not
	constexpr double LocationTolerance = 1e-3;	//about 0.001 cm
	constexpr double RotationTolerance = 1e-5;	//about 0.001 degree
	constexpr double ScaleTolerance = 1e-4;		//about 0.01% size difference

	bool AreSameTransforms(const FTransform& A, const FTransform& B) {
		return A.GetLocation().Equals(B.GetLocation(), LocationTolerance) && A.GetRotation().Equals(B.GetRotation(), RotationTolerance)
			&& A.GetScale3D().Equals(B.GetScale3D(), ScaleTolerance);
	}

	//Compared by reflection, so a field added to the step struct (all are UPROPERTYs) is compared too
	bool AreSameSteps(const TArray<FControllerEntry>& A, const TArray<FControllerEntry>& B) {
		if (A.Num() != B.Num()) {
			return false;
		}
		const UScriptStruct* StepStruct = StaticStruct<FControllerEntry>();
		for (int32 Index = 0; Index < A.Num(); ++Index) {
			if (!StepStruct->CompareScriptStruct(&A[Index], &B[Index], PPF_None)) {
				return false;
			}
		}
		return true;
	}

	// Field = Value if they differ; returns true if they did. Compared first so nothing is allocated when they're equal.
	template <typename T>
	bool SetIfDifferent(T& Field, const T& Value) {
		if (Field == Value) {
			return false;
		}
		Field = Value;
		return true;
	}

	// Every layout object's type, in one pass (FindObject for each of many actors would be slow in a big layout)
	TMap<const AActor*, int32> MapActorsToTypes(const ULayoutEditorSystem& Layout) {
		TMap<const AActor*, int32> TypeOfActor;
		TypeOfActor.Reserve(Layout.GetObjects().Num());
		for (const FLayoutObject& Object : Layout.GetObjects()) {
			TypeOfActor.Add(Object.Actor, Object.TypeIndex);
		}
		return TypeOfActor;
	}
}

bool ULayoutUndoRedoSystem::FObjectState::Refresh(const AActor& Actor) {
	bool bChanged = false;
	const FTransform& ActorTransform = Actor.GetActorTransform();
	if (!AreSameTransforms(Transform, ActorTransform)) {
		Transform = ActorTransform;
		bChanged = true;
	}
	if (const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&Actor)) {
		bChanged |= SetIfDifferent(WaypointName, Waypoint->GetWaypointName());
	}
	if (const AThroughputTrigger* Gate = Cast<AThroughputTrigger>(&Actor)) {
		bChanged |= SetIfDifferent(PlaneSize, Gate->PlaneSize);
	}
	if (const ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&Actor)) {
		bChanged |= SetIfDifferent(BatchCount, Spawner->batchCount);
		bChanged |= SetIfDifferent(SpawnDelay, Spawner->spawnDelay);
		bChanged |= SetIfDifferent(SpawnLength, Spawner->spawnLength);
		bChanged |= SetIfDifferent(SpawnWidth, Spawner->spawnWidth);
		bChanged |= SetIfDifferent(Personality, FSoftObjectPath(Spawner->personality.Get()));
		if (!AreSameSteps(Steps, Spawner->controllers)) {
			Steps = Spawner->controllers;
			bChanged = true;
		}
	}
	return bChanged;
}

void ULayoutUndoRedoSystem::FObjectState::ApplyTo(AActor& Actor) const {
	Actor.SetActorTransform(Transform);
	if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(&Actor); Gate && Gate->PlaneSize != PlaneSize) {
		Gate->SetPlaneSize(PlaneSize);
	}
	if (ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&Actor)) {
		ApplySpawnerSettings(*Spawner);
		// Its Tick redraws the area, but doesn't run while paused
		Spawner->UpdateSpawnAreaDisplay();
	}
}

void ULayoutUndoRedoSystem::FObjectState::ApplyBeforeBeginPlay(AActor& Actor) const {
	// Steps of other spawners find it again by this name (if nothing has taken it since)
	if (ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&Actor)) {
		Waypoint->WaypointName = WaypointName;
	}
	if (ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&Actor)) {
		ApplySpawnerSettings(*Spawner);
	}
}

void ULayoutUndoRedoSystem::FObjectState::ApplySpawnerSettings(ASpawnerWaypoint& Spawner) const {
	Spawner.batchCount = BatchCount;
	Spawner.spawnDelay = SpawnDelay;
	Spawner.spawnLength = SpawnLength;
	Spawner.spawnWidth = SpawnWidth;
	Spawner.personality = Cast<UCrowdPersonalityProfile>(Personality.TryLoad());
	Spawner.controllers = Steps;
}

bool ULayoutUndoRedoSystem::FObjectState::operator==(const FObjectState& Other) const {
	// The same fields as Refresh
	return AreSameTransforms(Transform, Other.Transform) && WaypointName == Other.WaypointName
		&& PlaneSize == Other.PlaneSize && BatchCount == Other.BatchCount && SpawnDelay == Other.SpawnDelay
		&& SpawnLength == Other.SpawnLength && SpawnWidth == Other.SpawnWidth && Personality == Other.Personality
		&& AreSameSteps(Steps, Other.Steps);
}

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
}

void ULayoutUndoRedoSystem::ClearHistory() {
	UndoSteps.Reset();
	RedoSteps.Reset();
	IdOfActor.Reset();
	ActorOfId.Reset();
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
	const ULayoutEditorSystem* Layout = GetLayout();
	const int32 ObjectIndex = Layout ? Layout->FindObject(Actor) : INDEX_NONE;
	if (ObjectIndex == INDEX_NONE) {
		return;
	}

	// An edit not recorded yet is a step of its own, before this one
	RecordChangesMade();
	FObjectState State;
	State.Refresh(*Actor);
	TArray<FObjectChange> Changes;
	Changes.Add({ GetOrAssignId(*Actor), Layout->GetObjects()[ObjectIndex].TypeIndex, {}, MoveTemp(State) });
	PushStep(MoveTemp(Changes));
}

void ULayoutUndoRedoSystem::RecordDeleting(TConstArrayView<AActor*> Actors) {
	const ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout) {
		return;
	}

	// A move just before deleting is undone on its own, after the delete
	RecordChangesMade();

	const TMap<const AActor*, int32> TypeOfActor = MapActorsToTypes(*Layout);
	TArray<FObjectChange> Changes;
	for (AActor* Actor : Actors) {
		const int32* TypeIndex = Actor ? TypeOfActor.Find(Actor) : nullptr;
		// Level objects are left out: undo can't make them again (they were the level's own actors)
		if (!TypeIndex || !Layout->IsPlaceableType(*TypeIndex)) {
			continue;
		}
		FObjectState State;
		State.Refresh(*Actor);
		Changes.Add({ GetOrAssignId(*Actor), *TypeIndex, MoveTemp(State), {} });
	}
	if (!Changes.IsEmpty()) {
		PushStep(MoveTemp(Changes));
	} else if (!Actors.IsEmpty()) {
		RedoSteps.Reset();	// Only level objects: not a step, but still a change that replaces what was undone
	}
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
		const TMap<const AActor*, int32> TypeOfActor = MapActorsToTypes(*Layout);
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

void ULayoutUndoRedoSystem::PushStep(TArray<FObjectChange>&& Changes) {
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
		for (const FObjectChange& Change : Step.Changes) {
			if (AActor* ChangedActor = ApplyChange(*Layout, Change, bUndo, Result.bApplied)) {
				Changed.Add(ChangedActor);
			}
		}
		if (Result.bApplied) {
			To.Push(MoveTemp(Step));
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
	const TOptional<FObjectState>& Target = bUndo ? Change.Before : Change.After;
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
