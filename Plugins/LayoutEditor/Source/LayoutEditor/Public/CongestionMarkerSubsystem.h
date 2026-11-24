#pragma once
#include "CoreMinimal.h"
#include "CrowdHeatmapSettings.h"
#include "CrowdReplayTypes.h"
#include "DensityProbe.h"
#include "Subsystems/WorldSubsystem.h"
#include "CongestionMarkerSubsystem.generated.h"

class ADensityHeatmap;
class FReplayAgentTrack;
class UCrowdReplaySubsystem;

/**
 * Congestion markers on the replay timeline: the glue between the density probe (CrowdHeatmap) and the timeline markers
 * (CrowdReplay). Every recorded agent sample is measured once with the probes of every ADensityHeatmap in the world (one
 * per level, FDensityProbe::FromHeatmapLevels), each cell judged by its kind of area's Fruin table (the heatmap's Scales):
 * the worst cell's level of service (FFruinScale::GetLevelValue) is kept, and the stretches where it stays at or above
 * the congestion level for at least UCrowdHeatmapSettings::MinCongestionSeconds become red markers (source
 * MarkerSource), focused on that cell.
 *
 * Measured samples are kept as long as the recording keeps them: a trim of the oldest (the cap) drops the ones before the
 * track's base sample, a cut (Run from Here after an edit, the end of a guided run) the ones after it. Everything is
 * measured again only when the recording is replaced (GetRecordingRevision: reset, file loaded) or a heatmap's area,
 * cell size or set-up (levels, area boxes, Fruin tables: ADensityHeatmap::GetSetupRevision) changes; the markers shown stay until that has caught up. A level change only scans again. Samples are
 * measured even while the level is Off, so switching back is instant. Without a heatmap nothing is measured (layout
 * levels get one from URuntimeHeatmapSubsystem).
 */
UCLASS()
class LAYOUTEDITOR_API UCongestionMarkerSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	/** The markers' source in UCrowdReplaySubsystem::GetMarkers */
	static const FName MarkerSource;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** A replay file loaded while paused gets its markers too */
	virtual bool IsTickableWhenPaused() const override { return true; }

	/** The density that counts as congestion (Off: no markers). Starts at the project setting; kept for the session only. */
	void SetCongestionLevel(ECongestionLevel Level);
	ECongestionLevel GetCongestionLevel() const { return CongestionLevel; }

	/**
	 * One tick's work: measures the samples recorded since the last call and updates the markers if they changed.
	 * MaxSeconds > 0 stops measuring once that long has passed (checked between chunks of at most MeasureChunkSamples
	 * samples, fewer when the heatmaps have many cells; the rest waits
	 * for the next call), so a long loaded recording doesn't stall a frame; 0 measures everything. Tick calls it; public
	 * for tests and tools.
	 */
	void Update(double MaxSeconds = 0.0);

	/** The worst cell at each measured sample (its level value as Peak, its density), in time order. For tests and tools. */
	TConstArrayView<FDensitySample> GetSamples() const { return Samples; }

	/** How many times everything was measured again from the start (recording replaced, heatmaps changed). For tests. */
	int32 GetFullMeasureCount() const { return FullMeasureCount; }

	/**
	 * The marker a previous / next button jumps to from the head at HeadTime: the latest (bForward false) or earliest
	 * (bForward true) marker whose landing, LeadSeconds before its start but not before StartTime, is before / after the
	 * head. Compared by landing, so right after jumping to a marker it isn't found again. Null if there is none.
	 */
	static const FReplayTimelineMarker* FindAdjacentMarker(TConstArrayView<FReplayTimelineMarker> Markers, double HeadTime,
		double LeadSeconds, double StartTime, bool bForward);

	/** Samples measured between two budget checks in Update, at most (fewer for heatmaps with many cells) */
	static constexpr int32 MeasureChunkSamples = 64;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** Makes the probes again if the heatmaps or their areas changed; true then */
	bool UpdateProbes();

	/** Drops measured samples the recording no longer has (trimmed off the front, cut off the end); true if any were */
	bool DropStaleSamples(const FReplayAgentTrack& Track);

	/** Measures samples [NextSample, the recording's end) in chunks, within MaxSeconds (0: no limit); true if any were added */
	bool MeasureNewSamples(const FReplayAgentTrack& Track, double MaxSeconds);

	/** Markers from Samples at the current level, set on the replay if they differ from what it has */
	void Rescan(UCrowdReplaySubsystem& Replay);

	ECongestionLevel CongestionLevel = ECongestionLevel::E;

	/** A heatmap measured: what its probes were made from, the probes (one per level) and its Fruin tables */
	struct FMeasuredHeatmap {
		TWeakObjectPtr<const ADensityHeatmap> Heatmap;
		FTransform AreaTransform;
		FVector Extent = FVector::ZeroVector;
		float CellSize = 0.f;
		uint32 SetupRevision = 0;
		TArray<FDensityLevelProbe> Probes;
		FFruinScales Scales;
	};
	TArray<FMeasuredHeatmap> Heatmaps;

	/** Samples[i] is the recorded sample FirstSample + i; NextSample is the first not measured yet */
	TArray<FDensitySample> Samples;
	int32 FirstSample = 0;
	int32 NextSample = 0;

	/** The replay's GetRecordingRevision the samples were measured from */
	uint32 MeasuredRevision = 0;
	bool bMeasuredAny = false;

	/** Measuring everything again: the markers shown are left alone until it has caught up */
	bool bFullMeasurePending = false;
	int32 FullMeasureCount = 0;
};
