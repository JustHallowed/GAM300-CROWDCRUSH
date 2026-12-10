#pragma once

#include "CoreMinimal.h"
#include "CrowdReportTypes.h"

/**
 * Builds an FCrowdReport from a replay recording: one pass over its samples (FReplayAgentTrack::ForEachSamplePositions),
 * each sample measured with every heatmap region's probe (and every area's), then the problem areas from
 * FDensityBreachScanner over the per-sample peaks, then one walk over every recorded agent for journeys and gate
 * crossings. No world: the input's probes are already configured.
 *
 * Measuring can be spread over frames: Begin, then Step(MaxSeconds) each tick until it returns true (as
 * UCongestionMarkerSubsystem::Update does); both the samples and the agents are measured a chunk at a time. Build does
 * it all at once.
 */
class CROWDREPORT_API FCrowdReportBuilder {
public:
	/** Starts a build (any build in progress is dropped). The input's Track must stay valid and unchanged until IsDone. */
	void Begin(FCrowdReportInput Input);

	/**
	 * Measures until done or MaxSeconds (real seconds) have passed (0: no limit; checked every few dozen samples or
	 * agents). Returns true once the report is finished. Any non-empty recording gives a valid report (journeys need
	 * nothing else); without a recording bValid is false.
	 */
	bool Step(double MaxSeconds = 0.0);

	bool IsBuilding() const;
	bool IsDone() const;

	/** 0..1, how much of the recording (its samples, then its agents) has been measured */
	float GetProgress() const;

	/** The finished report (valid once IsDone) */
	const FCrowdReport& GetReport() const;

	/** Begin + Step until done */
	static FCrowdReport Build(FCrowdReportInput Input);

	/**
	 * Only §18's journeys (spawn to despawn, per route) of Track, at once: one walk over the agents' poses, none of the density pass over
	 * every sample that Build makes even with no heatmap regions. For a quick look at outcomes (the layout agent's get_metrics)
	 */
	static FCrowdReportJourneys BuildJourneys(const FReplayAgentTrack& Track, const FCrowdReportParams& Params);

private:
	// Implementation state (CrowdReportBuilder.cpp)
	struct FState;
	TSharedPtr<FState> State;
	FCrowdReport Report;
	bool bDone = false;
};
