// The pedestrian flow analysis report's data: what goes into building one (FCrowdReportInput) and what comes out
// (FCrowdReport), one field group per section of the report. Pure data: no world, no actors. Every density in it is
// measured with FDensityProbe over positions recorded by the replay (FReplayAgentTrack).

#pragma once

#include "CoreMinimal.h"
#include "CrowdHeatmapSettings.h"
#include "CrowdReplayTypes.h"
#include "DensityProbe.h"
#include "CrowdReportTypes.generated.h"

class FReplayAgentTrack;

/**
 * What kind of space an area is; each has its own Fruin table. Areas are the layout's Density Area objects (by their kind,
 * GetCrowdAreaType) and escalators; nothing makes a lift yet.
 */
UENUM()
enum class ECrowdAreaType : uint8 {
	Circulation,
	Waiting,
	Staircase,
	Escalator,
	Lift,
	Count UMETA(Hidden)
};

constexpr int32 CrowdAreaTypeCount = int32(ECrowdAreaType::Count);

/** "Circulation area", "Waiting area", "Staircase", "Escalator", "Lift" */
CROWDREPORT_API FString GetCrowdAreaTypeName(ECrowdAreaType Type);

/** The area type of a Density Area of a heatmap kind of area: walkway → circulation, queuing → waiting, stairway → staircase */
CROWDREPORT_API ECrowdAreaType GetCrowdAreaType(EFruinAreaType Type);

/** Number of LOS levels, A to F */
constexpr int32 CrowdLOSLevelCount = 6;

/** 'A' + Index, for Index 0..5 */
inline TCHAR GetCrowdLOSLetter(int32 Index) { return TCHAR('A' + FMath::Clamp(Index, 0, CrowdLOSLevelCount - 1)); }

/** 0 for 'A' .. 5 for 'F'; INDEX_NONE for anything else */
inline int32 GetCrowdLOSIndex(TCHAR Level) { return (Level >= 'A' && Level <= 'F') ? int32(Level - 'A') : INDEX_NONE; }

/** A Fruin level-of-service table: the lowest density (people/m²) of levels B to F; below B is A. Defaults: walkway. */
USTRUCT()
struct CROWDREPORT_API FCrowdLOSTable {
	GENERATED_BODY()

	UPROPERTY(Config, EditAnywhere, Category = "LOS", meta = (ClampMin = "0", ToolTip = "Lowest density of the level, people per m²"))
	float MinB = 0.31f;

	UPROPERTY(Config, EditAnywhere, Category = "LOS", meta = (ClampMin = "0"))
	float MinC = 0.43f;

	UPROPERTY(Config, EditAnywhere, Category = "LOS", meta = (ClampMin = "0"))
	float MinD = 0.72f;

	UPROPERTY(Config, EditAnywhere, Category = "LOS", meta = (ClampMin = "0"))
	float MinE = 1.08f;

	UPROPERTY(Config, EditAnywhere, Category = "LOS", meta = (ClampMin = "0"))
	float MinF = 2.17f;

	/** 'A' (free) to 'F' (jammed) */
	TCHAR GetLevel(float Density) const;

	/** Lowest density of a level ('A' 0); 0 for anything else */
	float GetMinDensity(TCHAR Level) const;

	/** Fruin walkway, read from FruinLOS (the heatmap's levels): B 0.31, C 0.43, D 0.72, E 1.08, F 2.17 */
	static FCrowdLOSTable Walkway();

	/** Fruin queuing: B 0.83, C 1.08, D 1.54, E 3.57, F 5.26 */
	static FCrowdLOSTable Queuing();

	/** Fruin stairway: B 0.54, C 0.72, D 1.08, E 1.54, F 2.70 */
	static FCrowdLOSTable Stairway();

	/** Fruin walkway flow, people per metre of width per minute (not a density): B 23, C 33, D 49, E 66, F 82 */
	static FCrowdLOSTable WalkwayFlow();
};

/**
 * Tuning for one build of the report. FromSettings fills it from UCrowdReportSettings and UCrowdHeatmapSettings. The
 * defaults here are the only copy of the default numbers: UCrowdReportSettings' defaults are read from them, so tests
 * that construct one directly get the same values as untouched project settings.
 */
struct CROWDREPORT_API FCrowdReportParams {
	/**
	 * The level of service from which a stretch counts as a problem area, each cell judged by its own kind of area's
	 * table in its heatmap's Scales, as the timeline's congestion markers judge it. Off counts as E (a report still has
	 * problem areas while the markers are off).
	 */
	ECongestionLevel CongestionLevel = ECongestionLevel::E;
	/** Shorter stretches above the threshold aren't problem areas; also the grade's "held for at least" */
	float MinCongestionSeconds = 2.f;
	/** Stretches closer than this are one */
	float MergeGapSeconds = 1.f;
	/** A problem area lasting at least this long is sustained, otherwise temporary */
	float SustainedSeconds = 30.f;
	/** The surge KPI: the largest rise in agents alive within a window this long */
	float SurgeWindowSeconds = 60.f;
	/** Length of one point of the time series */
	float BucketSeconds = 5.f;
	/** Cell size for areas' probes (cm) */
	float AreaCellSize = 100.f;
	/** Thresholds per area type, indexed by ECrowdAreaType */
	TStaticArray<FCrowdLOSTable, CrowdAreaTypeCount> Tables;
	/** Journeys: moving slower than this (cm/s) between two samples counts as waiting */
	float WaitingSpeed = 20.f;
	/** Gates: how far above or below the plane's height (cm) a crossing still counts (positions are agents' origins) */
	float GateHeightTolerance = 100.f;
	/** Gates: an agent counts at most once per gate within this many seconds (jitter on the plane) */
	float RecrossSeconds = 2.f;
	/** Gates: LOS of the peak flow per metre of width per minute */
	FCrowdLOSTable GateFlowTable;

	FCrowdReportParams();

	const FCrowdLOSTable& GetTable(ECrowdAreaType Type) const { return Tables[int32(Type)]; }

	/** CongestionLevel, Off taken as E */
	ECongestionLevel GetEffectiveCongestionLevel() const;

	/** The effective level's letter, 'D' to 'F' */
	TCHAR GetEffectiveCongestionLetter() const;

	/** The effective level's GetCongestionThreshold (D 3, E 4, F 5), what station samples' Peak is compared with */
	float GetCongestionThresholdValue() const;

	/** Project settings: Crowd Report (tables, surge, sustained, buckets) and Crowd Heatmap (congestion level, min seconds, merge gap) */
	static FCrowdReportParams FromSettings();
};

/**
 * One level of one heatmap (FDensityProbe::FromHeatmapLevels), measured as the heatmap measures it: its probe already
 * configured with the level's height band and its cells' kinds of area, each cell judged by Scales
 */
struct FCrowdReportHeatmapRegion {
	FString Name;
	FDensityProbe Probe;
	FFruinScales Scales;	// The heatmap's tables
};

/** An area of a known type (a Density Area object, an escalator's walkway). A box like a heatmap's area: everyone inside it counts. */
struct FCrowdReportArea {
	FString Name;
	ECrowdAreaType Type = ECrowdAreaType::Circulation;
	FTransform Box;
	FVector Extent = FVector::ZeroVector;	// Unscaled half size (cm)
};

/** A throughput gate's counting plane: crossings along its local +X (the arrow) are counted */
struct FCrowdReportGate {
	FString Name;
	/** The plane's world transform, scale removed: local +X the arrow, Y across, Z up */
	FTransform Plane;
	/** Half width (X, along local Y) and half height (Y, along local Z), cm, scale applied */
	FVector2D HalfSize = FVector2D::ZeroVector;
};

/** Everything a report is built from */
struct FCrowdReportInput {
	/** The recording; must outlive the build */
	const FReplayAgentTrack* Track = nullptr;
	/** The station as a whole: one region per level of each heatmap, each cell graded by its kind of area in the region's Scales */
	TArray<FCrowdReportHeatmapRegion> HeatmapRegions;
	/** Areas by type, each graded by its type's table in Params; empty if the layout has none */
	TArray<FCrowdReportArea> Areas;
	/** Throughput gates, recounted from the recorded positions (their geometry as it is when the report is built) */
	TArray<FCrowdReportGate> Gates;
	FCrowdReportParams Params;
	FString StationName;
	FDateTime SimulationDate;
};

/** Values per time bucket (index i covers [StartTime + i * BucketSeconds, + BucketSeconds)) */
struct FCrowdReportSeries {
	double StartTime = 0.0;
	double BucketSeconds = 5.0;
	/** Highest cell density of any sample in the bucket */
	TArray<float> PeakDensity;
	/** Mean over the bucket's samples of the mean density of occupied cells (cells with anyone in them) */
	TArray<float> MeanDensity;
	/** Most agents alive (inside the measured boxes) at any sample in the bucket */
	TArray<int32> AgentCounts;

	int32 Num() const { return PeakDensity.Num(); }
	double GetBucketTime(int32 Index) const { return StartTime + Index * BucketSeconds; }
};

/** One area's results */
struct FCrowdReportAreaResult {
	FString Name;
	ECrowdAreaType Type = ECrowdAreaType::Circulation;
	float PeakDensity = 0.f;
	double PeakTime = 0.0;
	FVector PeakLocation = FVector::ZeroVector;
	float MeanDensity = 0.f;	// Mean of occupied cells over all samples
	TCHAR Level = 'A';	// Of PeakDensity in its type's table
	/** Seconds the area's peak was at each level (index 0 = A .. 5 = F) */
	TStaticArray<double, CrowdLOSLevelCount> SecondsAtLevel{InPlace, 0.0};
	FCrowdReportSeries Series;
};

/** A stretch where the worst cell stayed at or above the congestion level: a bottleneck / area requiring improvement */
struct CROWDREPORT_API FCrowdReportProblemArea {
	int32 Id = 0;	// Stable within one report; the image key "problem_<Id>"
	double Start = 0.0;
	double End = 0.0;
	float PeakDensity = 0.f;	// The worst cell's density at the worst moment
	EFruinAreaType PeakAreaType = EFruinAreaType::Walkway;	// That cell's kind of area
	FVector PeakLocation = FVector::ZeroVector;
	double PeakTime = 0.0;
	TCHAR PeakLevel = 'A';	// Of PeakDensity in its kind of area's table
	float PeakLevelValue = 0.f;	// The same as an FFruinScale::GetLevelValue: what problem areas are ordered by
	bool bSustained = false;	// Lasted at least SustainedSeconds
	FString HeatmapRegionName;	// The heatmap region it was measured in
	FString Label;	// e.g. "LOS E · stairway · 42 s · 2.30 p/m²"

	double GetDuration() const { return End - Start; }

	/** A timeline marker for it: band Start..End, the picture's moment PeakTime at PeakLocation (UReplaySnapshotSubsystem) */
	FReplayTimelineMarker ToTimelineMarker() const;
};

/** Per heatmap region, each cell's highest and mean density over the whole run: the bottleneck picture */
struct FCrowdReportDensityGrid {
	FString HeatmapRegionName;
	FTransform AreaTransform;
	FVector Extent = FVector::ZeroVector;
	float CellSize = 100.f;
	int32 GridX = 0;
	int32 GridY = 0;
	/** Index Y * GridX + X, as FDensityProbe::GetDensities */
	TArray<float> MaxDensity;
	TArray<float> MeanDensity;	// Over all samples
	TArray<EFruinAreaType> AreaTypes;	// Each cell's kind of area (FDensityProbe::GetAreaType)
	FFruinScales Scales;	// The heatmap's tables, which the cells' levels are read from
};

/** Journey-time figures of a set of completed journeys (spawn to despawn), seconds. Percentiles: nearest rank. */
struct FCrowdReportJourneyStats {
	int32 Count = 0;
	double Mean = 0.0;
	double Median = 0.0;
	double P95 = 0.0;
	double Min = 0.0;
	double Max = 0.0;
	/** Time spent waiting (moving slower than WaitingSpeed) per journey */
	double MeanWaiting = 0.0;
	double P95Waiting = 0.0;
	/** Mean over journeys of waiting / journey time, 0..100 */
	double MeanWaitingPercent = 0.0;
};

/** Journeys from one spawner to one final waypoint */
struct FCrowdReportRoute {
	FString Origin;	// The spawner's name
	FString Destination;	// The last waypoint it was heading to, "(none)" if none
	FCrowdReportJourneyStats Stats;
};

/** Section 18: journey times */
struct FCrowdReportJourneys {
	/** Agents that spawned and despawned within the recording: timed */
	int32 Completed = 0;
	/** Agents still alive at the recording's end: counted, not timed */
	int32 StillInside = 0;
	/** Agents already there at the recording's first kept sample (trimmed, or alive at its start): counted, not timed */
	int32 Partial = 0;
	FCrowdReportJourneyStats Overall;
	/** Completed journeys per bin: bin i covers [i * HistogramBinSeconds, (i + 1) * HistogramBinSeconds) */
	double HistogramBinSeconds = 0.0;
	TArray<int32> Histogram;
	/** Most journeys first */
	TArray<FCrowdReportRoute> Routes;
};

/** Section 19: one throughput gate, recounted from the recording */
struct FCrowdReportGateResult {
	FString Name;
	int32 Count = 0;
	/** Width of the plane, m */
	float WidthMetres = 0.f;
	/** Count / the recording's length in minutes */
	float MeanFlowPerMinute = 0.f;
	/** The most crossings within any 60 s, and when that window starts */
	int32 PeakMinuteCount = 0;
	double PeakMinuteStart = 0.0;
	/** PeakMinuteCount / WidthMetres (people per metre per minute) and its level in GateFlowTable */
	float PeakFlowPerMetre = 0.f;
	TCHAR Level = 'A';
	/** Crossings per bucket as people/min (same buckets as FCrowdReport::StationSeries) */
	TArray<float> FlowPerMinute;
	/** Time of every crossing, in order */
	TArray<double> CrossingTimes;
};

/** The written sections: user-written, stored and exported, never generated */
struct FCrowdReportUserText {
	FString ExecutiveSummary;	// §1
	FString Assessment;	// §3
	FString PeakObservations;	// §10
	FString Methodology;	// §13
	FString KeyFindings;	// §14
	FString Recommendations;	// §16
	FString Conclusion;	// §17
};

/** The report. Built by FCrowdReportBuilder; numbers in cm, seconds of simulation time (the replay's clock) and people/m². */
struct CROWDREPORT_API FCrowdReport {
	/** Bump when fields change (shown in the header) */
	static constexpr int32 Version = 3;	// 2: journeys and gates; 3: SampleRate

	/** False when there was nothing to measure (no recording, or an empty one) */
	bool bValid = false;

	// Header
	FString StationName;
	FDateTime SimulationDate;

	// §8 Time
	double StartTime = 0.0;
	double EndTime = 0.0;
	int32 SampleCount = 0;
	/** Samples per second of simulation time over the recording ((SampleCount - 1) / elapsed), 0 with fewer than 2 */
	float SampleRate = 0.f;
	double GetElapsed() const { return EndTime - StartTime; }

	// §2 / §7 Key performance indicators
	int32 PeakAgents = 0;	// Most agents inside the measured regions at one sample
	double PeakAgentsTime = 0.0;
	float PeakSurgePercent = 0.f;	// Largest rise within SurgeWindowSeconds, % of the count at its start (from at least 1)
	double SurgeStart = 0.0;
	double SurgeEnd = 0.0;
	/**
	 * The worst moment: the cell at the worst level of service by its kind of area (as the heatmap and the congestion
	 * markers judge it, so not always the densest cell; StationSeries.PeakDensity has the densest), its density and level
	 */
	float WorstCellDensity = 0.f;
	double WorstCellTime = 0.0;
	FVector WorstCellLocation = FVector::ZeroVector;
	EFruinAreaType WorstCellAreaType = EFruinAreaType::Walkway;
	TCHAR WorstCellLevel = 'A';

	// §3 / §17 Overall grade: the worst level held for at least MinCongestionSeconds (each cell by its kind of area)
	TCHAR OverallGrade = 'A';
	/** Seconds the station's worst cell was at or above each level (index 0 = A .. 5 = F) */
	TStaticArray<double, CrowdLOSLevelCount> SecondsAtOrAbove{InPlace, 0.0};

	// §9 Density over time, the station as a whole
	FCrowdReportSeries StationSeries;

	// §4 / §5 / §9 / §12 Per area, in the input's order: empty and bAreasAvailable false if there were no areas
	bool bAreasAvailable = false;
	TArray<FCrowdReportAreaResult> Areas;

	// §6 / §15 and the problem areas gallery: worst first (level, then peak density)
	TArray<FCrowdReportProblemArea> ProblemAreas;

	// §10 Peak period: index into ProblemAreas of the one with the highest peak, INDEX_NONE if there is none (then the
	// peak period is the worst sample, WorstCellTime)
	int32 PeakPeriodIndex = INDEX_NONE;

	// §6 Bottleneck picture, one grid per heatmap region
	TArray<FCrowdReportDensityGrid> Grids;

	// §18 Journey times
	FCrowdReportJourneys Journeys;

	// §19 Throughput gates, in input order
	TArray<FCrowdReportGateResult> Gates;

	// §11 / §12 The thresholds used and the congestion level
	FCrowdReportParams Params;

	/**
	 * The table the density charts draw their level bands and congestion line from (window and HTML alike): the first
	 * heatmap's walkway table, the standard one without heatmaps. Only a reference: each cell is graded by its own kind of area.
	 */
	const FFruinScale& GetChartReferenceTable() const {
		static const FFruinScale StandardWalkway = FFruinScale::Standard(EFruinAreaType::Walkway);
		return Grids.IsEmpty() ? StandardWalkway : Grids[0].Scales.Walkway;
	}

	// The written sections (FCrowdReportUserText) are the user's, not computed: kept and passed separately
};
