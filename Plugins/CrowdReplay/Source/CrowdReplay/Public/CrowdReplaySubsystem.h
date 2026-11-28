#pragma once

#include "CoreMinimal.h"
#include "CrowdReplayTypes.h"
#include "ReplayAgentTrack.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdReplaySubsystem.generated.h"

class AActor;
class AReplayPreviewActor;
class UCrowdPersonalityLibrary;
class UCrowdPersonalityProfile;
class UMassEntityConfigAsset;
struct FMassEntityManager;
struct FTransformFragment;

namespace CrowdReplay {
	/**
	 * The personality profile a recorded agent gets back (FReplayAgent::ProfileRef, ProfileNameRef, ProfileColor): the
	 * shared personality with that id, even renamed since; for one deleted since (or from another session's file),
	 * a stand-in with the recorded name and colour. A Ref that isn't an id is a PP_* asset's path (older files, or an
	 * asset a level's spawner held): the shared copy of it, else the asset. An empty Ref: none (the neutral personality).
	 */
	CROWDREPLAY_API const UCrowdPersonalityProfile* ResolveRecordedProfile(UCrowdPersonalityLibrary& Library, const FString& Ref,
		const FString& Name, const FLinearColor& Color);
}

/**
 * Records the simulation and lets the user go back in time on a timeline.
 *
 * - Recording: while the game runs, every agent's pose is sampled (UCrowdReplaySettings::AgentSampleRate) together with
 *   what it's doing; other parts of the world (the layout editor's objects and gate counts) are tracks registered with
 *   RegisterTrack. Paused time isn't recorded: the time axis is FReplayClock.
 * - Scrubbing (BeginScrub / Seek): the game is paused, the live crowd hidden and the recorded crowd drawn by an
 *   AReplayPreviewActor at the head; the tracks put the world as it was (e.g. the layout, the heatmaps). Letting go
 *   of the head (SettleSeek) lets the tracks rebuild what's too slow for every frame of a drag.
 * - Playback (StartPlayback): while scrubbing, the head moves on by itself at the simulation speed.
 * - PlayFromHead: the moment at the head becomes the live simulation (agents made again from the recording, spawner
 *   timers put back). The recording after it is kept: a guided run simulates on but follows it (agents born and gone
 *   as recorded, pulled towards their recorded positions, made again when their steps differ, the layout as recorded)
 *   up to its end, then hands over to a free run that records on. If the layout was edited at the head, or is edited
 *   during the guided run, the rest of the recording no longer applies and is dropped. ReturnToLive goes back to the
 *   end instead.
 * - Replay files (.ccreplay): SaveToFile / LoadFromFile. Loading one shows it scrubbed at its end.
 *
 * - Markers: spans of the timeline pointed out by other features (SetMarkers), each source owning its own list.
 *   They aren't saved in files; a source recomputes them when GetRecordingRevision changes (a new recording) and
 *   drops what it measured from samples trimmed or cut off (see GetRecordingRevision).
 *
 * The simulation isn't deterministic, so a past moment is rebuilt from what was recorded, not simulated again. What
 * isn't recorded starts afresh on resume: wait and linger times, paths (planned again), avoidance.
 */
UCLASS()
class CROWDREPLAY_API UCrowdReplaySubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	static UCrowdReplaySubsystem* Get(const UWorld* World);

	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableWhenPaused() const override { return true; }

	/** Adds a track to the recording, started from now. Tracks are recorded, sought and saved in the order they're added. */
	void RegisterTrack(const TSharedRef<IReplayTrack>& Track);
	void UnregisterTrack(const TSharedRef<IReplayTrack>& Track);

	/** Starts a new, empty recording from now (Restart Simulation, a layout loaded). Leaves scrubbing first, without seeking. */
	void ResetRecording();

	/** The timeline shows the past: the game is paused and the live crowd hidden */
	bool IsScrubbing() const { return bScrubbing; }

	/** Oldest moment kept, and the last recorded one */
	double GetStartTime() const { return StartTime; }
	double GetEndTime() const { return EndTime; }

	/** The moment shown: the scrubbed one, the live one during a guided run, or the end while live */
	double GetHeadTime() const;

	/** Now on the replay's time axis */
	double GetSimTimeNow() const;

	const FReplayClock& GetClock() const { return Clock; }
	const FReplayAgentTrack& GetAgentTrack() const { return AgentTrack; }

	/**
	 * A new actor that draws recorded agents with the agents' own mesh (AReplayPreviewActor::ShowAgents), transient and
	 * owned by the caller, e.g. for a picture of a past moment. bWithPreviewMaterial: tinted like the scrubbed crowd
	 * (UCrowdReplaySettings::PreviewMaterial) instead of the agents' own materials.
	 */
	AReplayPreviewActor* SpawnPreviewActor(bool bWithPreviewMaterial);

	/**
	 * Adds to Out every actor that draws a crowd: the live Mass agents' visualizers (hidden while scrubbing) and every
	 * AReplayPreviewActor (the scrubbed crowd, and those made with SpawnPreviewActor) but Except. E.g. to leave every
	 * crowd but one's own out of a scene capture.
	 */
	void GetCrowdDrawingActors(TArray<AActor*>& Out, const AActor* Except = nullptr) const;

	/** Pauses, records this moment, hides the live crowd and shows the recorded one. Seek calls it if needed. */
	void BeginScrub();

	/** Shows the moment Time (clamped to the recording): the recorded crowd and every track. */
	void Seek(double Time);

	/** After a drag: every track settles at the head (IReplayTrack::Settle, e.g. the heatmaps' cumulative map). */
	void SettleSeek();

	/**
	 * Plays the recording: the head moves on by itself at the simulation speed (UCrowdSimulationSubsystem::GetSpeed) in
	 * real time, and stops at the end. Starts scrubbing, from the start if the head is at the end; nothing if nothing is
	 * recorded. Leaving the past (Run from Here, Live, a new recording) stops it.
	 * Every frame is a seek, which puts the layout back as recorded: anything that edits the layout must stop it first.
	 */
	void StartPlayback();

	/** bSettleTracks: settle the tracks at the head (SettleSeek; not when a drag of the head follows, which does) */
	void StopPlayback(bool bSettleTracks = true);

	bool IsPlayingBack() const { return bPlayingBack; }

	/**
	 * One frame of playback, RealSeconds long (at most MaxPlaybackStep, so a slow frame doesn't skip ahead): the head
	 * moves on by that times the speed, stopping at the end. Tick calls it while paused; public for tests.
	 */
	void AdvancePlayback(double RealSeconds);

	static constexpr double MaxPlaybackStep = 0.1;

	/**
	 * Resumes the simulation from the head and unpauses. The past moment becomes live; the recording after it is
	 * followed as a guided run (IsGuiding) up to its end, or dropped if the layout was edited at the head.
	 */
	bool PlayFromHead(FString& OutMessage);

	/** A guided run is on: the live crowd follows the recording after Run from Here until the recording's end */
	bool IsGuiding() const { return bGuiding; }

	/**
	 * A guided run is about to seek the tracks to a moment whose layout differs (an edit recorded then): objects may be
	 * moved, deleted or made again, so the editor drops its selection first
	 */
	FSimpleMulticastDelegate OnGuidedLayoutChanging;

	/**
	 * The recording after OldEnd's cut point was dropped (Run from Here after an edit, or an edit during a guided run):
	 * it now ends at NewEnd. For the editor to say so; not fired by Restart or loading a replay
	 */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnRecordingCut, double /*OldEnd*/, double /*NewEnd*/);
	FOnRecordingCut OnRecordingCut;

	/** Run from Here can follow the rest of the recording: there is some, and nothing was edited at the head (else it's dropped) */
	bool CanKeepFuture() const;

	/**
	 * One frame of a guided run, DeltaSeconds of simulation: the layout follows the recording (or the run ends if it was
	 * edited), agents are born, removed, pulled or made again as recorded, and at the recording's end the free run takes
	 * over. Tick calls it while running; public for tests. Nothing while Mass is processing.
	 */
	void AdvanceGuidedRun(float DeltaSeconds);

	/** Back to the end of the recording, still paused. */
	bool ReturnToLive(FString& OutMessage);

	/** What the last seek couldn't restore, for the UI. Empty if it all worked. */
	FString GetSeekWarning() const;

	// Replay files

	static const TCHAR* const FileExtension;

	/**
	 * Folder replays are saved in: <Project>/Saved/Replays in the editor, %LOCALAPPDATA%/CrowdCrush/Replays in the game
	 * (next to the user's layouts and project list; the app folder name must match FProjectFiles' and FLayoutSaveLoad's).
	 */
	static FString GetReplayDirectory();

	/** Tests only: GetReplayDirectory returns Directory instead, until this is called again with an empty one. */
	static void SetReplayDirectoryOverride(const FString& Directory);

	/** The name as used for the file (characters not allowed in file names removed) */
	static FString CleanReplayName(const FString& Name);

	static FString GetReplayFilePath(const FString& Name);

	/** Names (without the extension) of the replays in GetReplayDirectory, sorted */
	static TArray<FString> FindSavedReplays();

	bool SaveToFile(const FString& FilePath, FString& OutMessage) const;

	/**
	 * Replaces the recording with the file's and shows it scrubbed at its end; the live crowd is removed. The whole file
	 * is read and checked first: a file that can't be loaded changes nothing.
	 */
	bool LoadFromFile(const FString& FilePath, FString& OutMessage);

	/** Format of a file's payload (the recording's header); a newer one is refused. Bump it when that header changes. */
	static constexpr int32 RecordingVersion = 1;

	// Timeline markers

	/** Replaces Source's markers (the others' stay); nothing if they're the same. The timeline reads them every frame (GetMarkers). */
	void SetMarkers(FName Source, TArray<FReplayTimelineMarker>&& Markers);

	/** Removes Source's markers, if it has any */
	void ClearMarkers(FName Source);

	/** Every source's markers. Not cleared by a new recording: sources recompute theirs from GetRecordingRevision. */
	const TMap<FName, TArray<FReplayTimelineMarker>>& GetMarkers() const { return Markers; }

	/**
	 * Goes up only when the whole recording is replaced (ResetRecording: Restart, a layout loaded; a replay file loaded):
	 * everything computed from it is stale then.
	 *
	 * The recording is also shortened without a new revision, but what remains of it is unchanged: each sample keeps its
	 * index (GetAgentTrack().GetSampleTime) and what was recorded at it.
	 * - Trimmed at the cap (MaxRecordedMinutes): samples before GetAgentTrack().GetBaseSample() are gone.
	 * - Cut (Run from Here after an edit at the head, the end of a guided run): samples after the cut are gone and the
	 *   recording goes on from the cut, so the indices after it are used again for new samples, at other times (the
	 *   first one may be a new sample at the cut time itself). Samples at or before the cut are unchanged.
	 * A source that measured samples up to index N detects a cut by GetEndSample() <= N, or by GetSampleTime(N) differing
	 * from the time it saw there; it then drops what it measured after the last sample whose time still matches.
	 */
	uint32 GetRecordingRevision() const { return RecordingRevision; }

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** One frame of recording; bForce samples now, whatever the rate */
	void Record(float DeltaTime, bool bForce);

	/** Adds a sample of every agent; false if Mass couldn't be read (mid-processing) */
	bool SampleAgents(double Time);

	/** Drops the oldest part of the recording beyond UCrowdReplaySettings::MaxRecordedMinutes */
	void TrimToCap();

	/**
	 * The live simulation becomes the head moment. The game stays paused or not as it is. bKeepFuture: the recording
	 * after it stays and a guided run starts; otherwise it's dropped.
	 */
	bool RestoreAtHead(FString& OutMessage, bool bKeepFuture);

	/** Every track is as recorded at Time (nothing edited since it was put so) */
	bool TracksMatchRecordingAt(double Time) const;

	/**
	 * The recording ends at Time and records on from there: what came after is dropped, and the resumed agents (from
	 * GetAgentsAt(Time), before this) are recorded on from these entities (unset: that agent didn't go on). Samples at or
	 * before Time are left as they are, so the revision stays (see GetRecordingRevision).
	 */
	void BranchRecordingAt(double Time, TConstArrayView<FReplayAgentAtTime> Resumed, TConstArrayView<FMassEntityHandle> Handles);

	/**
	 * Every spawner's batch timer and random stream as recorded at the last sample at or before Time, its timer run on
	 * to Now (simulation time)
	 */
	void RestoreSpawnerTimers(double Time, double Now);

	/**
	 * Makes these recorded agents again, as their spawners made them, with their recorded pose and state.
	 * Handles: one per agent, unset for one not made (on its End step, or its spawner or steps gone: counted in Lost).
	 * Returns how many were made.
	 */
	int32 SpawnRecordedAgents(TConstArrayView<FReplayAgentAtTime> Resumed, TArray<FMassEntityHandle>& Handles, int32& Lost);

	/** One frame of a guided run's crowd: the live agents brought towards the recorded ones at Time */
	void CorrectAgents(double Time, float DeltaSeconds);

	struct FGuidedAgent;

	/** What a guided run does with a live agent this frame */
	enum class EGuidedFix : uint8 {
		None,
		Pull,	// Towards its recorded position (OutTransform, OutError)
		Make,	// Made again as recorded (too far off, or differing from the recording longer than GuidedStateGrace)
	};

	/** Compares a live agent with the recorded one at Time; starts or clears its mismatch clock */
	EGuidedFix ClassifyGuidedAgent(FMassEntityManager& EntityManager, const FReplayAgentAtTime& At, FGuidedAgent& Live, double Time,
		FTransformFragment*& OutTransform, FVector& OutError);

	/** Forgets the guided agents whose recorded index isn't in Kept; their live entities go in OutLive */
	void TakeGuidedAgentsNotIn(const TSet<int32>& Kept, TArray<FMassEntityHandle>& OutLive);

	/** Makes these recorded agents and follows them as guided agents */
	void MakeGuidedAgents(TConstArrayView<FReplayAgentAtTime> ToMake);

	/** Destroys these entities, and waypoints forget them */
	void DestroyAgents(TConstArrayView<FMassEntityHandle> Handles);

	/** A guided run becomes a free run at Time: the recording ends there and records on from the live crowd */
	void FinishGuidedRun(double Time);

	/** Leaves a guided run without touching the recording (spawning released) */
	void StopGuiding();

	/** The timeline no longer shows the past (nor plays it) */
	void StopScrubbing() { bScrubbing = bPlayingBack = false; }

	/** Destroys every spawner agent (entities with steps). False if Mass is processing (nothing is destroyed then). */
	bool DestroyLiveCrowd();

	void SetLiveCrowdHidden(bool bHidden);
	void EnsurePreview();
	void DestroyPreview();
	void UpdatePreview();

	/** The entity config of a recorded agent: its spawner's, or loaded by path */
	UMassEntityConfigAsset* ResolveConfig(const FReplayAgent& Agent);

	/** The waypoint or spawner a recorded point names, if it's in the world now. Cached while ResolvedPoints is in use. */
	AActor* ResolvePoint(int32 PointRef);

	FReplayClock Clock;
	FReplayAgentTrack AgentTrack;
	TArray<TSharedRef<IReplayTrack>> Tracks;

	double StartTime = 0.0;
	double EndTime = 0.0;
	double HeadTime = 0.0;

	/** See GetRecordingRevision: bumped by ResetRecording and LoadFromFile only */
	uint32 RecordingRevision = 0;

	/** Timeline markers by source (SetMarkers) */
	TMap<FName, TArray<FReplayTimelineMarker>> Markers;

	float TimeSinceSample = 0.f;
	bool bScrubbing = false;

	/** StartPlayback: the head moves on every frame. Only while scrubbing: StopScrubbing clears both. */
	bool bPlayingBack = false;

	/**
	 * The live crowd was replaced (a resume): the preview stays and the crowd hidden until Mass has drawn the new agents,
	 * i.e. a frame after the first frame seen unpaused (UnhideAfterFrame, 0 until that frame is seen).
	 */
	bool bUnhideOnPlay = false;
	uint64 UnhideAfterFrame = 0;

	/** The hidden live crowd isn't the recording's end any more (a replay file loaded, or a seek removed spawners or
	 *  waypoints): going back to the end makes the crowd again from the recording */
	bool bLiveCrowdStale = false;

	/** A recorded agent's live entity during a guided run */
	struct FGuidedAgent {
		FMassEntityHandle Handle;
		/** Since when (simulation time) it has differed from the recording; negative while it doesn't */
		double MismatchSince = -1.0;
		/** Couldn't be made (End step, spawner or steps gone): not tried again */
		bool bNotMade = false;
	};

	/** A guided run is on (see the class comment) */
	bool bGuiding = false;

	/** Guided run: recorded agent index -> its live entity */
	TMap<int32, FGuidedAgent> GuidedAgents;

	/** Guided run: the moment the tracks were last sought to, and the simulation time since */
	double FollowTime = 0.0;
	float TimeSinceFollow = 0.f;

	/** Recorded points resolved to actors during one restore (LoadObject per agent would be slow) */
	TMap<int32, TWeakObjectPtr<AActor>> ResolvedPoints;

	/** Agents at the head, refreshed by Seek */
	TArray<FReplayAgentAtTime> AgentsAtHead;

	UPROPERTY(Transient)
	TObjectPtr<AReplayPreviewActor> Preview;

	static FString ReplayDirectoryOverride;
};
