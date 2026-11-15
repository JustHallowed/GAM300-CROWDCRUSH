#pragma once

#include "CoreMinimal.h"
#include "CrowdReplayTypes.h"
#include "ReplayAgentTrack.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdReplaySubsystem.generated.h"

class AReplayPreviewActor;
class UMassEntityConfigAsset;
struct FMassEntityManager;

/**
 * Records the simulation and lets the user go back in time on a timeline.
 *
 * - Recording: while the game runs, every agent's pose is sampled (UCrowdReplaySettings::AgentSampleRate) together with
 *   what it's doing; other parts of the world (the layout editor's objects and gate counts) are tracks registered with
 *   RegisterTrack. Paused time isn't recorded: the time axis is FReplayClock.
 * - Scrubbing (BeginScrub / Seek): the game is paused, the live crowd hidden and the recorded crowd drawn by an
 *   AReplayPreviewActor at the head; the tracks put the world as it was. The heatmaps show that moment too.
 * - PlayFromHead: the moment at the head becomes the live simulation (agents made again from the recording, spawner
 *   timers put back) and the recording after it is dropped. ReturnToLive goes back to the end instead.
 * - Replay files (.ccreplay): SaveToFile / LoadFromFile. Loading one shows it scrubbed at its end.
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

	/** The moment shown: the scrubbed one, or the end while live */
	double GetHeadTime() const { return bScrubbing ? HeadTime : EndTime; }

	/** Now on the replay's time axis */
	double GetSimTimeNow() const;

	const FReplayClock& GetClock() const { return Clock; }
	const FReplayAgentTrack& GetAgentTrack() const { return AgentTrack; }

	/** Pauses, records this moment, hides the live crowd and shows the recorded one. Seek calls it if needed. */
	void BeginScrub();

	/** Shows the moment Time (clamped to the recording): the recorded crowd, every track, the heatmaps' live map. */
	void Seek(double Time);

	/** After a drag: the heatmaps' cumulative map from the start up to the head (too slow for every frame of a drag). */
	void SettleSeek();

	/** Resumes the simulation from the head: the past moment becomes live and the recording after it is dropped. Unpauses. */
	bool PlayFromHead(FString& OutMessage);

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

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** One frame of recording; bForce samples now, whatever the rate */
	void Record(float DeltaTime, bool bForce);

	/** Adds a sample of every agent; false if Mass couldn't be read (mid-processing) */
	bool SampleAgents(double Time);

	/** Drops the oldest part of the recording beyond UCrowdReplaySettings::MaxRecordedMinutes */
	void TrimToCap();

	/** The live simulation becomes the head moment. The game stays paused or not as it is. */
	bool RestoreAtHead(FString& OutMessage);

	/** Destroys every spawner agent (entities with steps). False if Mass is processing (nothing is destroyed then). */
	bool DestroyLiveCrowd();

	/** The cumulative heatmaps from the start up to Time, and their live map at Time */
	void ReplayHeatmaps(double Time);

	/** The heatmaps' live map shows these agents (the cumulative map is left alone) */
	void ShowHeatmapsOf(TConstArrayView<FReplayAgentAtTime> AgentsShown);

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

	/** Head time the cumulative heatmaps were last rebuilt for */
	double HeatmapTime = -1.0;

	float TimeSinceSample = 0.f;
	bool bScrubbing = false;

	/**
	 * The live crowd was replaced (a resume): the preview stays and the crowd hidden until Mass has drawn the new agents,
	 * i.e. a frame after the first frame seen unpaused (UnhideAfterFrame, 0 until that frame is seen).
	 */
	bool bUnhideOnPlay = false;
	uint64 UnhideAfterFrame = 0;

	/** The hidden live crowd isn't the recording's end any more (a replay file loaded, or a seek removed spawners or
	 *  waypoints): going back to the end makes the crowd again from the recording */
	bool bLiveCrowdStale = false;

	/** Recorded points resolved to actors during one restore (LoadObject per agent would be slow) */
	TMap<int32, TWeakObjectPtr<AActor>> ResolvedPoints;

	/** Agents at the head, refreshed by Seek */
	TArray<FReplayAgentAtTime> AgentsAtHead;

	UPROPERTY(Transient)
	TObjectPtr<AReplayPreviewActor> Preview;

	static FString ReplayDirectoryOverride;
};
