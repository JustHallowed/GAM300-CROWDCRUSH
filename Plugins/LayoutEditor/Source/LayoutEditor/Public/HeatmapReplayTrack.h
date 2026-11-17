#pragma once

#include "CoreMinimal.h"
#include "CrowdReplayTypes.h"

class ADensityHeatmap;
class UCrowdReplaySubsystem;
struct FReplayAgentAtTime;

/**
 * The density heatmaps' part of a crowd replay (an IReplayTrack registered by ULayoutReplaySubsystem, after the layout
 * track). It records nothing of its own: every ADensityHeatmap in the world is redrawn from the recorded agents.
 *
 * - Seek: the live map shows the recorded agents at that moment (cheap, every frame of a drag).
 * - Settle: the cumulative map is rebuilt from the recording's start up to that moment (too slow for every frame), then
 *   the live map as in Seek. Skipped when it already shows that moment: at the start of scrubbing it shows the live end
 *   (BeginScrub; not after a guided run, nor after a replay file was loaded: OnRecordingReplaced), and the heatmaps'
 *   own cumulative map counts more than a rebuild could (pawns, the time trimmed off).
 */
class LAYOUTEDITOR_API FHeatmapReplayTrack : public IReplayTrack {
public:
	/** Format of Serialize (only a version: nothing is saved); a file with a newer one is refused */
	static constexpr int32 Version = 1;

	/** The cumulative map is rebuilt from samples at least this far apart (the heatmap's own default rate) */
	static constexpr double RebuildStep = 0.2;

	explicit FHeatmapReplayTrack(UWorld& InWorld);

	virtual FName GetTrackName() const override { return TEXT("Heatmaps"); }
	virtual void Reset(double Time) override;
	virtual void Record(double Time, float DeltaTime, bool bForce) override {}
	virtual void Seek(double Time) override;
	virtual void Truncate(double Time) override {}
	virtual void TrimBefore(double Time) override {}
	virtual void Serialize(FArchive& Ar) override;
	virtual bool CanLoad(const TArray<uint8>& Bytes) const override;
	virtual void BeginScrub(double LiveTime, bool bLiveIsRecordedEnd) override;
	virtual void OnRecordingReplaced() override;
	virtual void Settle(double Time) override;

	/** For tests: the head time the cumulative map was last rebuilt for (or shown live); negative if it's stale */
	double GetCumulativeTime() const { return CumulativeTime; }

private:
	UCrowdReplaySubsystem* GetReplay() const;

	/** The cumulative maps from the recording's start up to Time, and the live map at Time */
	void RebuildCumulative(const UCrowdReplaySubsystem& Replay, double Time);

	/** The live map shows these agents (the cumulative map is left alone) */
	void ShowAgents(TConstArrayView<FReplayAgentAtTime> Agents) const;

	TWeakObjectPtr<UWorld> World;

	/** See GetCumulativeTime */
	double CumulativeTime = -1.0;
};
