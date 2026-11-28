#pragma once

#include "CoreMinimal.h"
#include "SpawnerWaypoint.h"

/**
 * The replay's time axis: simulation seconds since the recording started. It is world time minus Offset, so it stands
 * still while the game is paused. Resuming from a past moment rebases it, so the recording carries on from there.
 */
struct FReplayClock {
	double Offset = 0.0;

	double WorldToSim(double WorldTime) const { return WorldTime - Offset; }
	double SimToWorld(double SimTime) const { return SimTime + Offset; }

	/** From now on, world time WorldNow is SimTime on the timeline */
	void RebaseAt(double WorldNow, double SimTime) { Offset = WorldNow - SimTime; }
};

/**
 * An agent's position and heading in 8 bytes: 2 cm steps from the recording's origin (about +-655 m on each axis;
 * further is clamped) and the yaw in 65536 steps.
 */
struct CROWDREPLAY_API FReplayPose {
	int16 X = 0;
	int16 Y = 0;
	int16 Z = 0;
	uint16 Yaw = 0;

	/** Size of one step, cm */
	static constexpr double Unit = 2.0;

	static FReplayPose Encode(const FVector& Location, double YawDegrees, const FVector& Origin);
	FVector GetLocation(const FVector& Origin) const;
	/** Degrees, 0..360 */
	double GetYaw() const;

	/** Between A (Alpha 0) and B (Alpha 1); the yaw turns the short way round */
	static void Lerp(const FReplayPose& A, const FReplayPose& B, double Alpha, const FVector& Origin, FVector& OutLocation, double& OutYaw);

	bool operator==(const FReplayPose& Other) const { return X == Other.X && Y == Other.Y && Z == Other.Z && Yaw == Other.Yaw; }

	friend FArchive& operator<<(FArchive& Ar, FReplayPose& Pose) {
		return Ar << Pose.X << Pose.Y << Pose.Z << Pose.Yaw;
	}
};

/** Reading and writing replay files safely: a damaged or foreign file sets the archive's error instead of crashing. */
namespace ReplayArchive {
	/**
	 * Writes or reads Array's length and elements (SerializeElement for each). On load the length must fit in the bytes
	 * left, at MinElementBytes per element, or the archive is set to error and Array emptied: a damaged count can't make
	 * it allocate gigabytes.
	 */
	template <typename ElementType, typename FunctionType>
	void SerializeArray(FArchive& Ar, TArray<ElementType>& Array, int64 MinElementBytes, FunctionType&& SerializeElement) {
		int32 Num = Array.Num();
		Ar << Num;
		if (Ar.IsLoading()) {
			const int64 BytesLeft = Ar.TotalSize() - Ar.Tell();
			if (Ar.IsError() || Num < 0 || int64(Num) * FMath::Max<int64>(MinElementBytes, 1) > BytesLeft) {
				Ar.SetError();
				Array.Reset();
				return;
			}
			Array.SetNum(Num);
		}
		for (ElementType& Element : Array) {
			SerializeElement(Ar, Element);
			if (Ar.IsError()) {
				return;
			}
		}
	}

	template <typename ElementType>
	void SerializeArray(FArchive& Ar, TArray<ElementType>& Array, int64 MinElementBytes) {
		SerializeArray(Ar, Array, MinElementBytes, [](FArchive& InAr, ElementType& Element) { InAr << Element; });
	}

	/** Writes CurrentVersion, or reads a version and sets the archive's error if it's newer than CurrentVersion (a newer build's file) */
	CROWDREPLAY_API int32 SerializeVersion(FArchive& Ar, int32 CurrentVersion);

	/** Writes or reads a list of steps by path (FReplayStepList, FLayoutObjectState::Serialize): the one place their fields are listed */
	CROWDREPLAY_API void SerializeSteps(FArchive& Ar, TArray<FControllerEntryPaths>& Steps);
}

/** A spawner's steps as its agents got them (FControllerStorageFragment), by path: see FControllerEntryPaths. */
struct CROWDREPLAY_API FReplayStepList {
	TArray<FControllerEntryPaths> Steps;

	static FReplayStepList FromEntries(TConstArrayView<FControllerEntry> Entries);

	/** The steps back as entries. Returns false if a step type can't be found any more (that step is left out). */
	bool ToEntries(TArray<FControllerEntry>& OutEntries) const;

	bool operator==(const FReplayStepList& Other) const { return Steps == Other.Steps; }

	friend CROWDREPLAY_API FArchive& operator<<(FArchive& Ar, FReplayStepList& List);
};

/**
 * Part of a recording kept outside the agent track, e.g. the layout editor's objects. Registered with
 * UCrowdReplaySubsystem, which calls it in step with the agents. Times are on the replay's time axis (FReplayClock).
 */
class CROWDREPLAY_API IReplayTrack {
public:
	virtual ~IReplayTrack() = default;

	/** Names the track's section in replay files. Unique per track type. */
	virtual FName GetTrackName() const = 0;

	/** Tracks seek, record and save in ascending order (ties in the order they were added). A track that shows state other tracks can make or destroy (the lifts: the layout track may re-create a lift) goes after them */
	virtual int32 GetOrder() const { return 0; }

	/** A replay file was loaded that has no section for this track (made before it existed): forget what it held, which belongs to the run before the file */
	virtual void OnLoadedWithoutSection() {}

	/** A new recording starts at Time: forget everything and take the world as it is now. */
	virtual void Reset(double Time) = 0;

	/** Called every unpaused frame while live; record what changed (throttling is up to the track). bForce: record now, unthrottled. */
	virtual void Record(double Time, float DeltaTime, bool bForce) = 0;

	/**
	 * Make the world look as it did at Time. Usually the game is paused; a run that follows the recording (Run from
	 * Here) also seeks while running, every LayoutSampleInterval.
	 */
	virtual void Seek(double Time) = 0;

	/**
	 * True if the world is as recorded at Time (as after Seek(Time)): false once the user changed something the
	 * recording after Time didn't have, which makes the rest of the recording no longer apply.
	 */
	virtual bool MatchesRecordingAt(double Time) const { return true; }

	/** Time becomes the end of the recording: drop what came after, and record changes from the world as it is now. */
	virtual void Truncate(double Time) = 0;

	/** The recording is capped: drop history before Time (the state at Time must still be known). */
	virtual void TrimBefore(double Time) = 0;

	/**
	 * Saves or loads the whole track (a replay file's section). A load that fails (Ar.IsError) must leave the track as it
	 * was. Check versions with ReplayArchive::SerializeVersion.
	 */
	virtual void Serialize(FArchive& Ar) = 0;

	/** True if Bytes (a section saved by Serialize) can be loaded. Checked for every track before a file replaces anything. */
	virtual bool CanLoad(const TArray<uint8>& Bytes) const = 0;

	/**
	 * True if a seek since the last Reset or Truncate removed or replaced actors the live crowd depends on (spawners,
	 * waypoints): the hidden live crowd is then no longer what it was, and going back to the end rebuilds it from the recording.
	 */
	virtual bool HasSeekDisturbedSimulation() const { return false; }

	/** Something the last Seek couldn't restore, for the UI (empty if it all worked). */
	virtual FString GetSeekWarning() const { return FString(); }

	/**
	 * Scrubbing starts: the game is paused and Seeks follow. LiveTime is the moment the world shows now; bLiveIsRecordedEnd
	 * is false when that isn't the recording's end (a guided run was live), so what the track shows of the end may be stale.
	 */
	virtual void BeginScrub(double LiveTime, bool bLiveIsRecordedEnd) {}

	/**
	 * The recording was replaced by a file (after Serialize loaded this track's part, while scrubbing): anything derived
	 * from the recording or from the world as it was is stale. Seek and Settle at the file's end follow.
	 */
	virtual void OnRecordingReplaced() {}

	/**
	 * The head stays at Time (a drag let go, playback stopped, a resume or Live): rebuild what is too slow for every
	 * frame of a drag (e.g. the cumulative heatmaps). Called while scrubbing, after Seek(Time).
	 */
	virtual void Settle(double Time) {}
};

/** A span of the timeline to point out (e.g. congestion), set by whatever finds it (UCrowdReplaySubsystem::SetMarkers) */
struct FReplayTimelineMarker {
	double Start = 0.0;
	double End = 0.0;
	FString Label;
	FLinearColor Color = FLinearColor::Red;
	TOptional<FVector> Focus;	// Where to look, if anywhere
	TOptional<double> FocusTime;	// The moment to show, if any (e.g. the worst moment of the span), for a picture of it

	/** Every field the same (the label case-sensitively) */
	bool operator==(const FReplayTimelineMarker& Other) const {
		return Start == Other.Start && End == Other.End && Label.Equals(Other.Label, ESearchCase::CaseSensitive) && Color == Other.Color
			&& Focus == Other.Focus && FocusTime == Other.FocusTime;
	}
};
