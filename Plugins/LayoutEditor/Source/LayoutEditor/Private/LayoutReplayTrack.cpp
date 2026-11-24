#include "LayoutReplayTrack.h"

#include "BaseWaypoint.h"
#include "CrowdReplaySettings.h"
#include "CrowdReplaySubsystem.h"
#include "Engine/World.h"
#include "HeatmapReplayTrack.h"
#include "LayoutEditorSystem.h"
#include "LayoutUndoRedoSystem.h"
#include "Serialization/MemoryReader.h"
#include "ThroughputTrigger.h"

namespace LayoutReplay {
	/** The first recording after a reset, if this soon after it, is stamped at the start (see bRecordAtStart) */
	constexpr double StartGrace = 0.5;

	/** Most crossings put back into a gate's flow-rate window */
	constexpr int32 MaxRestoredCrossings = 2000;

	// Smallest size of an element in a file, for ReplayArchive::SerializeArray's checks
	constexpr int64 ObjectBytes = 2 * sizeof(int32) + 100;	// Two strings and a state (a transform alone is 80 bytes)
	constexpr int64 EventBytes = sizeof(double) + sizeof(int32) + 1;
	constexpr int64 GateCountBytes = sizeof(double) + 2 * sizeof(int32);

	void SerializeObject(FArchive& Ar, FLayoutReplayObject& Object, int32 FileVersion) {
		Ar << Object.TypeName << Object.LevelActorName;
		Object.State.Serialize(Ar, FileVersion);
	}
}

FLayoutReplayTrack::FLayoutReplayTrack(UWorld& InWorld) : World(&InWorld) {}

ULayoutEditorSystem* FLayoutReplayTrack::GetLayout() const {
	return World.IsValid() ? World->GetSubsystem<ULayoutEditorSystem>() : nullptr;
}

int32 FLayoutReplayTrack::FindId(const AActor* Actor) const {
	const int32* Id = Actor ? IdOfActor.Find(Actor) : nullptr;
	return Id ? *Id : INDEX_NONE;
}

int32 FLayoutReplayTrack::GetOrAssignId(AActor& Actor) {
	if (const int32* Id = IdOfActor.Find(&Actor)) {
		return *Id;
	}
	const int32 Id = NextId++;
	Bind(Id, Actor);
	return Id;
}

void FLayoutReplayTrack::Bind(int32 Id, AActor& Actor) {
	IdOfActor.Add(&Actor, Id);
	ActorOfId.Add(Id, &Actor);
}

AActor* FLayoutReplayTrack::FindActor(int32 Id, const FLayoutReplayObject& Object) {
	if (const TWeakObjectPtr<AActor>* Bound = ActorOfId.Find(Id); Bound && Bound->IsValid()) {
		return Bound->Get();
	}
	const ULayoutEditorSystem* Layout = GetLayout();
	AActor* LevelActor = Layout && !Object.LevelActorName.IsEmpty() ? Layout->FindLevelObject(Object.LevelActorName) : nullptr;
	if (LevelActor) {
		Bind(Id, *LevelActor);
	}
	return LevelActor;
}

void FLayoutReplayTrack::Reset(double Time) {
	Snapshot.Reset();
	Events.Reset();
	GateCounts.Reset();
	IdOfActor.Reset();
	ActorOfId.Reset();
	LastRecorded.Reset();
	LastGateCount.Reset();
	NextId = 0;
	bReplaceObjectsOnSeek = false;
	bSeekDisturbedSimulation = false;
	SeekWarning.Reset();
	StartTime = Time;
	// Everything there now, as placed at the start; the first recording adds what wasn't set up yet, at the start too
	RecordObjects(Time);
	RecordGateCounts(Time);
	bRecordAtStart = true;
	TimeSinceSample = 0.f;
}

void FLayoutReplayTrack::Record(double Time, float DeltaTime, bool bForce) {
	TimeSinceSample += DeltaTime;
	if (!bForce && TimeSinceSample < UCrowdReplaySettings::Get()->LayoutSampleInterval) {
		return;
	}
	TimeSinceSample = 0.f;
	// Within the first moments: what was set up after the reset (in the same BeginPlay) counts as there from the start
	const double At = bRecordAtStart && Time - StartTime < LayoutReplay::StartGrace ? StartTime : Time;
	bRecordAtStart = false;
	RecordObjects(At);
	RecordGateCounts(At);
}

void FLayoutReplayTrack::RecordObjects(double Time) {
	const ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout) {
		return;
	}
	const TArray<FLayoutObjectType>& Types = Layout->GetObjectTypes();
	TSet<int32> Present;
	for (const FLayoutObject& Object : Layout->GetObjects()) {
		if (!IsValid(Object.Actor) || !Types.IsValidIndex(Object.TypeIndex)) {
			continue;
		}
		const int32 Id = GetOrAssignId(*Object.Actor);
		Present.Add(Id);
		if (FLayoutReplayObject* Last = LastRecorded.Find(Id)) {
			if (Last->State.Refresh(*Object.Actor)) {
				Events.Add({ Time, Id, *Last });
			}
			continue;
		}
		// New (placed, pasted, undone, or there from the start)
		FLayoutReplayObject& Recorded = LastRecorded.Add(Id);
		Recorded.TypeName = Types[Object.TypeIndex].Name;
		if (Layout->IsLevelObject(Object.Actor)) {
			Recorded.LevelActorName = Object.Actor->GetName();
		}
		Recorded.State.Refresh(*Object.Actor);
		Events.Add({ Time, Id, Recorded });
	}
	for (auto It = LastRecorded.CreateIterator(); It; ++It) {
		if (!Present.Contains(It.Key())) {
			Events.Add({ Time, It.Key(), {} });
			It.RemoveCurrent();
		}
	}
}

void FLayoutReplayTrack::RecordGateCounts(double Time) {
	for (const TPair<int32, TWeakObjectPtr<AActor>>& Pair : ActorOfId) {
		const AThroughputTrigger* Gate = Cast<AThroughputTrigger>(Pair.Value.Get());
		if (!Gate || !LastRecorded.Contains(Pair.Key)) {
			continue;
		}
		const int32 Count = Gate->GetCount();
		const int32* Last = LastGateCount.Find(Pair.Key);
		if (!Last || *Last != Count) {
			GateCounts.Add({ Time, Pair.Key, Count });
			LastGateCount.Add(Pair.Key, Count);
		}
	}
}

TMap<int32, FLayoutReplayObject> FLayoutReplayTrack::GetObjectsAt(double Time) const {
	TMap<int32, FLayoutReplayObject> Objects = Snapshot;
	for (const FLayoutReplayEvent& Event : Events) {
		if (Event.Time > Time) {
			break;
		}
		if (Event.Object.IsSet()) {
			Objects.Add(Event.Id, Event.Object.GetValue());
		} else {
			Objects.Remove(Event.Id);
		}
	}
	return Objects;
}

int32 FLayoutReplayTrack::GetGateCountAt(int32 Id, double Time) const {
	int32 Count = 0;
	for (const FLayoutReplayGateCount& Event : GateCounts) {
		if (Event.Time > Time) {
			break;
		}
		if (Event.Id == Id) {
			Count = Event.Count;
		}
	}
	return Count;
}

void FLayoutReplayTrack::Seek(double Time) {
	ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout) {
		return;
	}
	bool bChanged = false;
	int32 KeptLevelObjects = 0;
	int32 MissingLevelObjects = 0;
	TSet<FString> MissingTypes;

	if (bReplaceObjectsOnSeek) {
		// A recording from a file: its objects replace the placed ones (the level's own are matched by name)
		bReplaceObjectsOnSeek = false;
		Layout->DeleteAllObjects();
		IdOfActor.Reset();
		ActorOfId.Reset();
		bChanged = true;
		bSeekDisturbedSimulation = true;
	}

	const TMap<int32, FLayoutReplayObject> Target = GetObjectsAt(Time);

	// Deleted first, so a waypoint made again below can take its old name
	TArray<AActor*> ToDelete;
	for (const TPair<int32, TWeakObjectPtr<AActor>>& Pair : ActorOfId) {
		AActor* Actor = Pair.Value.Get();
		if (Actor && !Target.Contains(Pair.Key)) {
			if (Layout->IsLevelObject(Actor)) {
				++KeptLevelObjects;
			} else {
				ToDelete.Add(Actor);
			}
		}
	}
	for (AActor* Actor : ToDelete) {
		// A spawner takes its live agents with it; agents walking to a waypoint lose their target
		bSeekDisturbedSimulation |= Actor->IsA<ABaseWaypoint>();
		bChanged |= Layout->DeleteObject(Actor);
	}

	// Waypoints whose name another one still held when they were renamed (two swapping names): tried again below
	TArray<TPair<AActor*, const FLayoutObjectState*>> NameRetries;

	for (const TPair<int32, FLayoutReplayObject>& Pair : Target) {
		const FLayoutReplayObject& Object = Pair.Value;
		if (AActor* Actor = FindActor(Pair.Key, Object)) {
			FLayoutObjectState Current;
			Current.Refresh(*Actor);
			if (!(Current == Object.State)) {
				if (!Object.State.ApplyTo(*Actor)) {
					NameRetries.Emplace(Actor, &Object.State);
				}
				bChanged = true;
			}
			continue;
		}
		if (!Object.LevelActorName.IsEmpty()) {
			++MissingLevelObjects;
			continue;
		}
		const int32 TypeIndex = Layout->FindObjectType(Object.TypeName);
		if (!Layout->IsPlaceableType(TypeIndex)) {
			MissingTypes.Add(Object.TypeName);
			continue;
		}
		AActor* NewActor = Layout->SpawnObjectAt(TypeIndex, Object.State.Transform, [&Object](AActor& Spawned) {
			Object.State.ApplyBeforeBeginPlay(Spawned);
		});
		if (NewActor) {
			if (!Object.State.ApplyTo(*NewActor)) {
				NameRetries.Emplace(NewActor, &Object.State);
			}
			Bind(Pair.Key, *NewActor);
			bChanged = true;
			bSeekDisturbedSimulation |= NewActor->IsA<ABaseWaypoint>();
		}
	}
	// Every other object has its name of then now, so the names these wanted are free, unless they swapped names among
	// themselves: those first move out of each other's way to a free name, then take theirs
	TArray<TPair<ABaseWaypoint*, const FString*>> StillTaken;
	for (const TPair<AActor*, const FLayoutObjectState*>& Retry : NameRetries) {
		ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Retry.Key);
		if (Waypoint && !Waypoint->SetWaypointName(Retry.Value->WaypointName)) {
			StillTaken.Emplace(Waypoint, &Retry.Value->WaypointName);
		}
	}
	for (const TPair<ABaseWaypoint*, const FString*>& Retry : StillTaken) {
		FString FreeName = Retry.Key->GetWaypointName();
		do {
			FreeName += TEXT("~");
		} while (!Retry.Key->SetWaypointName(FreeName) && FreeName.Len() < 1024);
	}
	for (const TPair<ABaseWaypoint*, const FString*>& Retry : StillTaken) {
		Retry.Key->SetWaypointName(*Retry.Value);
	}

	RestoreGateCounts(Time);

	// Undo steps refer to objects a seek may have deleted or made again
	if (bChanged) {
		if (ULayoutUndoRedoSystem* Undo = World->GetSubsystem<ULayoutUndoRedoSystem>()) {
			Undo->ClearHistory();
			Undo->MarkChanged();	// The layout is now as it was then, not as saved
		}
	}

	TArray<FString> Warnings;
	if (KeptLevelObjects > 0) {
		Warnings.Add(FString::Printf(TEXT("%d map objects deleted at this point are still shown (map objects can't be brought back once deleted)"), KeptLevelObjects));
	}
	if (MissingLevelObjects > 0) {
		Warnings.Add(FString::Printf(TEXT("%d map objects deleted since can't be shown: restart the level to get them back"), MissingLevelObjects));
	}
	if (!MissingTypes.IsEmpty()) {
		Warnings.Add(FString::Printf(TEXT("Not in the palette, left out: %s"), *FString::Join(MissingTypes.Array(), TEXT(", "))));
	}
	SeekWarning = FString::Join(Warnings, TEXT("\n"));
}

bool FLayoutReplayTrack::MatchesRecordingAt(double Time) const {
	const ULayoutEditorSystem* Layout = GetLayout();
	if (!Layout) {
		return true;
	}
	// What Seek(Time) would change, without changing it: an object it doesn't know (placed or pasted since), one it
	// knows in another state, or one it bound that's gone (deleted since). What a seek leaves as it is doesn't count:
	// objects of a type not in the palette (never recorded), map objects it won't delete or can't make again.
	const TMap<int32, FLayoutReplayObject> Target = GetObjectsAt(Time);
	const TArray<FLayoutObjectType>& Types = Layout->GetObjectTypes();
	for (const FLayoutObject& Object : Layout->GetObjects()) {
		if (!IsValid(Object.Actor) || !Types.IsValidIndex(Object.TypeIndex)) {
			continue;
		}
		const int32* Id = IdOfActor.Find(Object.Actor.Get());
		const FLayoutReplayObject* Recorded = Id ? Target.Find(*Id) : nullptr;
		if (!Recorded) {
			if (Id && Layout->IsLevelObject(Object.Actor)) {
				continue;	// A map object deleted at Time: Seek keeps it
			}
			return false;
		}
		FLayoutObjectState Current;
		Current.Refresh(*Object.Actor);
		if (!(Current == Recorded->State)) {
			return false;
		}
	}
	for (const TPair<int32, FLayoutReplayObject>& Pair : Target) {
		const TWeakObjectPtr<AActor>* Bound = ActorOfId.Find(Pair.Key);
		if (!Bound || Bound->IsValid()) {
			continue;
		}
		// A map object the recording deletes later can't come back for a time before that (Seek can't make it): not an edit
		const bool bDeletedLaterInRecording = !Pair.Value.LevelActorName.IsEmpty() && Events.ContainsByPredicate([&Pair, Time](const FLayoutReplayEvent& Event) {
			return Event.Id == Pair.Key && Event.Time > Time && !Event.Object.IsSet();
		});
		if (!bDeletedLaterInRecording) {
			return false;
		}
	}
	return true;
}

void FLayoutReplayTrack::RestoreGateCounts(double Time) {
	const double Now = World->GetTimeSeconds();
	for (const TPair<int32, TWeakObjectPtr<AActor>>& Pair : ActorOfId) {
		AThroughputTrigger* Gate = Cast<AThroughputTrigger>(Pair.Value.Get());
		if (!Gate) {
			continue;
		}
		// Count at Time, the crossings within its rate window (as world times relative to now, which shows Time),
		// and when counting last started (the gate's first count or the last reset)
		int32 Count = 0;
		double StatsStart = Time;
		bool bSeen = false;
		TArray<double> Crossings;
		for (const FLayoutReplayGateCount& Event : GateCounts) {
			if (Event.Time > Time) {
				break;
			}
			if (Event.Id != Pair.Key) {
				continue;
			}
			if (!bSeen || Event.Count < Count) {
				StatsStart = Event.Time;	// First seen, or reset
				Crossings.Reset();
			}
			bSeen = true;
			if (Event.Time >= Time - Gate->RateWindow) {
				for (int32 Crossing = Count; Crossing < Event.Count && Crossings.Num() < LayoutReplay::MaxRestoredCrossings; ++Crossing) {
					Crossings.Add(Now - (Time - Event.Time));
				}
			}
			Count = Event.Count;
		}
		Gate->RestoreCounts(Count, Crossings, Now - (Time - StatsStart));
	}
}

void FLayoutReplayTrack::Truncate(double Time) {
	Events.RemoveAll([Time](const FLayoutReplayEvent& Event) { return Event.Time > Time; });
	GateCounts.RemoveAll([Time](const FLayoutReplayGateCount& Event) { return Event.Time > Time; });
	// Changes from here on are measured against the moment itself: edits made while it was shown are recorded next
	LastRecorded = GetObjectsAt(Time);
	LastGateCount.Reset();
	for (const TPair<int32, FLayoutReplayObject>& Pair : LastRecorded) {
		LastGateCount.Add(Pair.Key, GetGateCountAt(Pair.Key, Time));
	}
	bSeekDisturbedSimulation = false;
	TimeSinceSample = 0.f;
}

void FLayoutReplayTrack::TrimBefore(double Time) {
	int32 Folded = 0;
	while (Folded < Events.Num() && Events[Folded].Time < Time) {
		const FLayoutReplayEvent& Event = Events[Folded++];
		if (Event.Object.IsSet()) {
			Snapshot.Add(Event.Id, Event.Object.GetValue());
		} else {
			Snapshot.Remove(Event.Id);
		}
	}
	Events.RemoveAt(0, Folded);

	// Each gate's last count before the cut stays: it's still its count at the start
	TSet<int32> Seen;
	for (int32 Index = GateCounts.Num() - 1; Index >= 0; --Index) {
		if (GateCounts[Index].Time < Time) {
			bool bAlreadySeen = false;
			Seen.Add(GateCounts[Index].Id, &bAlreadySeen);
			if (bAlreadySeen) {
				GateCounts.RemoveAt(Index);
			}
		}
	}
}

void FLayoutReplayTrack::SerializeData(FArchive& Ar) {
	const int32 FileVersion = ReplayArchive::SerializeVersion(Ar, Version);
	Ar << NextId;

	// The snapshot as an array of (id, object)
	TArray<TPair<int32, FLayoutReplayObject>> SnapshotPairs;
	if (Ar.IsSaving()) {
		SnapshotPairs = Snapshot.Array();
	}
	ReplayArchive::SerializeArray(Ar, SnapshotPairs, LayoutReplay::ObjectBytes, [FileVersion](FArchive& InAr, TPair<int32, FLayoutReplayObject>& Pair) {
		InAr << Pair.Key;
		LayoutReplay::SerializeObject(InAr, Pair.Value, FileVersion);
	});
	if (Ar.IsLoading()) {
		Snapshot.Reset();
		for (TPair<int32, FLayoutReplayObject>& Pair : SnapshotPairs) {
			Snapshot.Add(Pair.Key, MoveTemp(Pair.Value));
		}
	}

	ReplayArchive::SerializeArray(Ar, Events, LayoutReplay::EventBytes, [FileVersion](FArchive& InAr, FLayoutReplayEvent& Event) {
		bool bHasObject = Event.Object.IsSet();
		InAr << Event.Time << Event.Id << bHasObject;
		if (bHasObject) {
			if (InAr.IsLoading()) {
				Event.Object.Emplace();
			}
			LayoutReplay::SerializeObject(InAr, Event.Object.GetValue(), FileVersion);
		} else if (InAr.IsLoading()) {
			Event.Object.Reset();
		}
	});
	ReplayArchive::SerializeArray(Ar, GateCounts, LayoutReplay::GateCountBytes, [](FArchive& InAr, FLayoutReplayGateCount& Count) {
		InAr << Count.Time << Count.Id << Count.Count;
	});
}

void FLayoutReplayTrack::Serialize(FArchive& Ar) {
	if (Ar.IsSaving()) {
		SerializeData(Ar);
		return;
	}
	// Read into a new track and keep it only if all of it could be read: a bad file leaves this one alone
	FLayoutReplayTrack Loaded(*World);
	Loaded.SerializeData(Ar);
	if (Ar.IsError()) {
		return;
	}
	NextId = Loaded.NextId;
	Snapshot = MoveTemp(Loaded.Snapshot);
	Events = MoveTemp(Loaded.Events);
	GateCounts = MoveTemp(Loaded.GateCounts);
	// The file's objects aren't this world's actors: the next seek makes them
	IdOfActor.Reset();
	ActorOfId.Reset();
	LastRecorded.Reset();
	LastGateCount.Reset();
	bRecordAtStart = false;
	bReplaceObjectsOnSeek = true;
}

bool FLayoutReplayTrack::CanLoad(const TArray<uint8>& Bytes) const {
	if (!World.IsValid()) {
		return false;
	}
	FLayoutReplayTrack Loaded(*World);
	FMemoryReader Reader(Bytes);
	Reader.ArMaxSerializeSize = Bytes.Num();	// Bounds every string's length too
	Loaded.SerializeData(Reader);
	return !Reader.IsError();
}

// ULayoutReplaySubsystem

bool ULayoutReplaySubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void ULayoutReplaySubsystem::Initialize(FSubsystemCollectionBase& Collection) {
	Collection.InitializeDependency<UCrowdReplaySubsystem>();
	Collection.InitializeDependency<ULayoutEditorSystem>();
	Super::Initialize(Collection);
}

void ULayoutReplaySubsystem::OnWorldBeginPlay(UWorld& InWorld) {
	Super::OnWorldBeginPlay(InWorld);
	if (UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(&InWorld)) {
		Track = MakeShared<FLayoutReplayTrack>(InWorld);
		Replay->RegisterTrack(Track.ToSharedRef());
		HeatmapTrack = MakeShared<FHeatmapReplayTrack>(InWorld);
		Replay->RegisterTrack(HeatmapTrack.ToSharedRef());
	}
}

void ULayoutReplaySubsystem::Deinitialize() {
	UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	if (Track.IsValid()) {
		if (Replay) {
			Replay->UnregisterTrack(Track.ToSharedRef());
		}
		Track.Reset();
	}
	if (HeatmapTrack.IsValid()) {
		if (Replay) {
			Replay->UnregisterTrack(HeatmapTrack.ToSharedRef());
		}
		HeatmapTrack.Reset();
	}
	Super::Deinitialize();
}
