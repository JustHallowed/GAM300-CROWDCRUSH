#pragma once

#include "CoreMinimal.h"
#include "CrowdPersonality.h"
#include "CrowdReplayTypes.h"
#include "Mass/EntityHandle.h"

/** What an agent is doing, as far as restoring it needs: recorded when it changes, not every sample. */
struct CROWDREPLAY_API FReplayAgentState {
	double Time = 0.0;
	int32 StepIndex = 0;	// FControllerIndexFragment::Index
	int32 WaypointRef = INDEX_NONE;	// FReplayAgentTrack points: the waypoint it's walking to (TargetWaypoint), none if it has none
	FVector3f Destination = FVector3f::ZeroVector;
	bool bWander = false;
	bool bArrivedInCrowd = false;
	/** FCrowdAgentFragment::bLastWalkFailed: no lingering or wandering until it gets somewhere (track version 3) */
	bool bLastWalkFailed = false;
	/** FCrowdAgentFragment::DecisionSeed: its random stream at its last decision point. Changes with the fields above. */
	int32 DecisionSeed = 0;
	/** False in a file from before seeds were recorded (track version 1): a restored agent gets a fresh seed */
	bool bHasSeed = true;
	/** Aboard a lift (track version 6): restored where the lift would let it out, LiftExit, not in the cabin (the cabin's state isn't recorded) */
	bool bAboardLift = false;
	FVector3f LiftExit = FVector3f::ZeroVector;

	/** Same state, whenever it was (Destination within 1 cm) */
	bool IsSameAs(const FReplayAgentState& Other) const;

	/** Writes or reads it as saved in a file of track version FileVersion */
	static void Serialize(FArchive& Ar, FReplayAgentState& State, int32 FileVersion);
};

/** A waypoint or spawner by the class it registered under and its name (UWaypointHandlerSubsystem), both in the track's strings. */
struct FReplayPointKey {
	int32 ClassRef = INDEX_NONE;
	int32 NameRef = INDEX_NONE;

	bool operator==(const FReplayPointKey& Other) const = default;
	friend uint32 GetTypeHash(const FReplayPointKey& Key) { return HashCombine(::GetTypeHash(Key.ClassRef), ::GetTypeHash(Key.NameRef)); }
	friend FArchive& operator<<(FArchive& Ar, FReplayPointKey& Key) { return Ar << Key.ClassRef << Key.NameRef; }
};

/** One agent's life in the recording: who it is (set when it spawned) and a pose for every sample it was alive in. */
struct CROWDREPLAY_API FReplayAgent {
	int32 FirstSample = 0;	// Absolute sample index of Poses[0]
	int32 SpawnerRef = INDEX_NONE;	// Points
	int32 ConfigRef = INDEX_NONE;	// Strings: its UMassEntityConfigAsset's path
	int32 ProfileRef = INDEX_NONE;	// Strings: its personality's id in the shared personalities (track version 4; before, and for a PP_* asset, its path), none for the neutral personality
	int32 ProfileNameRef = INDEX_NONE;	// Strings: its personality's name when recorded (version 4), for a stand-in once it's deleted
	FColor ProfileColor = FColor::White;	// Its personality's debug colour when recorded (version 4), the same
	int32 StepListRef = INDEX_NONE;	// Step lists
	FCrowdPersonality Personality;	// As rolled when it spawned
	TArray<FReplayPose> Poses;	// One per sample from FirstSample on
	TArray<FReplayAgentState> States;	// Oldest first; the first is from its first sample

	/** The live entity it is being recorded from; unset once it's gone (despawned, or the recording is a past one). Not saved. */
	FMassEntityHandle LiveHandle;

	/** One past its last sample */
	int32 GetEndSample() const { return FirstSample + Poses.Num(); }
	bool HasSample(int32 Sample) const { return Sample >= FirstSample && Sample < GetEndSample(); }

	/** Its state at Time: the last one recorded at or before it (its first if Time is earlier) */
	const FReplayAgentState* GetStateAt(double Time) const;
};

/**
 * A spawner's batch timer and random stream (ASpawnerWaypoint::GetSpawnTimerState) at one sample, so a resumed spawner
 * carries on where it was and spawns the same batches.
 */
struct CROWDREPLAY_API FReplaySpawnerTimer {
	double Time = 0.0;
	int32 SpawnerRef = INDEX_NONE;	// Points
	float InternalTimer = 0.f;
	float CurrentSpawnDelay = 0.f;
	int32 RandomSeed = 0;
	bool bHasSeed = true;	// False in a file from before seeds were recorded (track version 1)

	/** Writes or reads it as saved in a file of track version FileVersion */
	static void Serialize(FArchive& Ar, FReplaySpawnerTimer& Timer, int32 FileVersion);
};

/** An agent as it was at some moment (FReplayAgentTrack::GetAgentsAt) */
struct FReplayAgentAtTime {
	int32 AgentIndex = INDEX_NONE;
	FVector Location = FVector::ZeroVector;
	double Yaw = 0.0;
	const FReplayAgentState* State = nullptr;
};

/**
 * The recorded crowd: every agent's poses at a fixed sample rate, plus its identity and state changes. Pure data, no
 * world: UCrowdReplaySubsystem fills it from Mass and turns it back into entities.
 *
 * Samples are numbered from the recording's start; trimming the oldest moves the base sample up, so absolute indices
 * (FReplayAgent::FirstSample) stay valid. About 8 bytes per agent per sample (4.8 KB a minute at 10 Hz).
 */
class CROWDREPLAY_API FReplayAgentTrack {
public:
	/**
	 * Format of Serialize; a file with a newer one is refused. Bump it when the saved fields change.
	 * 2: random seeds (FReplayAgentState::DecisionSeed, FReplaySpawnerTimer::RandomSeed). Version 1 files still load.
	 * 3: the personality's Defiance and FReplayAgentState::bLastWalkFailed (lane zones). Version 1 and 2 files still load.
	 * 4: the personality's id, name and colour (ProfileRef is the id). Older files still load.
	 * 5: the personality's bDisabled. Older files still load (nobody disabled).
	 * 6: the personality's BlockedZones (the kinds of zone it never goes through). A version 5 disabled agent keeps to the standard gantry and escalator rule.
	 * 7: FReplayAgentState::bAboardLift and LiftExit. Older files still load (nobody aboard).
	 * (On branch improved-smart-navigation alone, 4-6 were 5-7: its files from then read wrong.)
	 */
	static constexpr int32 Version = 7;

	void Reset();

	bool IsEmpty() const { return SampleTimes.IsEmpty(); }
	double GetStartTime() const { return SampleTimes.IsEmpty() ? 0.0 : SampleTimes[0]; }
	double GetEndTime() const { return SampleTimes.IsEmpty() ? 0.0 : SampleTimes.Last(); }
	int32 GetBaseSample() const { return BaseSample; }
	int32 GetEndSample() const { return BaseSample + SampleTimes.Num(); }
	double GetSampleTime(int32 Sample) const { return SampleTimes[Sample - BaseSample]; }
	TConstArrayView<double> GetSampleTimes() const { return SampleTimes; }
	TConstArrayView<FReplayAgent> GetAgents() const { return Agents; }
	const FVector& GetOrigin() const { return Origin; }

	/** Poses are stored relative to this: set once, from the first recorded agent (to the metre) */
	void SetOriginIfUnset(const FVector& Location);

	// Tables: each value stored once, returns its index

	int32 AddString(const FString& Value);
	int32 AddPoint(const FString& ClassPath, const FString& Name);
	int32 AddStepList(const FReplayStepList& List);
	const FString& GetString(int32 Ref) const;
	const FReplayPointKey* GetPoint(int32 Ref) const { return Points.IsValidIndex(Ref) ? &Points[Ref] : nullptr; }
	const FReplayStepList* GetStepList(int32 Ref) const { return StepLists.IsValidIndex(Ref) ? &StepLists[Ref] : nullptr; }

	// Recording: BeginSample, then AddPose (+ AddState) for each live agent, AddAgent for new ones, then FinishSample

	/** Starts a sample at Time (after the last one); returns its absolute index */
	int32 BeginSample(double Time);

	/** A new agent seen in the current sample; its first pose is added with AddPose. Returns its index. */
	int32 AddAgent(FReplayAgent&& Agent, FMassEntityHandle Handle);

	/** Which spawner a new agent came from and its entity config (known only after the Mass query) */
	void SetAgentSource(int32 AgentIndex, int32 SpawnerRef, int32 ConfigRef);

	/** The agent recorded from Handle, or INDEX_NONE if it's new */
	int32 FindLiveAgent(FMassEntityHandle Handle) const;

	/** The agent's pose in the current sample, and its state if it changed */
	void AddPose(int32 AgentIndex, const FReplayPose& Pose);
	void AddState(int32 AgentIndex, const FReplayAgentState& State);

	/** A spawner's timer at Time (the current sample's) */
	void AddSpawnerTimer(const FReplaySpawnerTimer& Timer);

	/** Ends the current sample: live agents that got no pose in it are gone (despawned) */
	void FinishSample();

	// Playback

	/** Absolute index of the last sample at or before Time, INDEX_NONE if Time is before the first */
	int32 FindSampleAt(double Time) const;

	/**
	 * The agents alive at Time, between the samples around it. An agent counts from the first sample it's in to the
	 * last; between its last sample and the next one it's gone already.
	 */
	void GetAgentsAt(double Time, TArray<FReplayAgentAtTime>& OutAgents) const;

	/** Every agent's position at one sample (for one sample; ForEachSamplePositions for many) */
	void GetPositionsAtSample(int32 Sample, TArray<FVector>& OutPositions) const;

	/**
	 * Visit for each sample from First to Last (absolute) that ShouldVisit accepts, with every agent's position then.
	 * Walks the agents once instead of once per sample, so it stays fast on long recordings with many despawned agents.
	 */
	void ForEachSamplePositions(int32 First, int32 Last, TFunctionRef<bool(int32 Sample)> ShouldVisit,
		TFunctionRef<void(int32 Sample, TConstArrayView<FVector> Positions)> Visit) const;

	/** The spawner's timer at the last sample at or before Time, or null */
	const FReplaySpawnerTimer* FindSpawnerTimer(int32 SpawnerRef, double Time) const;

	// Editing

	/**
	 * Drops everything after Time; Time becomes the end. No agent is live afterwards: RestoreAt adds the ones that go on.
	 * Agents removed are a tail of the agents (spawn order), so indices from GetAgentsAt before it stay valid.
	 */
	void Truncate(double Time);

	/**
	 * After Truncate(Time): the resumed agents (from GetAgentsAt(Time) before truncating) carry on from Time as these
	 * entities (an unset handle: that agent didn't). Adds a sample at Time with their poses unless the last one is at Time.
	 */
	void RestoreAt(double Time, TConstArrayView<FReplayAgentAtTime> Resumed, TConstArrayView<FMassEntityHandle> Handles);

	/** Drops samples before Time (at least one sample is kept), and agents that were gone by then */
	void TrimBefore(double Time);

	/** Saves, or loads: a load only replaces this track if the data is complete and consistent (Ar.IsError otherwise). */
	void Serialize(FArchive& Ar);

private:
	/** Writes or reads the fields as they are, unchecked */
	void SerializeFields(FArchive& Ar);

	/** Indices and order are as the playback code relies on (a loaded file is checked with it) */
	bool IsConsistent() const;

	void RebuildLookups();

	FVector Origin = FVector::ZeroVector;
	bool bHasOrigin = false;

	/** Time of each kept sample: SampleTimes[i] is absolute sample BaseSample + i. Increasing. */
	TArray<double> SampleTimes;
	int32 BaseSample = 0;

	TArray<FReplayAgent> Agents;	// In spawn order, so FirstSample never decreases along the array
	TArray<FString> Strings;	// Paths and names, each once
	TArray<FReplayPointKey> Points;
	TArray<FReplayStepList> StepLists;
	TArray<FReplaySpawnerTimer> SpawnerTimers;	// In time order

	int32 CurrentSample = INDEX_NONE;
	TMap<FMassEntityHandle, int32> AgentOfHandle;
	TMap<FString, int32> StringIndex;
	TMap<FReplayPointKey, int32> PointIndex;
};
