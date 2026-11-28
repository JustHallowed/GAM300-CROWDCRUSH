#pragma once

#include "CoreMinimal.h"
#include "CrowdLiftCabin.h"
#include "CrowdReplayTypes.h"

/**
 * The lifts' part of a crowd replay (an IReplayTrack UCrowdReplaySubsystem registers itself): every lift's cabin, where it is and what its doors
 * and the trip are doing, so a replay shows the cabin travelling, its doors opening and the arrows and call buttons lighting, with the recorded riders
 * in it (their poses are the agent track's). Without it the cabin stands where the live simulation left it while the riders ride a cabin that isn't there.
 *
 * - Record: every SampleInterval, if any cabin differs from the last sample (a resting cabin costs nothing). Lifts are told apart by where their
 *   cabin stands (the lift ids are made again whenever a lift is), so a recording applies to a lift that is still where it was.
 * - Seek: puts every cabin in the pose recorded at that moment (its height and the seconds into its phase eased between two samples); the lift
 *   actors show it on their next tick, even while the game is paused. The cabin then carries on from it when the simulation does: the riders that
 *   were aboard are placed where the lift lets them out (FReplayAgentState::bAboardLift), so the cabin runs empty.
 */
class CROWDREPLAY_API FLiftReplayTrack : public IReplayTrack {
public:
	/** Format of Serialize; a file with a newer one is refused */
	static constexpr int32 Version = 1;

	/** How far from a recorded cabin's place (cm) a lift's cabin is the same lift */
	static constexpr double SameLiftCm = 100.0;

	/** The recording's interval, seconds */
	static constexpr float SampleInterval = 0.1f;

	explicit FLiftReplayTrack(UWorld& InWorld);

	virtual FName GetTrackName() const override { return TEXT("Lifts"); }
	// After the layout track: its seek can re-create a lift, whose cabin is then put in its pose
	virtual int32 GetOrder() const override { return 100; }
	virtual void OnLoadedWithoutSection() override { Samples.Reset(); }
	virtual void Reset(double Time) override;
	virtual void Record(double Time, float DeltaTime, bool bForce) override;
	virtual void Seek(double Time) override;
	virtual void Truncate(double Time) override;
	virtual void TrimBefore(double Time) override;
	virtual void Serialize(FArchive& Ar) override;
	virtual bool CanLoad(const TArray<uint8>& Bytes) const override;

	/** One lift's cabin at a sample, by where it stands */
	struct FEntry {
		FVector3f Anchor = FVector3f::ZeroVector;
		CrowdLift::FCabinPose Pose;
	};

	struct FSample {
		double Time = 0.0;
		TArray<FEntry> Lifts;
	};

	int32 GetSampleCount() const { return Samples.Num(); }

	/** The cabins at Time: the last sample at or before it, with the one after it eased in (the first before any). Empty if nothing is recorded */
	TArray<FEntry> GetCabinsAt(double Time) const;

private:
	/** The cabins as they are now */
	void Collect(TArray<FEntry>& Out) const;

	/** Writes or reads Samples as they are, unchecked */
	void SerializeSamples(FArchive& Ar, TArray<FSample>& InOut) const;

	TWeakObjectPtr<UWorld> World;
	TArray<FSample> Samples;	// In time order
	float TimeSinceSample = 0.f;
};
