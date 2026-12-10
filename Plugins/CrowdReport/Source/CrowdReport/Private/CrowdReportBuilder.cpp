#include "CrowdReportBuilder.h"
#include "Algo/BinarySearch.h"
#include "CrowdReportMath.h"
#include "CrowdReportStyle.h"
#include "HAL/PlatformTime.h"
#include "ReplayAgentTrack.h"

namespace CrowdReportBuild {
	/** Samples per ForEachSamplePositions call; the time budget is checked between calls (as UCongestionMarkerSubsystem) */
	constexpr int32 ChunkSamples = 64;

	/** Agents walked (journeys and gates) between two checks of the time budget */
	constexpr int32 ChunkAgents = 32;

	/** Shortest time bucket: a tiny setting would make millions of chart points */
	constexpr double MinBucketSeconds = 0.1;

	/** Density sums over the occupied cells of one sample (cells with anyone in them), and the densest of them */
	struct FOccupiedCells {
		double Sum = 0.0;
		int64 Count = 0;
		float Max = 0.f;

		float GetMean() const { return Count > 0 ? float(Sum / Count) : 0.f; }
	};

	/** Adds one measure's cells to the occupied sums and, when given, to a grid's per-cell max and sum */
	void AddCells(TConstArrayView<float> Densities, FOccupiedCells& Occupied, TArray<float>* Max = nullptr, TArray<double>* Sum = nullptr) {
		for (int32 Cell = 0; Cell < Densities.Num(); ++Cell) {
			const float Density = Densities[Cell];
			if (Density <= 0.f) {
				continue;
			}
			Occupied.Sum += Density;
			++Occupied.Count;
			Occupied.Max = FMath::Max(Occupied.Max, Density);
			if (Max && Density > (*Max)[Cell]) {
				(*Max)[Cell] = Density;
			}
			if (Sum) {
				(*Sum)[Cell] += Density;
			}
		}
	}

	/** How long each sample stands for: the time to the next one (the last sample none) */
	double GetSampleDuration(TConstArrayView<FDensitySample> Samples, int32 Index) {
		return Index + 1 < Samples.Num() ? Samples[Index + 1].Time - Samples[Index].Time : 0.0;
	}

	/**
	 * Buckets from StartTime to EndTime (at least one); the end itself falls in the last bucket. Per sample (in Samples'
	 * order, which gives the times): the densest cell, the mean over occupied cells and the agents inside.
	 */
	FCrowdReportSeries MakeSeries(double StartTime, double EndTime, double BucketSeconds, TConstArrayView<FDensitySample> Samples,
		TConstArrayView<float> PeakDensities, TConstArrayView<float> MeanDensities, TConstArrayView<int32> AgentCounts) {
		FCrowdReportSeries Series;
		Series.StartTime = StartTime;
		Series.BucketSeconds = BucketSeconds;
		// Less a hair, so a recording exactly N buckets long doesn't get a bucket holding only its last sample
		const int32 NumBuckets = FMath::Max(1, FMath::CeilToInt32((EndTime - StartTime) / BucketSeconds - 1e-6));
		Series.PeakDensity.Init(0.f, NumBuckets);
		Series.MeanDensity.Init(0.f, NumBuckets);
		Series.AgentCounts.Init(0, NumBuckets);

		TArray<int32> SamplesIn;
		SamplesIn.Init(0, NumBuckets);
		for (int32 Index = 0; Index < Samples.Num(); ++Index) {
			const int32 Bucket = FMath::Clamp(FMath::FloorToInt32((Samples[Index].Time - StartTime) / BucketSeconds), 0, NumBuckets - 1);
			Series.PeakDensity[Bucket] = FMath::Max(Series.PeakDensity[Bucket], PeakDensities[Index]);
			Series.MeanDensity[Bucket] += MeanDensities[Index];
			Series.AgentCounts[Bucket] = FMath::Max(Series.AgentCounts[Bucket], AgentCounts[Index]);
			++SamplesIn[Bucket];
		}
		for (int32 Bucket = 0; Bucket < NumBuckets; ++Bucket) {
			if (SamplesIn[Bucket] > 0) {
				Series.MeanDensity[Bucket] /= SamplesIn[Bucket];
			}
		}
		return Series;
	}

	/** Index of the first sample with the highest peak, INDEX_NONE if there are none */
	int32 FindPeakSample(TConstArrayView<FDensitySample> Samples) {
		int32 PeakIndex = INDEX_NONE;
		for (int32 Index = 0; Index < Samples.Num(); ++Index) {
			if (PeakIndex == INDEX_NONE || Samples[Index].Peak > Samples[PeakIndex].Peak) {
				PeakIndex = Index;
			}
		}
		return PeakIndex;
	}

	/** Gates: pose pairs both farther than this (cm) beyond the same end of a plane are skipped before the precise test */
	constexpr double GateRejectMargin = 200.0;

	/** Gates: the peak flow's sliding window */
	constexpr double PeakWindowSeconds = 60.0;

	/** Journeys: about this many histogram bins */
	constexpr int32 HistogramTargetBins = 12;

	/** Journeys: the narrowest histogram bin */
	constexpr double MinHistogramBinSeconds = 0.1;

	/** One completed journey (spawn to despawn) */
	struct FJourney {
		double Duration = 0.0;
		double WaitingSeconds = 0.0;
		int32 Route = INDEX_NONE;	// Into the routes being gathered
	};

	/** Nearest-rank percentile (0..100) of sorted values, 0 if there are none. The median of an even count is the lower middle. */
	double GetPercentile(TConstArrayView<double> Sorted, double Percent) {
		if (Sorted.IsEmpty()) {
			return 0.0;
		}
		// Less a hair, so 95 % of 20 is rank 19, not 20 from rounding
		const int32 Rank = FMath::CeilToInt32(Percent / 100.0 * Sorted.Num() - 1e-9);
		return Sorted[FMath::Clamp(Rank - 1, 0, Sorted.Num() - 1)];
	}

	/** Figures of a set of journeys (Times[i] and Waiting[i] are one journey's) */
	FCrowdReportJourneyStats MakeJourneyStats(TArray<double> Times, TArray<double> Waiting) {
		FCrowdReportJourneyStats Stats;
		Stats.Count = Times.Num();
		if (Times.IsEmpty()) {
			return Stats;
		}
		double TimeSum = 0.0;
		double WaitingSum = 0.0;
		double PercentSum = 0.0;
		for (int32 Index = 0; Index < Times.Num(); ++Index) {
			TimeSum += Times[Index];
			WaitingSum += Waiting[Index];
			PercentSum += Times[Index] > 0.0 ? Waiting[Index] / Times[Index] * 100.0 : 0.0;
		}
		Stats.Mean = TimeSum / Times.Num();
		Stats.MeanWaiting = WaitingSum / Times.Num();
		Stats.MeanWaitingPercent = PercentSum / Times.Num();

		Times.Sort();
		Waiting.Sort();
		Stats.Median = GetPercentile(Times, 50.0);
		Stats.P95 = GetPercentile(Times, 95.0);
		Stats.Min = Times[0];
		Stats.Max = Times.Last();
		Stats.P95Waiting = GetPercentile(Waiting, 95.0);
		return Stats;
	}

	/** A recorded waypoint's or spawner's name, empty if the point is unknown */
	FString GetPointName(const FReplayAgentTrack& Track, int32 PointRef) {
		const FReplayPointKey* Point = Track.GetPoint(PointRef);
		return Point ? Track.GetString(Point->NameRef) : FString();
	}

	/** The last waypoint the agent was heading to that the track knows, INDEX_NONE if none */
	int32 FindDestinationRef(const FReplayAgentTrack& Track, const FReplayAgent& Agent) {
		for (int32 Index = Agent.States.Num() - 1; Index >= 0; --Index) {
			if (Track.GetPoint(Agent.States[Index].WaypointRef)) {
				return Agent.States[Index].WaypointRef;
			}
		}
		return INDEX_NONE;
	}
}

struct FCrowdReportBuilder::FState {
	/** One area's probe and its per-sample results */
	struct FAreaState {
		FDensityProbe Probe;
		/** Measured without Fruin tables: Peak and Density are both the densest cell's (an area is graded by its type's FCrowdLOSTable) */
		TArray<FDensitySample> Samples;
		TArray<float> PeakDensities;
		TArray<float> MeanDensities;
		TArray<int32> AgentCounts;
		CrowdReportBuild::FOccupiedCells Occupied;	// Over the whole run
	};

	FCrowdReportInput Input;
	TArray<FAreaState> Areas;

	// The station (all heatmap regions) per sample, in sample order. Samples' Peak is the worst cell's level value
	// (FDensitySample::KeepWorse), as the congestion markers'; StationPeakDensities the densest cell's density
	TArray<FDensitySample> StationSamples;
	TArray<int32> PeakRegionIndices;	// Index into Input.HeatmapRegions of the probe that gave the sample's peak, INDEX_NONE if none
	TArray<float> StationPeakDensities;
	TArray<float> StationMeanDensities;
	TArray<int32> StationAgentCounts;

	/** Per heatmap region, each cell's density summed over the samples (the grids' mean once done) */
	TArray<TArray<double>> GridSums;

	int32 FirstSample = 0;
	int32 EndSample = 0;
	int32 NextSample = 0;

	// Journeys (§18) and gates (§19): after the samples, one walk over every agent's poses, spread over Steps like
	// the samples. NextAgent is the walk's cursor (into the track's agents); the rest is gathered as it goes.
	bool bDensityDone = false;
	int32 NextAgent = 0;
	int32 NumAgents = 0;	// The track's agents at Begin
	TArray<FCrowdReportRoute> Routes;
	/** Routes by name; the same spawner and waypoint refs come up again and again, so those are looked up first */
	TMap<TPair<FString, FString>, int32> RouteOfNames;
	TMap<TPair<int32, int32>, int32> RouteOfRefs;
	TArray<CrowdReportBuild::FJourney> Journeys;
	/** Per gate, for the agent being walked: its last counted crossing and its previous position in the gate's space */
	TArray<double> LastCounted;
	TArray<FVector> PreviousLocal;

	void MeasureDensitySample(FCrowdReport& Report, int32 Sample, TConstArrayView<FVector> Positions);

	/** Everything measured from the samples (all but journeys and gates) */
	void FinishDensity(FCrowdReport& Report) const;

	/** Sets up the walk over the agents. Needs Report's times and station series (FinishDensity). */
	void BeginAgentPaths(FCrowdReport& Report);

	/** One agent: its time waiting, its crossings of every gate (appended unsorted) and its journey */
	void MeasureAgentPath(FCrowdReport& Report, const FReplayAgent& Agent);

	/** Journey and gate figures once every agent was walked */
	void FinishAgentPaths(FCrowdReport& Report);
};

void FCrowdReportBuilder::FState::MeasureDensitySample(FCrowdReport& Report, int32 Sample, TConstArrayView<FVector> Positions) {
	using namespace CrowdReportBuild;
	const double Time = Input.Track->GetSampleTime(Sample);

	FDensitySample& Station = StationSamples.AddDefaulted_GetRef();
	Station.Time = Time;
	int32& PeakRegionIndex = PeakRegionIndices.Add_GetRef(INDEX_NONE);
	FOccupiedCells Occupied;
	for (int32 Index = 0; Index < Input.HeatmapRegions.Num(); ++Index) {
		FCrowdReportHeatmapRegion& Region = Input.HeatmapRegions[Index];
		FDensityProbe& Probe = Region.Probe;
		// The worst cell of any region by its own kind of area's table, as UCongestionMarkerSubsystem measures
		if (Station.KeepWorse(Probe.Measure(Positions, &Region.Scales))) {
			PeakRegionIndex = Index;
		}
		AddCells(Probe.GetDensities(), Occupied, &Report.Grids[Index].MaxDensity, &GridSums[Index]);
	}
	StationPeakDensities.Add(Occupied.Max);
	StationMeanDensities.Add(Occupied.GetMean());

	// Each position once, however many heatmap regions overlap there
	int32 Inside = 0;
	for (const FVector& Position : Positions) {
		for (const FCrowdReportHeatmapRegion& HeatmapRegion : Input.HeatmapRegions) {
			if (HeatmapRegion.Probe.GetCellIndex(Position) != INDEX_NONE) {
				++Inside;
				break;
			}
		}
	}
	StationAgentCounts.Add(Inside);

	for (FAreaState& Area : Areas) {
		const FDensityProbeResult Result = Area.Probe.Measure(Positions);
		FDensitySample& Measured = Area.Samples.AddDefaulted_GetRef();
		Measured.Time = Time;
		Measured.Peak = Result.PeakDensity;
		Measured.Density = Result.PeakDensity;
		Measured.Location = Result.PeakLocation;

		FOccupiedCells AreaOccupied;
		AddCells(Area.Probe.GetDensities(), AreaOccupied);
		Area.PeakDensities.Add(AreaOccupied.Max);
		Area.MeanDensities.Add(AreaOccupied.GetMean());
		Area.Occupied.Sum += AreaOccupied.Sum;
		Area.Occupied.Count += AreaOccupied.Count;

		int32 InArea = 0;
		for (const FVector& Position : Positions) {
			InArea += Area.Probe.GetCellIndex(Position) != INDEX_NONE ? 1 : 0;
		}
		Area.AgentCounts.Add(InArea);
	}
}

void FCrowdReportBuilder::FState::FinishDensity(FCrowdReport& Report) const {
	using namespace CrowdReportBuild;
	const FCrowdReportParams& Params = Input.Params;
	const double BucketSeconds = FMath::Max(double(Params.BucketSeconds), MinBucketSeconds);

	Report.bValid = true;
	Report.SampleCount = StationSamples.Num();
	Report.StartTime = StationSamples.IsEmpty() ? 0.0 : StationSamples[0].Time;
	Report.EndTime = StationSamples.IsEmpty() ? 0.0 : StationSamples.Last().Time;
	// Intervals over time: N samples span N - 1 of them
	Report.SampleRate = Report.GetElapsed() > 0.0 ? float((Report.SampleCount - 1) / Report.GetElapsed()) : 0.f;

	// Peak count
	for (int32 Index = 0; Index < StationAgentCounts.Num(); ++Index) {
		if (StationAgentCounts[Index] > Report.PeakAgents) {
			Report.PeakAgents = StationAgentCounts[Index];
			Report.PeakAgentsTime = StationSamples[Index].Time;
		}
	}

	// Peak surge: for each sample, the fewest agents at a sample at most SurgeWindowSeconds before it. A deque of
	// indices with rising counts gives that minimum in O(1) per sample (sliding-window minimum). The fewest also gives
	// the highest percentage, as the divisor max(count, 1) only grows with the count.
	{
		TArray<int32> Window;	// Used as a deque: [WindowFront, Num)
		Window.Reserve(StationAgentCounts.Num());
		int32 WindowFront = 0;
		for (int32 Index = 0; Index < StationAgentCounts.Num(); ++Index) {
			while (WindowFront < Window.Num() && StationSamples[Index].Time - StationSamples[Window[WindowFront]].Time > Params.SurgeWindowSeconds) {
				++WindowFront;
			}
			if (WindowFront < Window.Num()) {
				const int32 From = Window[WindowFront];
				const int32 Rise = StationAgentCounts[Index] - StationAgentCounts[From];
				const float Percent = Rise * 100.f / FMath::Max(StationAgentCounts[From], 1);
				if (Rise > 0 && Percent > Report.PeakSurgePercent) {
					Report.PeakSurgePercent = Percent;
					Report.SurgeStart = StationSamples[From].Time;
					Report.SurgeEnd = StationSamples[Index].Time;
				}
			}
			while (Window.Num() > WindowFront && StationAgentCounts[Window.Last()] >= StationAgentCounts[Index]) {
				Window.Pop(EAllowShrinking::No);
			}
			Window.Add(Index);
		}
	}

	// The worst moment. Station samples' Peak is the worst cell's FFruinScale::GetLevelValue, so a level's threshold is its
	// index (A 0 ... F 5) whatever the cell's kind of area
	if (const int32 WorstSampleIndex = FindPeakSample(StationSamples); WorstSampleIndex != INDEX_NONE) {
		const FDensitySample& Worst = StationSamples[WorstSampleIndex];
		Report.WorstCellDensity = Worst.Density;
		Report.WorstCellTime = Worst.Time;
		Report.WorstCellLocation = Worst.Location;
		Report.WorstCellAreaType = Worst.AreaType;
		Report.WorstCellLevel = FruinLOS::GetLevelFromValue(Worst.Peak);
	}

	// Time at or above each level (A: all of it)
	for (int32 Index = 0; Index < StationSamples.Num(); ++Index) {
		const double Duration = GetSampleDuration(StationSamples, Index);
		for (int32 Level = 0; Level < CrowdLOSLevelCount; ++Level) {
			if (Level == 0 || StationSamples[Index].Peak >= Level) {
				Report.SecondsAtOrAbove[Level] += Duration;
			}
		}
	}

	// Overall grade: the worst level held long enough, as a problem area must be (a short spike doesn't count)
	Report.OverallGrade = 'A';
	for (int32 Level = CrowdLOSLevelCount - 1; Level > 0; --Level) {
		if (!FDensityBreachScanner::Scan(StationSamples, float(Level), Params.MinCongestionSeconds, Params.MergeGapSeconds).IsEmpty()) {
			Report.OverallGrade = GetCrowdLOSLetter(Level);
			break;
		}
	}

	Report.StationSeries = MakeSeries(Report.StartTime, Report.EndTime, BucketSeconds, StationSamples, StationPeakDensities, StationMeanDensities, StationAgentCounts);

	// Problem areas: the stretches at or above the congestion level, as the timeline's congestion markers
	for (const FDensityBreach& Breach : FDensityBreachScanner::Scan(StationSamples, Params.GetCongestionThresholdValue(), Params.MinCongestionSeconds, Params.MergeGapSeconds)) {
		FCrowdReportProblemArea& Problem = Report.ProblemAreas.AddDefaulted_GetRef();
		Problem.Start = Breach.Start;
		Problem.End = Breach.End;
		Problem.PeakDensity = Breach.PeakDensity;
		Problem.PeakAreaType = Breach.PeakAreaType;
		Problem.PeakLocation = Breach.PeakLocation;
		Problem.PeakTime = Breach.PeakTime;
		Problem.PeakLevelValue = Breach.Peak;
		Problem.PeakLevel = FruinLOS::GetLevelFromValue(Breach.Peak);
		Problem.bSustained = Problem.GetDuration() >= Params.SustainedSeconds;

		// The breach's peak is one of the samples: the one at its time with its peak
		for (int32 Index = Algo::LowerBoundBy(StationSamples, Breach.PeakTime, &FDensitySample::Time);
			Index < StationSamples.Num() && StationSamples[Index].Time == Breach.PeakTime; ++Index) {
			if (StationSamples[Index].Peak == Breach.Peak) {
				if (Input.HeatmapRegions.IsValidIndex(PeakRegionIndices[Index])) {
					Problem.HeatmapRegionName = Input.HeatmapRegions[PeakRegionIndices[Index]].Name;
				}
				break;
			}
		}
		Problem.Label = FString::Printf(TEXT("LOS %c · %s · %.0f s · %.2f p/m²"), Problem.PeakLevel,
			*CrowdReportStyle::GetAreaTypeWord(Problem.PeakAreaType), Problem.GetDuration(), Problem.PeakDensity);
	}
	// Worst first; the peak period is the worst of them
	Report.ProblemAreas.StableSort([](const FCrowdReportProblemArea& A, const FCrowdReportProblemArea& B) {
		return A.PeakLevelValue > B.PeakLevelValue;
	});
	for (int32 Index = 0; Index < Report.ProblemAreas.Num(); ++Index) {
		Report.ProblemAreas[Index].Id = Index;
	}
	Report.PeakPeriodIndex = Report.ProblemAreas.IsEmpty() ? INDEX_NONE : 0;

	// The grids' mean over every sample
	for (int32 Index = 0; Index < Report.Grids.Num(); ++Index) {
		FCrowdReportDensityGrid& Grid = Report.Grids[Index];
		for (int32 Cell = 0; Cell < Grid.MeanDensity.Num(); ++Cell) {
			Grid.MeanDensity[Cell] = StationSamples.IsEmpty() ? 0.f : float(GridSums[Index][Cell] / StationSamples.Num());
		}
	}

	// Areas, each with its heatmap table for its kind
	for (int32 Index = 0; Index < Areas.Num(); ++Index) {
		const FAreaState& Area = Areas[Index];
		FCrowdReportAreaResult& Result = Report.Areas[Index];
		const FFruinScale& Table = Input.Areas[Index].Scale;
		if (const int32 PeakSampleIndex = FindPeakSample(Area.Samples); PeakSampleIndex != INDEX_NONE) {
			Result.PeakDensity = Area.Samples[PeakSampleIndex].Density;
			Result.PeakTime = Area.Samples[PeakSampleIndex].Time;
			Result.PeakLocation = Area.Samples[PeakSampleIndex].Location;
		}
		Result.MeanDensity = Area.Occupied.GetMean();
		Result.Level = Table.GetLevel(Result.PeakDensity);
		for (int32 Sample = 0; Sample < Area.Samples.Num(); ++Sample) {
			const int32 Level = GetCrowdLOSIndex(Table.GetLevel(Area.Samples[Sample].Density));
			Result.SecondsAtLevel[FMath::Max(Level, 0)] += GetSampleDuration(Area.Samples, Sample);
		}
		Result.Series = MakeSeries(Report.StartTime, Report.EndTime, BucketSeconds, Area.Samples, Area.PeakDensities, Area.MeanDensities, Area.AgentCounts);
	}
}

void FCrowdReportBuilder::FState::BeginAgentPaths(FCrowdReport& Report) {
	const int32 NumGates = Input.Gates.Num();
	Report.Gates.SetNum(NumGates);
	for (int32 Gate = 0; Gate < NumGates; ++Gate) {
		Report.Gates[Gate].Name = Input.Gates[Gate].Name;
	}
	LastCounted.SetNumUninitialized(NumGates);
	PreviousLocal.SetNumUninitialized(NumGates);
	NextAgent = 0;
	// The agents counted at Begin; fewer if the track lost some under the build (against Begin's contract)
	NumAgents = FMath::Min(NumAgents, Input.Track->GetAgents().Num());
}

void FCrowdReportBuilder::FState::MeasureAgentPath(FCrowdReport& Report, const FReplayAgent& Agent) {
	using namespace CrowdReportBuild;
	const FReplayAgentTrack& Track = *Input.Track;
	const FCrowdReportParams& Params = Input.Params;
	const FVector& Origin = Track.GetOrigin();
	const int32 NumGates = Input.Gates.Num();
	FCrowdReportJourneys& JourneyResults = Report.Journeys;

	// Only the samples measured (all of them unless the track was cut short under the build)
	const int32 First = FMath::Max(Agent.FirstSample, FirstSample);
	const int32 End = FMath::Min(Agent.GetEndSample(), EndSample);
	if (First >= End) {
		return;
	}

	// One walk over its poses: time waiting, and crossings of every gate
	double Waiting = 0.0;
	FVector Previous = Agent.Poses[First - Agent.FirstSample].GetLocation(Origin);
	double PreviousTime = Track.GetSampleTime(First);
	for (int32 Gate = 0; Gate < NumGates; ++Gate) {
		LastCounted[Gate] = TNumericLimits<double>::Lowest();
		PreviousLocal[Gate] = Input.Gates[Gate].Plane.InverseTransformPosition(Previous);
	}
	for (int32 Sample = First + 1; Sample < End; ++Sample) {
		const FVector Location = Agent.Poses[Sample - Agent.FirstSample].GetLocation(Origin);
		const double Time = Track.GetSampleTime(Sample);
		const double Interval = Time - PreviousTime;
		if (Interval > 0.0 && FVector::Dist(Previous, Location) < Params.WaitingSpeed * Interval) {
			Waiting += Interval;
		}

		for (int32 Gate = 0; Gate < NumGates; ++Gate) {
			const FCrowdReportGate& GatePlane = Input.Gates[Gate];
			const FVector From = PreviousLocal[Gate];
			const FVector To = GatePlane.Plane.InverseTransformPosition(Location);
			PreviousLocal[Gate] = To;

			// Cheap rejects: not from behind the plane to on or in front of it (same side, or crossing back, which
			// never counts), or both well beyond the same end of it
			if (!(From.X < 0.0 && To.X >= 0.0)) {
				continue;
			}
			const double Reach = GatePlane.HalfSize.X + GateRejectMargin;
			if ((From.Y > Reach && To.Y > Reach) || (From.Y < -Reach && To.Y < -Reach)) {
				continue;
			}

			// Where and when it crossed, between the two samples
			const double Alpha = -From.X / (To.X - From.X);
			const FVector Crossing = FMath::Lerp(From, To, Alpha);
			if (FMath::Abs(Crossing.Y) > GatePlane.HalfSize.X || FMath::Abs(Crossing.Z) > GatePlane.HalfSize.Y + Params.GateHeightTolerance) {
				continue;
			}
			const double CrossingTime = FMath::Lerp(PreviousTime, Time, Alpha);
			if (CrossingTime - LastCounted[Gate] < Params.RecrossSeconds) {
				continue;	// Jitter on the plane: counted already
			}
			LastCounted[Gate] = CrossingTime;
			Report.Gates[Gate].CrossingTimes.Add(CrossingTime);
		}

		Previous = Location;
		PreviousTime = Time;
	}

	// Alive at the end comes first: an agent there from start to end is still inside, not partial
	if (Agent.GetEndSample() >= EndSample) {
		++JourneyResults.StillInside;
		return;
	}
	// Already there at the first measured sample: its start isn't known (trimmed, or there before the recording)
	if (Agent.FirstSample <= FirstSample) {
		++JourneyResults.Partial;
		return;
	}

	FJourney& Journey = Journeys.AddDefaulted_GetRef();
	Journey.Duration = Track.GetSampleTime(End - 1) - Track.GetSampleTime(First);
	Journey.WaitingSeconds = Waiting;

	const int32 DestinationRef = FindDestinationRef(Track, Agent);
	const TPair<int32, int32> Refs(Agent.SpawnerRef, DestinationRef);
	if (const int32* Found = RouteOfRefs.Find(Refs)) {
		Journey.Route = *Found;
	} else {
		FString OriginName = GetPointName(Track, Agent.SpawnerRef);
		FString DestinationName = GetPointName(Track, DestinationRef);
		if (OriginName.IsEmpty()) {
			OriginName = TEXT("(unknown)");
		}
		if (DestinationName.IsEmpty()) {
			DestinationName = TEXT("(none)");
		}
		const TPair<FString, FString> Names(OriginName, DestinationName);
		if (const int32* Named = RouteOfNames.Find(Names)) {
			Journey.Route = *Named;
		} else {
			Journey.Route = Routes.Num();
			FCrowdReportRoute& Route = Routes.AddDefaulted_GetRef();
			Route.Origin = MoveTemp(OriginName);
			Route.Destination = MoveTemp(DestinationName);
			RouteOfNames.Add(Names, Journey.Route);
		}
		RouteOfRefs.Add(Refs, Journey.Route);
	}
}

void FCrowdReportBuilder::FState::FinishAgentPaths(FCrowdReport& Report) {
	using namespace CrowdReportBuild;
	const FCrowdReportParams& Params = Input.Params;
	const int32 NumGates = Input.Gates.Num();
	FCrowdReportJourneys& JourneyResults = Report.Journeys;

	// Journey figures: overall, histogram, per route
	JourneyResults.Completed = Journeys.Num();
	{
		TArray<double> Times;
		TArray<double> Waiting;
		Times.Reserve(Journeys.Num());
		Waiting.Reserve(Journeys.Num());
		for (const FJourney& Journey : Journeys) {
			Times.Add(Journey.Duration);
			Waiting.Add(Journey.WaitingSeconds);
		}
		JourneyResults.Overall = MakeJourneyStats(MoveTemp(Times), MoveTemp(Waiting));
	}
	if (!Journeys.IsEmpty()) {
		JourneyResults.HistogramBinSeconds = CrowdReportMath::GetNiceStep(JourneyResults.Overall.Max, HistogramTargetBins, MinHistogramBinSeconds);
		// The longest falls in the last bin
		const int32 NumBins = FMath::FloorToInt32(JourneyResults.Overall.Max / JourneyResults.HistogramBinSeconds) + 1;
		JourneyResults.Histogram.Init(0, NumBins);
		for (const FJourney& Journey : Journeys) {
			++JourneyResults.Histogram[FMath::Clamp(FMath::FloorToInt32(Journey.Duration / JourneyResults.HistogramBinSeconds), 0, NumBins - 1)];
		}
	}
	for (int32 Index = 0; Index < Routes.Num(); ++Index) {
		TArray<double> Times;
		TArray<double> Waiting;
		for (const FJourney& Journey : Journeys) {
			if (Journey.Route == Index) {
				Times.Add(Journey.Duration);
				Waiting.Add(Journey.WaitingSeconds);
			}
		}
		Routes[Index].Stats = MakeJourneyStats(MoveTemp(Times), MoveTemp(Waiting));
	}
	Routes.Sort([](const FCrowdReportRoute& A, const FCrowdReportRoute& B) {
		if (A.Stats.Count != B.Stats.Count) {
			return A.Stats.Count > B.Stats.Count;
		}
		return A.Origin != B.Origin ? A.Origin < B.Origin : A.Destination < B.Destination;
	});
	JourneyResults.Routes = MoveTemp(Routes);

	// Gate figures
	const double Elapsed = Report.GetElapsed();
	const FCrowdReportSeries& Series = Report.StationSeries;
	for (int32 Gate = 0; Gate < NumGates; ++Gate) {
		FCrowdReportGateResult& GateResult = Report.Gates[Gate];
		TArray<double>& Times = GateResult.CrossingTimes;
		Times.Sort();
		GateResult.Count = Times.Num();
		GateResult.WidthMetres = float(2.0 * Input.Gates[Gate].HalfSize.X / 100.0);
		GateResult.MeanFlowPerMinute = Elapsed > 0.0 ? float(GateResult.Count / FMath::Max(Elapsed / 60.0, UE_DOUBLE_SMALL_NUMBER)) : 0.f;

		// The busiest 60 s: for each crossing, the crossings in the window ending with it (two pointers over sorted times)
		int32 WindowFirst = 0;
		for (int32 WindowLast = 0; WindowLast < Times.Num(); ++WindowLast) {
			while (Times[WindowLast] - Times[WindowFirst] >= PeakWindowSeconds) {
				++WindowFirst;
			}
			if (WindowLast - WindowFirst + 1 > GateResult.PeakMinuteCount) {
				GateResult.PeakMinuteCount = WindowLast - WindowFirst + 1;
				GateResult.PeakMinuteStart = Times[WindowFirst];
			}
		}
		GateResult.PeakFlowPerMetre = GateResult.PeakMinuteCount / FMath::Max(GateResult.WidthMetres, 0.1f);
		GateResult.Level = Params.GateFlowTable.GetLevel(GateResult.PeakFlowPerMetre);

		// Per station bucket, as people/min. The last bucket ends with the recording, usually short of a whole bucket:
		// its count is over its real length (at least MinBucketSeconds), or a short tail would look quiet
		GateResult.FlowPerMinute.Init(0.f, Series.Num());
		if (Series.Num() > 0) {
			for (const double Time : Times) {
				GateResult.FlowPerMinute[FMath::Clamp(FMath::FloorToInt32((Time - Series.StartTime) / Series.BucketSeconds), 0, Series.Num() - 1)] += 1.f;
			}
			for (int32 Bucket = 0; Bucket < Series.Num(); ++Bucket) {
				const double Length = FMath::Clamp(Report.EndTime - Series.GetBucketTime(Bucket), MinBucketSeconds, Series.BucketSeconds);
				GateResult.FlowPerMinute[Bucket] *= float(60.0 / Length);
			}
		}
	}
}

void FCrowdReportBuilder::Begin(FCrowdReportInput Input) {
	State.Reset();
	Report = FCrowdReport();
	bDone = false;

	Report.StationName = Input.StationName;
	Report.SimulationDate = Input.SimulationDate;
	Report.Params = Input.Params;

	// Any recording makes a valid report: journeys need nothing else. Without heatmap regions the figures measured over them
	// (density, agents inside, problem areas, grids) are simply empty or zero; without gates there are no gate results.
	if (!Input.Track || Input.Track->IsEmpty()) {
		bDone = true;
		return;
	}

	State = MakeShared<FState>();
	FState& BuildState = *State;
	BuildState.FirstSample = BuildState.NextSample = Input.Track->GetBaseSample();
	BuildState.EndSample = Input.Track->GetEndSample();
	BuildState.NumAgents = Input.Track->GetAgents().Num();
	const int32 NumSamples = BuildState.EndSample - BuildState.FirstSample;
	BuildState.StationSamples.Reserve(NumSamples);
	BuildState.PeakRegionIndices.Reserve(NumSamples);
	BuildState.StationPeakDensities.Reserve(NumSamples);
	BuildState.StationMeanDensities.Reserve(NumSamples);
	BuildState.StationAgentCounts.Reserve(NumSamples);

	for (const FCrowdReportHeatmapRegion& HeatmapRegion : Input.HeatmapRegions) {
		FCrowdReportDensityGrid& Grid = Report.Grids.AddDefaulted_GetRef();
		Grid.HeatmapRegionName = HeatmapRegion.Name;
		Grid.AreaTransform = HeatmapRegion.Probe.GetAreaTransform();
		Grid.Extent = HeatmapRegion.Probe.GetExtent();
		Grid.CellSize = HeatmapRegion.Probe.GetCellSize();
		Grid.GridX = HeatmapRegion.Probe.GetGridX();
		Grid.GridY = HeatmapRegion.Probe.GetGridY();
		// An unconfigured probe has no cells (0 x 0) and measures nothing
		const int32 NumCells = HeatmapRegion.Probe.IsConfigured() ? Grid.GridX * Grid.GridY : 0;
		Grid.MaxDensity.Init(0.f, NumCells);
		Grid.MeanDensity.Init(0.f, NumCells);
		Grid.AreaTypes.SetNumUninitialized(NumCells);
		for (int32 Cell = 0; Cell < NumCells; ++Cell) {
			Grid.AreaTypes[Cell] = HeatmapRegion.Probe.GetAreaType(Cell);
		}
		Grid.Scales = HeatmapRegion.Scales;
		BuildState.GridSums.AddDefaulted_GetRef().Init(0.0, NumCells);
	}

	for (const FCrowdReportArea& Area : Input.Areas) {
		FCrowdReportAreaResult& Result = Report.Areas.AddDefaulted_GetRef();
		Result.Name = Area.Name;
		Result.LevelName = Area.LevelName;
		Result.Kind = Area.Kind;

		FState::FAreaState& AreaState = BuildState.Areas.AddDefaulted_GetRef();
		AreaState.Probe.Configure(Area.Transform, Area.Extent, Input.Params.AreaCellSize);
		AreaState.Probe.SetIncludesTop(Area.bIncludesTop);
		AreaState.Samples.Reserve(NumSamples);
		AreaState.PeakDensities.Reserve(NumSamples);
		AreaState.MeanDensities.Reserve(NumSamples);
		AreaState.AgentCounts.Reserve(NumSamples);
	}

	BuildState.Input = MoveTemp(Input);
}

bool FCrowdReportBuilder::Step(double MaxSeconds) {
	if (bDone) {
		return true;
	}
	if (!State) {
		// Never begun: nothing to measure
		bDone = true;
		return true;
	}

	FState& BuildState = *State;
	const FReplayAgentTrack& Track = *BuildState.Input.Track;
	const double StopAt = MaxSeconds > 0.0 ? FPlatformTime::Seconds() + MaxSeconds : TNumericLimits<double>::Max();
	while (BuildState.NextSample < BuildState.EndSample) {
		const int32 ChunkFirst = BuildState.NextSample;
		const int32 ChunkLast = FMath::Min(ChunkFirst + CrowdReportBuild::ChunkSamples - 1, BuildState.EndSample - 1);
		Track.ForEachSamplePositions(ChunkFirst, ChunkLast, [](int32) { return true; },
			[&](int32 Sample, TConstArrayView<FVector> Positions) {
				BuildState.MeasureDensitySample(Report, Sample, Positions);
				BuildState.NextSample = Sample + 1;
			});
		if (BuildState.NextSample <= ChunkLast) {
			// The track visited less than asked (it changed under us, against Begin's contract): stop rather than loop forever
			BuildState.EndSample = BuildState.NextSample;
			break;
		}
		if (BuildState.NextSample < BuildState.EndSample && FPlatformTime::Seconds() >= StopAt) {
			return false;
		}
	}

	if (BuildState.EndSample > BuildState.FirstSample) {
		if (!BuildState.bDensityDone) {
			BuildState.FinishDensity(Report);
			BuildState.BeginAgentPaths(Report);
			BuildState.bDensityDone = true;
		}

		// Journeys and gates, a few agents between checks of the budget
		const TConstArrayView<FReplayAgent> TrackAgents = Track.GetAgents();
		while (BuildState.NextAgent < BuildState.NumAgents) {
			const int32 ChunkEnd = FMath::Min(BuildState.NextAgent + CrowdReportBuild::ChunkAgents, BuildState.NumAgents);
			for (; BuildState.NextAgent < ChunkEnd; ++BuildState.NextAgent) {
				BuildState.MeasureAgentPath(Report, TrackAgents[BuildState.NextAgent]);
			}
			if (BuildState.NextAgent < BuildState.NumAgents && FPlatformTime::Seconds() >= StopAt) {
				return false;
			}
		}
		BuildState.FinishAgentPaths(Report);
	}
	State.Reset();
	bDone = true;
	return true;
}

bool FCrowdReportBuilder::IsBuilding() const {
	return State.IsValid() && !bDone;
}

bool FCrowdReportBuilder::IsDone() const {
	return bDone;
}

float FCrowdReportBuilder::GetProgress() const {
	if (bDone) {
		return 1.f;
	}
	if (!State) {
		return 0.f;
	}
	// Samples, then agents
	const int32 Total = State->EndSample - State->FirstSample + State->NumAgents;
	return Total > 0 ? float(State->NextSample - State->FirstSample + State->NextAgent) / Total : 1.f;
}

const FCrowdReport& FCrowdReportBuilder::GetReport() const {
	return Report;
}

FCrowdReportJourneys FCrowdReportBuilder::BuildJourneys(const FReplayAgentTrack& Track, const FCrowdReportParams& Params) {
	FCrowdReport Report;
	if (Track.IsEmpty()) {
		return Report.Journeys;
	}
	FState BuildState;
	BuildState.Input.Track = &Track;
	BuildState.Input.Params = Params;
	BuildState.FirstSample = BuildState.NextSample = Track.GetBaseSample();
	BuildState.EndSample = Track.GetEndSample();
	BuildState.NumAgents = Track.GetAgents().Num();
	BuildState.BeginAgentPaths(Report);
	for (const FReplayAgent& Agent : Track.GetAgents()) {
		BuildState.MeasureAgentPath(Report, Agent);
	}
	BuildState.FinishAgentPaths(Report);
	return Report.Journeys;
}

FCrowdReport FCrowdReportBuilder::Build(FCrowdReportInput Input) {
	FCrowdReportBuilder Builder;
	Builder.Begin(MoveTemp(Input));
	while (!Builder.Step()) {
	}
	return Builder.Report;
}
