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
 * the worst cell's level of service (FFruinScale::GetLevelValue) is kept, and for each congestion level shown (D, E, F,
 * filtered by the ticked levels) the stretches where it stays at or above that level for at least
 * UCrowdHeatmapSettings::MinCongestionSeconds become markers in the level's LOS colour (source MarkerSource), focused on
 * that cell. A level's stretches lie inside the milder levels' ones; markers are set mildest level first, so the
 * timeline draws the worse over the milder.
 *
 * Measured samples are kept as long as the recording keeps them: a trim of the oldest (the cap) drops the ones before the
 * track's base sample, a cut (Run from Here after an edit, the end of a guided run) the ones after it. Everything is
 * measured again only when the recording is replaced (GetRecordingRevision: reset, file loaded) or a heatmap's area,
 * cell size or set-up (levels, area boxes, Fruin tables: ADensityHeatmap::GetSetupRevision) changes; the markers shown
 * stay until that has caught up. A filter change only scans again. Without a heatmap nothing is measured (layout levels
 * get one from URuntimeHeatmapSubsystem).
 */
UCLASS()
class LAYOUTEDITOR_API UCongestionMarkerSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	/** The markers' source in UCrowdReplaySubsystem::GetMarkers */
	static const FName MarkerSource;

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** A replay file loaded while paused gets its markers too */
	virtual bool IsTickableWhenPaused() const override { return true; }

	/** The congestion levels marked, mildest first (the order their markers are set and drawn in) */
	static constexpr ECongestionLevel Levels[] = { ECongestionLevel::D, ECongestionLevel::E, ECongestionLevel::F };

	/**
	 * The filter: only ticked levels are marked; with none ticked (cleared, the start) every level is. Kept for the
	 * session only.
	 */
	void SetLevelTicked(ECongestionLevel Level, bool bTicked);
	bool IsLevelTicked(ECongestionLevel Level) const { return (TickedLevels & LevelBit(Level)) != 0; }
	void ClearLevelFilter();
	bool IsFilterCleared() const { return TickedLevels == 0; }

	/** Marked: ticked, or nothing is */
	bool IsLevelShown(ECongestionLevel Level) const { return IsFilterCleared() || IsLevelTicked(Level); }

	/** The level of each marker last set on the replay (same order), for tools */
	TConstArrayView<ECongestionLevel> GetMarkerLevels() const { return MarkerLevels; }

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

	/** Markers from Samples at every level shown, set on the replay if they differ from what it has */
	void Rescan(UCrowdReplaySubsystem& Replay);

	/** Scans again after a filter change, unless everything is being measured again (that scan uses the new filter) */
	void OnFilterChanged();

	static uint8 LevelBit(ECongestionLevel Level) { return uint8(1u << uint8(Level)); }

	/** LevelBit of each ticked level; 0: the filter is cleared */
	uint8 TickedLevels = 0;

	TArray<ECongestionLevel> MarkerLevels;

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
