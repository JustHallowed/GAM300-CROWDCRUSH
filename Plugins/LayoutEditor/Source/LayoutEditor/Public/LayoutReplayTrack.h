#pragma once

#include "CoreMinimal.h"
#include "CrowdReplayTypes.h"
#include "LayoutObjectState.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "LayoutReplayTrack.generated.h"

class FHeatmapReplayTrack;
class ULayoutEditorSystem;

/** A layout object as the replay knows it: enough to find or make it again and put its settings back. */
struct LAYOUTEDITOR_API FLayoutReplayObject {
	FString TypeName;	// ULayoutEditorSystem type, e.g. "Wall" (by name: type indexes change between sessions)
	FString LevelActorName;	// The level's own objects only: its actor's name, as level objects can't be made again
	FLayoutObjectState State;
};

/** One object placed or changed (Object set) or deleted (unset) */
struct FLayoutReplayEvent {
	double Time = 0.0;
	int32 Id = INDEX_NONE;
	TOptional<FLayoutReplayObject> Object;
};

/** A throughput gate's count changed (a drop is a Reset counts) */
struct FLayoutReplayGateCount {
	double Time = 0.0;
	int32 Id = INDEX_NONE;
	int32 Count = 0;
};

/**
 * The layout editor's part of a crowd replay (an IReplayTrack registered with UCrowdReplaySubsystem): every layout
 * object placed, moved, edited and deleted, and every throughput gate's count.
 *
 * Nothing tells the editor that an object moved (the gizmo moves actors directly), so every LayoutSampleInterval it
 * compares each object with its last recorded FLayoutObjectState. Objects have their own ids here, as the undo
 * system's are cleared by every layout load.
 *
 * Seeking moves, edits, deletes and makes objects again like undo does (ULayoutUndoRedoSystem::ApplyChange), keeping
 * the same actor whenever it still exists. The level's own objects are never deleted by a seek (they couldn't come
 * back) and can't be brought back once deleted. A seek that changes anything clears undo history.
 *
 * ULayoutReplaySubsystem, below, creates it and registers it with the world's replay.
 */
class LAYOUTEDITOR_API FLayoutReplayTrack : public IReplayTrack {
public:
	/** Format of Serialize; a file with a newer one is refused. Bump it when the saved fields change (FLayoutObjectState's too). */
	// 2: objects' lane zone settings (FLayoutObjectState: flow, lanes, belt, hold, Max inside, escalator way)
	// 3: waypoints' arrival area and arrival tolerance
	// 4: Density Areas' kind of area
	// 5: spawners' personality by its id in the shared personalities (FLayoutObjectState::Personality) and its asset, not an asset path
	// 6: objects made by the floorplan importer (5 was this on branch weixuan-v2 alone: its version 5 files read wrong)
	// 7: lifts' floors, spacing and speed
	// 8: which of a lift's floors open at the back
	// 9: spawners' mixed personalities, by id and asset as their personality
	// (On branch improved-smart-navigation alone, 7-9 were 5-7: its files from then read wrong.)
	static constexpr int32 Version = 9;

	explicit FLayoutReplayTrack(UWorld& InWorld);

	virtual FName GetTrackName() const override { return TEXT("Layout"); }
	virtual void Reset(double Time) override;
	virtual void Record(double Time, float DeltaTime, bool bForce) override;
	virtual void Seek(double Time) override;
	virtual bool MatchesRecordingAt(double Time) const override;
	virtual void Truncate(double Time) override;
	virtual void TrimBefore(double Time) override;
	virtual void Serialize(FArchive& Ar) override;
	virtual bool CanLoad(const TArray<uint8>& Bytes) const override;
	virtual bool HasSeekDisturbedSimulation() const override { return bSeekDisturbedSimulation; }
	virtual FString GetSeekWarning() const override { return SeekWarning; }

	/** Every object as it was at Time, by id */
	TMap<int32, FLayoutReplayObject> GetObjectsAt(double Time) const;

	/** The gate's count at Time (0 before its first) */
	int32 GetGateCountAt(int32 Id, double Time) const;

	/** The id of a layout object, or INDEX_NONE if it hasn't been recorded */
	int32 FindId(const AActor* Actor) const;

	int32 GetEventCount() const { return Events.Num(); }

private:
	ULayoutEditorSystem* GetLayout() const;
	int32 GetOrAssignId(AActor& Actor);
	void Bind(int32 Id, AActor& Actor);

	/** The live actor for an id: the one bound to it, or a level object found by name */
	AActor* FindActor(int32 Id, const FLayoutReplayObject& Object);

	void RecordObjects(double Time);
	void RecordGateCounts(double Time);

	/** Puts every gate's count and flow-rate window as they were at Time */
	void RestoreGateCounts(double Time);

	/** Writes or reads the recorded data as it is, unchecked */
	void SerializeData(FArchive& Ar);

	TWeakObjectPtr<UWorld> World;

	/** The objects at the oldest kept moment; Events change them from there */
	TMap<int32, FLayoutReplayObject> Snapshot;
	TArray<FLayoutReplayEvent> Events;	// In time order
	TArray<FLayoutReplayGateCount> GateCounts;	// In time order

	TMap<TObjectKey<AActor>, int32> IdOfActor;
	TMap<int32, TWeakObjectPtr<AActor>> ActorOfId;
	int32 NextId = 0;

	/** Each recorded object's state when last recorded, to find changes; only objects that exist now */
	TMap<int32, FLayoutReplayObject> LastRecorded;
	TMap<int32, int32> LastGateCount;

	float TimeSinceSample = 0.f;

	/**
	 * Until the first recording after Reset, what's found counts as there from the start (StartTime): the level's
	 * waypoints, spawners and gates may be adopted, and waypoint names registered, after the reset at BeginPlay.
	 */
	bool bRecordAtStart = false;
	double StartTime = 0.0;

	/** Loaded from a file: the next seek replaces the placed objects with the recording's */
	bool bReplaceObjectsOnSeek = false;

	/** A seek since the last Reset or Truncate deleted or made again a spawner or waypoint */
	bool bSeekDisturbedSimulation = false;

	FString SeekWarning;
};

/** Creates the layout track and the heatmap track (FHeatmapReplayTrack) and registers them with the world's crowd replay. */
UCLASS()
class LAYOUTEDITOR_API ULayoutReplaySubsystem : public UWorldSubsystem {
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	FLayoutReplayTrack* GetTrack() const { return Track.Get(); }
	FHeatmapReplayTrack* GetHeatmapTrack() const { return HeatmapTrack.Get(); }

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	TSharedPtr<FLayoutReplayTrack> Track;

	/** Registered after the layout track: a seek restores the layout first */
	TSharedPtr<FHeatmapReplayTrack> HeatmapTrack;
};
