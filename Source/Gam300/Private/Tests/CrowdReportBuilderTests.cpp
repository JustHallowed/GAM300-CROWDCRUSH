// Automation tests for the pedestrian flow analysis report's builder (CrowdReport): KPIs, grade, time series, problem
// areas, area tables, the density grids, journey times and throughput gates, all from hand-built replay recordings.

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/IsSorted.h"
#include "CrowdHeatmapSettings.h"
#include "CrowdReportBuilder.h"
#include "CrowdReportPictures.h"
#include "CrowdReportStyle.h"
#include "ReplayAgentTrack.h"

namespace ReportTestUtil {
	// A 20 x 20 m box of 1 m cells round its centre: cell centres at ..., -50, 50, 150, ... from it, so N agents standing
	// on a cell centre make exactly N people/m² there, and one on a cell corner puts a quarter in each of 4 cells
	const FVector RegionExtent(1000, 1000, 500);
	const FVector HotCell(550, 550, 0);
	const FVector Outside(50000, 0, 0);

	/** Spread agents on cell corners 2 m apart in the box's -Y half (0.25 people/m² in each cell they touch, none near HotCell), then Clustered on HotCell */
	TArray<FVector> Crowd(int32 Spread, int32 Clustered, const FVector& Offset = FVector::ZeroVector) {
		TArray<FVector> Positions;
		for (int32 Index = 0; Index < Spread; ++Index) {
			Positions.Add(Offset + FVector(-800.0 + (Index % 8) * 200.0, -800.0 + (Index / 8 % 4) * 200.0, 0.0));
		}
		for (int32 Index = 0; Index < Clustered; ++Index) {
			Positions.Add(Offset + HotCell);
		}
		return Positions;
	}

	/**
	 * Records NumSamples samples Step seconds apart (from 0) with the positions PositionsAt gives: the Nth position is
	 * the same agent for as long as there are at least N positions, a new one once it was gone.
	 */
	void Record(FReplayAgentTrack& Track, int32 NumSamples, double Step, TFunctionRef<TArray<FVector>(int32 Sample)> PositionsAt) {
		TArray<int32> SlotAgent;
		int32 NextHandle = 1;
		for (int32 Sample = 0; Sample < NumSamples; ++Sample) {
			Track.BeginSample(Sample * Step);
			const TArray<FVector> Positions = PositionsAt(Sample);
			while (SlotAgent.Num() < Positions.Num()) {
				SlotAgent.Add(INDEX_NONE);
			}
			for (int32 Slot = 0; Slot < SlotAgent.Num(); ++Slot) {
				if (Slot >= Positions.Num()) {
					SlotAgent[Slot] = INDEX_NONE;	// No pose this sample: FinishSample ends it
					continue;
				}
				if (SlotAgent[Slot] == INDEX_NONE) {
					SlotAgent[Slot] = Track.AddAgent(FReplayAgent(), FMassEntityHandle(NextHandle++, 1));
				}
				Track.AddPose(SlotAgent[Slot], FReplayPose::Encode(Positions[Slot], 0.0, Track.GetOrigin()));
			}
			Track.FinishSample();
		}
	}

	/** One agent's life for RecordLives: samples [Spawn, End), where it is, where it came from and where it was heading */
	struct FLife {
		int32 Spawn = 0;
		int32 End = 0;	// One past its last sample; the recording's sample count = still alive at the end
		int32 SpawnerRef = INDEX_NONE;
		/** (sample, waypoint point ref) state changes; the sample must be one it's alive in */
		TArray<TPair<int32, int32>> States;
		/** Its position at a sample; unset: walking along +X at 1 m/s from (0, 300 * its index) */
		TFunction<FVector(int32 Sample)> At;
	};

	/** Records NumSamples samples Step seconds apart (from 0) with each agent alive in its own samples */
	void RecordLives(FReplayAgentTrack& Track, int32 NumSamples, double Step, TConstArrayView<FLife> Lives) {
		TArray<int32> AgentOf;
		AgentOf.Init(INDEX_NONE, Lives.Num());
		for (int32 Sample = 0; Sample < NumSamples; ++Sample) {
			Track.BeginSample(Sample * Step);
			for (int32 Index = 0; Index < Lives.Num(); ++Index) {
				const FLife& Life = Lives[Index];
				if (Sample < Life.Spawn || Sample >= Life.End) {
					continue;
				}
				if (Sample == Life.Spawn) {
					AgentOf[Index] = Track.AddAgent(FReplayAgent(), FMassEntityHandle(Index + 1, 1));
					Track.SetAgentSource(AgentOf[Index], Life.SpawnerRef, INDEX_NONE);
				}
				for (const TPair<int32, int32>& Change : Life.States) {
					if (Change.Key == Sample) {
						FReplayAgentState State;
						State.Time = Sample * Step;
						State.WaypointRef = Change.Value;
						Track.AddState(AgentOf[Index], State);
					}
				}
				const FVector Location = Life.At ? Life.At(Sample) : FVector(100.0 * (Sample - Life.Spawn) * Step, 300.0 * Index, 0.0);
				Track.AddPose(AgentOf[Index], FReplayPose::Encode(Location, 0.0, Track.GetOrigin()));
			}
			Track.FinishSample();
		}
	}

	/** A counting plane at Location with its arrow along Yaw (0: world +X), HalfWidth and HalfHeight in cm */
	FCrowdReportGate MakeGate(const FString& Name, double HalfWidth, double HalfHeight = 150.0, double Yaw = 0.0, const FVector& Location = FVector::ZeroVector) {
		FCrowdReportGate Gate;
		Gate.Name = Name;
		Gate.Plane = FTransform(FRotator(0.0, Yaw, 0.0), Location);
		Gate.HalfSize = FVector2D(HalfWidth, HalfHeight);
		return Gate;
	}

	FLife MakeLife(int32 Spawn, int32 End, int32 SpawnerRef = INDEX_NONE) {
		FLife Life;
		Life.Spawn = Spawn;
		Life.End = End;
		Life.SpawnerRef = SpawnerRef;
		return Life;
	}

	FCrowdReportHeatmapRegion MakeRegion(const FString& Name, const FVector& Centre = FVector::ZeroVector) {
		FCrowdReportHeatmapRegion HeatmapRegion;
		HeatmapRegion.Name = Name;
		HeatmapRegion.Probe.Configure(FTransform(Centre), RegionExtent, 100.f);
		return HeatmapRegion;
	}

	/** One region "Concourse" round the origin, default params (not the project settings, which may change) */
	FCrowdReportInput MakeInput(const FReplayAgentTrack& Track) {
		FCrowdReportInput Input;
		Input.Track = &Track;
		Input.HeatmapRegions.Add(MakeRegion(TEXT("Concourse")));
		Input.StationName = TEXT("Test Station");
		return Input;
	}

	/** The positions recorded at every sample, as the builder reads them */
	TArray<TArray<FVector>> ReadBack(const FReplayAgentTrack& Track) {
		TArray<TArray<FVector>> All;
		Track.ForEachSamplePositions(Track.GetBaseSample(), Track.GetEndSample() - 1, [](int32) { return true; },
			[&All](int32, TConstArrayView<FVector> Positions) { All.Emplace(Positions); });
		return All;
	}

	bool SameStats(const FCrowdReportJourneyStats& A, const FCrowdReportJourneyStats& B) {
		return A.Count == B.Count && A.Mean == B.Mean && A.Median == B.Median && A.P95 == B.P95 && A.Min == B.Min && A.Max == B.Max
			&& A.MeanWaiting == B.MeanWaiting && A.P95Waiting == B.P95Waiting && A.MeanWaitingPercent == B.MeanWaitingPercent;
	}

	bool SameJourneys(const FCrowdReportJourneys& A, const FCrowdReportJourneys& B) {
		bool bSame = A.Completed == B.Completed && A.StillInside == B.StillInside && A.Partial == B.Partial && SameStats(A.Overall, B.Overall)
			&& A.HistogramBinSeconds == B.HistogramBinSeconds && A.Histogram == B.Histogram && A.Routes.Num() == B.Routes.Num();
		for (int32 Index = 0; bSame && Index < A.Routes.Num(); ++Index) {
			bSame = A.Routes[Index].Origin == B.Routes[Index].Origin && A.Routes[Index].Destination == B.Routes[Index].Destination
				&& SameStats(A.Routes[Index].Stats, B.Routes[Index].Stats);
		}
		return bSame;
	}

	/** Every measured field equal (exactly: the same arithmetic in the same order) */
	bool SameReport(const FCrowdReport& A, const FCrowdReport& B) {
		bool bSame = A.bValid == B.bValid && A.SampleCount == B.SampleCount && A.StartTime == B.StartTime && A.EndTime == B.EndTime
			&& A.PeakAgents == B.PeakAgents && A.PeakAgentsTime == B.PeakAgentsTime && A.PeakSurgePercent == B.PeakSurgePercent
			&& A.SurgeStart == B.SurgeStart && A.SurgeEnd == B.SurgeEnd && A.WorstCellDensity == B.WorstCellDensity
			&& A.WorstCellTime == B.WorstCellTime && A.WorstCellLocation == B.WorstCellLocation
			&& A.WorstCellLevel == B.WorstCellLevel && A.OverallGrade == B.OverallGrade && A.PeakPeriodIndex == B.PeakPeriodIndex
			&& A.StationSeries.PeakDensity == B.StationSeries.PeakDensity && A.StationSeries.MeanDensity == B.StationSeries.MeanDensity
			&& A.StationSeries.AgentCounts == B.StationSeries.AgentCounts && A.ProblemAreas.Num() == B.ProblemAreas.Num() && A.Grids.Num() == B.Grids.Num();
		for (int32 Level = 0; bSame && Level < CrowdLOSLevelCount; ++Level) {
			bSame = A.SecondsAtOrAbove[Level] == B.SecondsAtOrAbove[Level];
		}
		for (int32 Index = 0; bSame && Index < A.ProblemAreas.Num(); ++Index) {
			const FCrowdReportProblemArea& PA = A.ProblemAreas[Index];
			const FCrowdReportProblemArea& PB = B.ProblemAreas[Index];
			bSame = PA.Id == PB.Id && PA.Start == PB.Start && PA.End == PB.End && PA.PeakDensity == PB.PeakDensity
				&& PA.PeakLocation == PB.PeakLocation && PA.PeakTime == PB.PeakTime && PA.PeakLevel == PB.PeakLevel
				&& PA.bSustained == PB.bSustained && PA.HeatmapRegionName == PB.HeatmapRegionName && PA.Label == PB.Label;
		}
		for (int32 Index = 0; bSame && Index < A.Grids.Num(); ++Index) {
			bSame = A.Grids[Index].MaxDensity == B.Grids[Index].MaxDensity && A.Grids[Index].MeanDensity == B.Grids[Index].MeanDensity;
		}
		bSame = bSame && A.SampleRate == B.SampleRate && SameJourneys(A.Journeys, B.Journeys) && A.Gates.Num() == B.Gates.Num();
		for (int32 Index = 0; bSame && Index < A.Gates.Num(); ++Index) {
			const FCrowdReportGateResult& GA = A.Gates[Index];
			const FCrowdReportGateResult& GB = B.Gates[Index];
			bSame = GA.Name == GB.Name && GA.Count == GB.Count && GA.CrossingTimes == GB.CrossingTimes && GA.FlowPerMinute == GB.FlowPerMinute
				&& GA.PeakMinuteCount == GB.PeakMinuteCount && GA.PeakMinuteStart == GB.PeakMinuteStart && GA.MeanFlowPerMinute == GB.MeanFlowPerMinute
				&& GA.PeakFlowPerMetre == GB.PeakFlowPerMetre && GA.Level == GB.Level;
		}
		return bSame;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportPeakCount, "CrowdCrush.Report.Builder.PeakCountAndSurge", CC_TEST_FLAGS)
bool FCrowdCrushReportPeakCount::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// Agents in the box each second, plus three outside it that never count
	const TArray<int32> Counts = { 2, 2, 4, 4, 10, 10, 6, 3 };
	FReplayAgentTrack Track;
	Record(Track, Counts.Num(), 1.0, [&Counts](int32 Sample) {
		TArray<FVector> Positions = Crowd(Counts[Sample], 0);
		for (int32 Index = 0; Index < 3; ++Index) {
			Positions.Add(Outside + FVector(Index * 100.0, 0, 0));
		}
		return Positions;
	});

	// The same box twice: an agent in both still counts once
	FCrowdReportInput Input = MakeInput(Track);
	Input.HeatmapRegions.Add(MakeRegion(TEXT("Overlap")));
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
	if (!TestTrue(TEXT("Valid"), Report.bValid)) return false;
	TestEqual(TEXT("Station name kept"), Report.StationName, FString(TEXT("Test Station")));
	TestEqual(TEXT("Every sample"), Report.SampleCount, Counts.Num());
	TestEqual(TEXT("Start"), Report.StartTime, 0.0);
	TestEqual(TEXT("End"), Report.EndTime, 7.0);
	TestEqual(TEXT("Peak agents: those inside, each once"), Report.PeakAgents, 10);
	TestEqual(TEXT("Peak agents time: the first sample with the most"), Report.PeakAgentsTime, 4.0);

	// Within 60 s: from 2 to 10 = +400 %, from the latest sample with 2 (the shortest such window)
	TestEqual(TEXT("Surge over 60 s"), Report.PeakSurgePercent, 400.f, 0.01f);
	TestEqual(TEXT("Surge starts"), Report.SurgeStart, 1.0);
	TestEqual(TEXT("Surge ends"), Report.SurgeEnd, 4.0);

	// Within 2 s: from 4 to 10 = +150 %
	Input.Params.SurgeWindowSeconds = 2.f;
	const FCrowdReport Short = FCrowdReportBuilder::Build(Input);
	TestEqual(TEXT("Surge over 2 s"), Short.PeakSurgePercent, 150.f, 0.01f);
	TestEqual(TEXT("Short surge ends at the peak"), Short.SurgeEnd, 4.0);
	TestTrue(TEXT("Short surge within its window"), Short.SurgeEnd - Short.SurgeStart <= 2.0);

	// From nobody: divided by 1
	FReplayAgentTrack FromEmpty;
	Record(FromEmpty, 2, 1.0, [](int32 Sample) { return Crowd(Sample == 0 ? 0 : 5, 0); });
	TestEqual(TEXT("Surge from an empty station"), FCrowdReportBuilder::Build(MakeInput(FromEmpty)).PeakSurgePercent, 500.f, 0.01f);

	// Only falling: no surge
	FReplayAgentTrack Falling;
	Record(Falling, 3, 1.0, [](int32 Sample) { return Crowd(6 - 2 * Sample, 0); });
	TestEqual(TEXT("No surge when the count only falls"), FCrowdReportBuilder::Build(MakeInput(Falling)).PeakSurgePercent, 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportPeakDensity, "CrowdCrush.Report.Builder.PeakDensityAndLOS", CC_TEST_FLAGS)
bool FCrowdCrushReportPeakDensity::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// On the hot cell: 0, 1, 3, 2 people (3 and 2 people/m²), spread agents elsewhere at 0.25
	const TArray<int32> Clustered = { 0, 1, 3, 2 };
	FReplayAgentTrack Track;
	Record(Track, Clustered.Num(), 1.0, [&Clustered](int32 Sample) { return Crowd(4, Clustered[Sample]); });

	const FCrowdReport Report = FCrowdReportBuilder::Build(MakeInput(Track));
	TestEqual(TEXT("Worst spot's density"), Report.WorstCellDensity, 3.f, 0.001f);
	TestEqual(TEXT("Worst spot's time"), Report.WorstCellTime, 2.0);
	TestTrue(TEXT("Worst spot on the hot cell"), Report.WorstCellLocation.Equals(HotCell, 1.0));
	TestEqual(TEXT("3 people/m² is LOS F (walkway)"), Report.WorstCellLevel, TCHAR('F'));

	// One person on a cell: 1 people/m², D in the walkway table
	FReplayAgentTrack Light;
	Record(Light, 2, 1.0, [](int32) { return Crowd(0, 1); });
	const FCrowdReport LightReport = FCrowdReportBuilder::Build(MakeInput(Light));
	TestEqual(TEXT("One person on a cell"), LightReport.WorstCellDensity, 1.f, 0.001f);
	TestEqual(TEXT("1 people/m² is LOS D"), LightReport.WorstCellLevel, TCHAR('D'));
	TestEqual(TEXT("D for 1 s isn't held long enough: grade A"), LightReport.OverallGrade, TCHAR('A'));
	TestEqual(TEXT("No problem areas"), LightReport.ProblemAreas.Num(), 0);
	TestEqual(TEXT("No peak period"), LightReport.PeakPeriodIndex, int32(INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportGrade, "CrowdCrush.Report.Builder.OverallGradeHeldLongEnough", CC_TEST_FLAGS)
bool FCrowdCrushReportGrade::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// 10 s at 10 Hz: 3 people/m² (F) for half a second at 1 s, 2 people/m² (E) for 4 s from 4 s
	FReplayAgentTrack Track;
	Record(Track, 100, 0.1, [](int32 Sample) {
		const int32 Clustered = (Sample >= 10 && Sample < 15) ? 3 : (Sample >= 40 && Sample < 80) ? 2 : 0;
		return Crowd(0, Clustered);
	});

	FCrowdReportInput Input = MakeInput(Track);
	Input.Params.MinCongestionSeconds = 2.f;
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
	TestEqual(TEXT("Worst spot is F"), Report.WorstCellLevel, TCHAR('F'));
	TestEqual(TEXT("The short F spike doesn't make the grade F: E held for 4 s does"), Report.OverallGrade, TCHAR('E'));

	TestEqual(TEXT("Time at or above A: all of it"), Report.SecondsAtOrAbove[0], 9.9, 0.001);
	TestEqual(TEXT("Time at or above E: the spike and the stretch"), Report.SecondsAtOrAbove[4], 4.5, 0.001);
	TestEqual(TEXT("Time at or above D: the same"), Report.SecondsAtOrAbove[3], 4.5, 0.001);
	TestEqual(TEXT("Time at or above F: the spike"), Report.SecondsAtOrAbove[5], 0.5, 0.001);

	// Held long enough once the minimum is shorter than the spike
	Input.Params.MinCongestionSeconds = 0.3f;
	TestEqual(TEXT("A 0.5 s spike counts with a 0.3 s minimum"), FCrowdReportBuilder::Build(Input).OverallGrade, TCHAR('F'));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportSustained, "CrowdCrush.Report.Builder.SustainedAndTemporary", CC_TEST_FLAGS)
bool FCrowdCrushReportSustained::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// 100 s at 1 Hz: 2 people/m² from 10 s to 49 s (40 s), and from 70 s to 79 s (10 s) with 3 at 75 s
	FReplayAgentTrack Track;
	Record(Track, 100, 1.0, [](int32 Sample) {
		const int32 Clustered = (Sample >= 10 && Sample < 50) ? 2 : Sample == 75 ? 3 : (Sample >= 70 && Sample < 80) ? 2 : 0;
		return Crowd(0, Clustered);
	});

	FCrowdReportInput Input = MakeInput(Track);
	Input.Params.CongestionLevel = ECongestionLevel::E;
	Input.Params.SustainedSeconds = 30.f;
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
	if (!TestEqual(TEXT("One problem area per stretch"), Report.ProblemAreas.Num(), 2)) return false;

	// Worst first: the short one reached F
	const FCrowdReportProblemArea& Short = Report.ProblemAreas[0];
	const FCrowdReportProblemArea& Long = Report.ProblemAreas[1];
	TestEqual(TEXT("Worst first: F"), Short.PeakLevel, TCHAR('F'));
	TestEqual(TEXT("Then E"), Long.PeakLevel, TCHAR('E'));
	TestEqual(TEXT("Ids follow the order"), Short.Id, 0);
	TestEqual(TEXT("Second id"), Long.Id, 1);
	TestFalse(TEXT("10 s is temporary"), Short.bSustained);
	TestTrue(TEXT("40 s is sustained"), Long.bSustained);
	TestEqual(TEXT("Long starts"), Long.Start, 10.0);
	TestEqual(TEXT("Long ends at the first sample below"), Long.End, 50.0);
	TestEqual(TEXT("Short starts"), Short.Start, 70.0);
	TestEqual(TEXT("Short ends"), Short.End, 80.0);
	TestEqual(TEXT("Short's peak moment"), Short.PeakTime, 75.0);
	TestEqual(TEXT("Short's peak"), Short.PeakDensity, 3.f, 0.001f);
	TestEqual(TEXT("Long's peak moment: its first densest sample"), Long.PeakTime, 10.0);
	TestTrue(TEXT("Peak location on the hot cell"), Short.PeakLocation.Equals(HotCell, 1.0));
	TestEqual(TEXT("Region named"), Short.HeatmapRegionName, FString(TEXT("Concourse")));
	TestTrue(TEXT("Labelled with its level and kind of area"), Short.Label.Contains(TEXT("LOS F · walkway")));
	TestEqual(TEXT("Peak period: the highest peak"), Report.PeakPeriodIndex, 0);
	TestEqual(TEXT("The 1 s at F isn't held long enough: grade E"), Report.OverallGrade, TCHAR('E'));

	// Its timeline marker: the band, and the picture's moment and place
	const FReplayTimelineMarker Marker = Short.ToTimelineMarker();
	TestEqual(TEXT("Marker start"), Marker.Start, Short.Start);
	TestEqual(TEXT("Marker end"), Marker.End, Short.End);
	TestTrue(TEXT("Marker focus time is the peak"), Marker.FocusTime.IsSet() && Marker.FocusTime.GetValue() == Short.PeakTime);
	TestTrue(TEXT("Marker focus is the peak location"), Marker.Focus.IsSet() && Marker.Focus.GetValue().Equals(Short.PeakLocation));
	TestEqual(TEXT("Marker label"), Marker.Label, Short.Label);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportProblemRegions, "CrowdCrush.Report.Builder.ProblemAreaPerBreach", CC_TEST_FLAGS)
bool FCrowdCrushReportProblemRegions::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// Two regions 50 m apart: 3 people/m² in A from 2 s to 5 s, 2 in B from 10 s to 14 s
	const FVector OffsetB(5000, 0, 0);
	FReplayAgentTrack Track;
	Record(Track, 20, 1.0, [&OffsetB](int32 Sample) {
		TArray<FVector> Positions = Crowd(0, (Sample >= 2 && Sample <= 5) ? 3 : 0);
		Positions.Append(Crowd(0, (Sample >= 10 && Sample <= 14) ? 2 : 0, OffsetB));
		return Positions;
	});

	FCrowdReportInput Input;
	Input.Track = &Track;
	Input.HeatmapRegions.Add(MakeRegion(TEXT("A")));
	Input.HeatmapRegions.Add(MakeRegion(TEXT("B"), OffsetB));
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
	if (!TestEqual(TEXT("One problem area per breach"), Report.ProblemAreas.Num(), 2)) return false;
	TestEqual(TEXT("First in A (F)"), Report.ProblemAreas[0].HeatmapRegionName, FString(TEXT("A")));
	TestEqual(TEXT("Second in B (E)"), Report.ProblemAreas[1].HeatmapRegionName, FString(TEXT("B")));
	TestTrue(TEXT("A's peak where its crowd stood"), Report.ProblemAreas[0].PeakLocation.Equals(HotCell, 1.0));
	TestTrue(TEXT("B's peak where its crowd stood"), Report.ProblemAreas[1].PeakLocation.Equals(OffsetB + HotCell, 1.0));
	TestEqual(TEXT("A's band"), Report.ProblemAreas[0].Start, 2.0);
	TestEqual(TEXT("B's band"), Report.ProblemAreas[1].Start, 10.0);
	TestEqual(TEXT("A grid per region"), Report.Grids.Num(), 2);
	TestEqual(TEXT("Agents in both regions counted"), Report.PeakAgents, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportBuckets, "CrowdCrush.Report.Builder.TimeSeriesBuckets", CC_TEST_FLAGS)
bool FCrowdCrushReportBuckets::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// 0 to 12 s at 1 Hz with as many spread agents as seconds, and 2 more on the hot cell at 7 s
	FReplayAgentTrack Track;
	Record(Track, 13, 1.0, [](int32 Sample) { return Crowd(Sample, Sample == 7 ? 2 : 0); });

	FCrowdReportInput Input = MakeInput(Track);
	Input.Params.BucketSeconds = 5.f;
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
	const FCrowdReportSeries& Series = Report.StationSeries;
	if (!TestEqual(TEXT("Buckets 0-5, 5-10, 10-12"), Series.Num(), 3)) return false;
	TestEqual(TEXT("Mean per bucket"), Series.MeanDensity.Num(), 3);
	TestEqual(TEXT("Agents per bucket"), Series.AgentCounts.Num(), 3);
	TestEqual(TEXT("Bucket length"), Series.BucketSeconds, 5.0);
	TestEqual(TEXT("Starts with the recording"), Series.StartTime, 0.0);
	TestEqual(TEXT("Third bucket's time"), Series.GetBucketTime(2), 10.0);

	TestEqual(TEXT("Most agents, bucket 0"), Series.AgentCounts[0], 4);
	TestEqual(TEXT("Most agents, bucket 1"), Series.AgentCounts[1], 9);
	TestEqual(TEXT("Most agents, bucket 2 (the end falls in the last)"), Series.AgentCounts[2], 12);

	TestEqual(TEXT("Peak, bucket 0: spread"), Series.PeakDensity[0], 0.25f, 0.001f);
	TestEqual(TEXT("Peak, bucket 1: the hot cell"), Series.PeakDensity[1], 2.f, 0.001f);
	TestEqual(TEXT("Peak, bucket 2: spread"), Series.PeakDensity[2], 0.25f, 0.001f);

	// Mean of the samples' occupied-cell means: nobody at 0 s; 7 s has 28 cells at 0.25 and the hot cell at 2
	TestEqual(TEXT("Mean, bucket 0"), Series.MeanDensity[0], (0.f + 4 * 0.25f) / 5.f, 0.001f);
	TestEqual(TEXT("Mean, bucket 1"), Series.MeanDensity[1], (4 * 0.25f + (28 * 0.25f + 2.f) / 29.f) / 5.f, 0.001f);
	TestEqual(TEXT("Mean, bucket 2"), Series.MeanDensity[2], 0.25f, 0.001f);

	// Exactly two buckets long: no bucket holding only the last sample
	FReplayAgentTrack Even;
	Record(Even, 11, 1.0, [](int32) { return Crowd(1, 0); });
	TestEqual(TEXT("10 s in 5 s buckets"), FCrowdReportBuilder::Build(MakeInput(Even)).StationSeries.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportAreaBand, "CrowdCrush.Report.Builder.AreaOverLevelBand", CC_TEST_FLAGS)
bool FCrowdCrushReportAreaBand::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// An area over a level band from 1 m below the floor to 2 m above: people on the floor count, also a little below it
	// (positions are rounded to 2 cm); one exactly at a lower band's top belongs to the band above
	auto MakeArea = [](bool bIncludesTop) {
		FCrowdReportArea Area;
		Area.Name = TEXT("Queue");
		Area.Kind = EFruinAreaType::Queuing;
		Area.Scale = FFruinScale::Standard(EFruinAreaType::Queuing);
		Area.Transform = FTransform(FVector(0.0, 0.0, 50.0));
		Area.Extent = FVector(RegionExtent.X, RegionExtent.Y, 150.0);
		Area.bIncludesTop = bIncludesTop;
		return Area;
	};
	auto PeakWith = [&](const FVector& Position, bool bIncludesTop) {
		FReplayAgentTrack Track;
		Record(Track, 3, 1.0, [&Position](int32) { return TArray<FVector>{ Position }; });
		FCrowdReportInput Input = MakeInput(Track);
		Input.Areas.Add(MakeArea(bIncludesTop));
		const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
		return Report.Areas.IsEmpty() ? -1.f : Report.Areas[0].PeakDensity;
	};
	TestEqual(TEXT("On the floor"), PeakWith(HotCell, false), 1.f, 0.001f);
	TestEqual(TEXT("A centimetre under the floor"), PeakWith(HotCell - FVector(0, 0, 1), false), 1.f, 0.001f);
	TestEqual(TEXT("At a lower band's top: not in it"), PeakWith(HotCell + FVector(0, 0, 200), false), 0.f, 0.001f);
	TestEqual(TEXT("At the top band's top: in it"), PeakWith(HotCell + FVector(0, 0, 200), true), 1.f, 0.001f);
	TestEqual(TEXT("Below the band"), PeakWith(HotCell - FVector(0, 0, 120), true), 0.f, 0.001f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportAreaTables, "CrowdCrush.Report.Builder.AreaTables", CC_TEST_FLAGS)
bool FCrowdCrushReportAreaTables::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// The report's own table (walkway, for flows to be checked against) at its boundaries: a level starts at its minimum
	const FCrowdLOSTable Walkway = FCrowdLOSTable::Walkway();
	TestEqual(TEXT("Walkway 0.30 A"), Walkway.GetLevel(0.30f), TCHAR('A'));
	TestEqual(TEXT("Walkway 0.31 B"), Walkway.GetLevel(0.31f), TCHAR('B'));
	TestEqual(TEXT("Walkway 1.07 D"), Walkway.GetLevel(1.07f), TCHAR('D'));
	TestEqual(TEXT("Walkway 1.08 E"), Walkway.GetLevel(1.08f), TCHAR('E'));
	TestEqual(TEXT("Walkway 2.17 F"), Walkway.GetLevel(2.17f), TCHAR('F'));
	TestEqual(TEXT("Walkway's minimum for E"), Walkway.GetMinDensity('E'), 1.08f);
	TestEqual(TEXT("A's minimum is 0"), Walkway.GetMinDensity('A'), 0.f);

	// One person on a cell (1 people/m²) for 4 s, measured by four areas over the same box, each graded by its own table:
	// the heatmap's standard walkway, queuing and stairway, and a walkway table edited so E starts at 0.9
	FReplayAgentTrack Track;
	Record(Track, 5, 1.0, [](int32) { return Crowd(0, 1); });
	FCrowdReportInput Input = MakeInput(Track);
	const EFruinAreaType Kinds[] = { EFruinAreaType::Walkway, EFruinAreaType::Queuing, EFruinAreaType::Stairway, EFruinAreaType::Walkway };
	for (int32 Index = 0; Index < 4; ++Index) {
		FCrowdReportArea& Area = Input.Areas.AddDefaulted_GetRef();
		Area.Name = FString::Printf(TEXT("%s %d"), GetFruinAreaTypeName(Kinds[Index]), Index);
		Area.LevelName = TEXT("Concourse");
		Area.Kind = Kinds[Index];
		Area.Scale = FFruinScale::Standard(Kinds[Index]);
		Area.Extent = RegionExtent;
	}
	Input.Areas[3].Scale.E = 0.9f;
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
	TestTrue(TEXT("Has areas"), Report.HasAreas());
	if (!TestEqual(TEXT("A result per area"), Report.Areas.Num(), 4)) return false;
	const TCHAR Expected[] = { 'D', 'B', 'C', 'E' };	// Walkway, queuing, stairway, edited walkway at 1 people/m²
	for (int32 Index = 0; Index < 4; ++Index) {
		const FCrowdReportAreaResult& Result = Report.Areas[Index];
		const FString What = Result.Name;
		TestTrue(*(What + TEXT(": kind kept")), Result.Kind == Kinds[Index]);
		TestEqual(*(What + TEXT(": level name kept")), Result.LevelName, FString(TEXT("Concourse")));
		TestEqual(*(What + TEXT(": peak")), Result.PeakDensity, 1.f, 0.001f);
		TestEqual(*(What + TEXT(": mean of occupied cells")), Result.MeanDensity, 1.f, 0.001f);
		TestEqual(*(What + TEXT(": level in its own table")), Result.Level, Expected[Index]);
		TestEqual(*(What + TEXT(": 4 s at that level")), Result.SecondsAtLevel[GetCrowdLOSIndex(Expected[Index])], 4.0, 0.001);
		TestTrue(*(What + TEXT(": peak on the cell")), Result.PeakLocation.Equals(HotCell, 1.0));
		TestEqual(*(What + TEXT(": series")), Result.Series.Num(), 1);
	}

	// Without areas: none
	const FCrowdReport NoAreas = FCrowdReportBuilder::Build(MakeInput(Track));
	TestFalse(TEXT("No areas"), NoAreas.HasAreas());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportGrid, "CrowdCrush.Report.Builder.GridMaxAndMean", CC_TEST_FLAGS)
bool FCrowdCrushReportGrid::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// 30 samples of a varying crowd scattered over the box
	FRandomStream Random(42);
	FReplayAgentTrack Track;
	Record(Track, 30, 0.1, [&Random](int32 Sample) {
		TArray<FVector> Positions;
		const int32 Num = 5 + (Sample * 7) % 20;
		for (int32 Index = 0; Index < Num; ++Index) {
			Positions.Add(FVector(Random.FRandRange(-990.f, 990.f), Random.FRandRange(-990.f, 990.f), 0.0));
		}
		return Positions;
	});

	FCrowdReportInput Input = MakeInput(Track);
	const FDensityProbe Reference = Input.HeatmapRegions[0].Probe;
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
	if (!TestEqual(TEXT("One grid"), Report.Grids.Num(), 1)) return false;
	const FCrowdReportDensityGrid& Grid = Report.Grids[0];
	TestEqual(TEXT("Region named"), Grid.HeatmapRegionName, FString(TEXT("Concourse")));
	TestEqual(TEXT("20 cells across"), Grid.GridX, 20);
	TestEqual(TEXT("20 cells deep"), Grid.GridY, 20);
	if (!TestEqual(TEXT("A max per cell"), Grid.MaxDensity.Num(), 400) || !TestEqual(TEXT("A mean per cell"), Grid.MeanDensity.Num(), 400)) return false;

	// Each sample measured on its own with the same probe: per cell the highest and the mean
	TArray<float> Max;
	TArray<double> Sum;
	Max.Init(0.f, 400);
	Sum.Init(0.0, 400);
	const TArray<TArray<FVector>> Samples = ReadBack(Track);
	for (const TArray<FVector>& Positions : Samples) {
		FDensityProbe Probe = Reference;
		Probe.Measure(Positions);
		const TConstArrayView<float> Densities = Probe.GetDensities();
		for (int32 Cell = 0; Cell < 400; ++Cell) {
			Max[Cell] = FMath::Max(Max[Cell], Densities[Cell]);
			Sum[Cell] += Densities[Cell];
		}
	}
	float GridPeak = 0.f;
	bool bSameMax = true;
	bool bSameMean = true;
	for (int32 Cell = 0; Cell < 400; ++Cell) {
		bSameMax &= Grid.MaxDensity[Cell] == Max[Cell];
		bSameMean &= FMath::IsNearlyEqual(Grid.MeanDensity[Cell], float(Sum[Cell] / Samples.Num()), 1e-4f);
		GridPeak = FMath::Max(GridPeak, Grid.MaxDensity[Cell]);
	}
	TestTrue(TEXT("Each cell's max is its highest density of any sample"), bSameMax);
	TestTrue(TEXT("Each cell's mean is over every sample"), bSameMean);
	TestEqual(TEXT("The grid's highest cell is the series' peak"), GridPeak, FMath::Max(Report.StationSeries.PeakDensity));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportEmpty, "CrowdCrush.Report.Builder.NothingToMeasure", CC_TEST_FLAGS)
bool FCrowdCrushReportEmpty::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// No recording
	FCrowdReportInput NoTrack;
	NoTrack.HeatmapRegions.Add(MakeRegion(TEXT("Concourse")));
	NoTrack.StationName = TEXT("Nowhere");
	NoTrack.Params.SustainedSeconds = 12.f;
	FCrowdReportBuilder Builder;
	Builder.Begin(NoTrack);
	TestTrue(TEXT("Done at once"), Builder.IsDone());
	TestFalse(TEXT("Not building"), Builder.IsBuilding());
	TestTrue(TEXT("Step says done"), Builder.Step());
	TestEqual(TEXT("Progress full"), Builder.GetProgress(), 1.f);
	TestFalse(TEXT("No recording: invalid"), Builder.GetReport().bValid);
	TestEqual(TEXT("Name still filled"), Builder.GetReport().StationName, FString(TEXT("Nowhere")));
	TestEqual(TEXT("Params still filled"), Builder.GetReport().Params.SustainedSeconds, 12.f);

	// An empty recording
	FReplayAgentTrack Empty;
	TestFalse(TEXT("Empty recording: invalid"), FCrowdReportBuilder::Build(MakeInput(Empty)).bValid);

	// A recording but no regions, areas or gates: still a report (journeys need nothing else), density figures empty
	FReplayAgentTrack Track;
	Record(Track, 3, 1.0, [](int32) { return Crowd(2, 0); });
	FCrowdReportInput NoRegions;
	NoRegions.Track = &Track;
	const FCrowdReport Bare = FCrowdReportBuilder::Build(NoRegions);
	TestTrue(TEXT("No regions: valid"), Bare.bValid);
	TestEqual(TEXT("No regions: every sample"), Bare.SampleCount, 3);
	TestEqual(TEXT("No regions: sample rate from the track"), Bare.SampleRate, 1.f, 1e-6f);
	TestEqual(TEXT("No regions: nobody inside a region"), Bare.PeakAgents, 0);
	TestEqual(TEXT("No regions: no density"), Bare.WorstCellDensity, 0.f);
	TestEqual(TEXT("No regions: no grids"), Bare.Grids.Num(), 0);
	TestEqual(TEXT("No regions: no problem areas"), Bare.ProblemAreas.Num(), 0);
	TestEqual(TEXT("No regions: journeys counted (both there start to end)"), Bare.Journeys.StillInside, 2);

	// Never begun: nothing to do
	FCrowdReportBuilder Idle;
	TestFalse(TEXT("Idle: not building"), Idle.IsBuilding());
	TestTrue(TEXT("Idle: Step finishes"), Idle.Step());
	TestFalse(TEXT("Idle: invalid"), Idle.GetReport().bValid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportChunked, "CrowdCrush.Report.Builder.ChunkedSameAsBuild", CC_TEST_FLAGS)
bool FCrowdCrushReportChunked::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// 30 s at 10 Hz (several chunks): a scattered crowd, packed on the hot cell every other 4 s
	FRandomStream Random(7);
	FReplayAgentTrack Track;
	Record(Track, 300, 0.1, [&Random](int32 Sample) {
		TArray<FVector> Positions = Crowd(0, (Sample / 40) % 2 == 1 ? 3 + Sample % 3 : 0);
		const int32 Num = 10 + Sample % 15;
		for (int32 Index = 0; Index < Num; ++Index) {
			Positions.Add(FVector(Random.FRandRange(-990.f, 990.f), Random.FRandRange(-990.f, 990.f), 0.0));
		}
		return Positions;
	});

	// Gates across the box too, so the agent walk (journeys and gates) is chunked as well
	auto MakeChunkedInput = [&Track]() {
		FCrowdReportInput Input = MakeInput(Track);
		Input.Gates.Add(MakeGate(TEXT("Across X"), 1000.0));
		Input.Gates.Add(MakeGate(TEXT("Across Y"), 1000.0, 150.0, 90.0));
		return Input;
	};
	const FCrowdReport Whole = FCrowdReportBuilder::Build(MakeChunkedInput());
	TestTrue(TEXT("Congestion found"), Whole.ProblemAreas.Num() > 0);
	TestTrue(TEXT("Journeys completed"), Whole.Journeys.Completed > 0);
	TestTrue(TEXT("Gate crossings counted"), Whole.Gates.Num() == 2 && Whole.Gates[0].Count > 0 && Whole.Gates[1].Count > 0);
	TestTrue(TEXT("More agents than one agent chunk"), Track.GetAgents().Num() > 64);

	// A budget too small for anything: one chunk (of samples, then of agents) per call
	FCrowdReportBuilder Builder;
	Builder.Begin(MakeChunkedInput());
	TestTrue(TEXT("Building"), Builder.IsBuilding());
	TestEqual(TEXT("Nothing measured yet"), Builder.GetProgress(), 0.f);
	int32 Calls = 0;
	float LastProgress = 0.f;
	bool bProgressRises = true;
	while (Calls < 1000 && !Builder.Step(1e-9)) {
		++Calls;
		bProgressRises &= Builder.GetProgress() > LastProgress && Builder.GetProgress() < 1.f;
		LastProgress = Builder.GetProgress();
	}
	// 300 samples in chunks of 64 take 4 calls before the last; the agents add more
	TestTrue(TEXT("Took several calls, also for the agents"), Calls > 5);
	TestTrue(TEXT("Progress rises between calls"), bProgressRises);
	TestTrue(TEXT("Done"), Builder.IsDone());
	TestTrue(TEXT("Same report in chunks as at once"), SameReport(Builder.GetReport(), Whole));

	// Begin again drops what was built and builds anew
	Builder.Begin(MakeChunkedInput());
	TestFalse(TEXT("Begin again: not done"), Builder.IsDone());
	while (!Builder.Step()) {
	}
	TestTrue(TEXT("Rebuilt the same"), SameReport(Builder.GetReport(), Whole));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportJourneys, "CrowdCrush.Report.Builder.JourneysCountsAndTimes", CC_TEST_FLAGS)
bool FCrowdCrushReportJourneys::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// 0 to 20 s at 1 Hz. One agent there from the start that leaves (partial), one there from start to end and one
	// spawned later that stays (both still inside), and five spawned at 1 s that leave after 2, 3, 5, 8 and 12 s
	TArray<FLife> Lives;
	Lives.Add(MakeLife(0, 6));
	Lives.Add(MakeLife(0, 21));
	Lives.Add(MakeLife(10, 21));
	for (const int32 Seconds : { 2, 3, 5, 8, 12 }) {
		Lives.Add(MakeLife(1, 1 + Seconds + 1));	// Last sample at 1 + Seconds
	}
	// The 12 s one stands still from 5 s to 9 s: 4 s waiting; the others walk at 1 m/s (above the waiting speed)
	Lives.Last().At = [](int32 Sample) { return FVector(100.0 * (FMath::Min(Sample, 5) - 1 + FMath::Max(Sample - 9, 0)), 3000.0, 0.0); };
	FReplayAgentTrack Track;
	RecordLives(Track, 21, 1.0, Lives);

	const FCrowdReport Report = FCrowdReportBuilder::Build(MakeInput(Track));
	const FCrowdReportJourneys& Journeys = Report.Journeys;
	TestTrue(TEXT("The journeys-only build gives the same journeys"), SameJourneys(FCrowdReportBuilder::BuildJourneys(Track, MakeInput(Track).Params), Journeys));
	TestEqual(TEXT("Completed: spawned and gone within the recording"), Journeys.Completed, 5);
	TestEqual(TEXT("Still inside: alive at the end, also the one there from the start"), Journeys.StillInside, 2);
	TestEqual(TEXT("Partial: there at the first sample and gone"), Journeys.Partial, 1);

	const FCrowdReportJourneyStats& Overall = Journeys.Overall;
	TestEqual(TEXT("Timed: the completed ones"), Overall.Count, 5);
	TestEqual(TEXT("Mean"), Overall.Mean, 6.0, 1e-6);
	TestEqual(TEXT("Median: nearest rank"), Overall.Median, 5.0, 1e-6);
	TestEqual(TEXT("P95: nearest rank (the 5th of 5)"), Overall.P95, 12.0, 1e-6);
	TestEqual(TEXT("Min"), Overall.Min, 2.0, 1e-6);
	TestEqual(TEXT("Max"), Overall.Max, 12.0, 1e-6);
	TestEqual(TEXT("Mean waiting: 4 s in one of 5"), Overall.MeanWaiting, 0.8, 1e-6);
	TestEqual(TEXT("P95 waiting"), Overall.P95Waiting, 4.0, 1e-6);
	TestEqual(TEXT("Mean waiting share"), Overall.MeanWaitingPercent, 4.0 / 12.0 * 100.0 / 5.0, 1e-6);

	// Up to 12 s in about 12 bins: 1 s each, the longest in the last
	TestEqual(TEXT("Histogram bin"), Journeys.HistogramBinSeconds, 1.0, 1e-9);
	if (TestEqual(TEXT("Histogram bins"), Journeys.Histogram.Num(), 13)) {
		int32 Total = 0;
		for (const int32 Count : Journeys.Histogram) {
			Total += Count;
		}
		TestEqual(TEXT("Every completed journey in the histogram"), Total, 5);
		TestEqual(TEXT("2 s in bin 2"), Journeys.Histogram[2], 1);
		TestEqual(TEXT("12 s in the last bin"), Journeys.Histogram[12], 1);
	}
	if (TestEqual(TEXT("One route without spawner or waypoint"), Journeys.Routes.Num(), 1)) {
		TestEqual(TEXT("Unknown origin"), Journeys.Routes[0].Origin, FString(TEXT("(unknown)")));
		TestEqual(TEXT("No destination"), Journeys.Routes[0].Destination, FString(TEXT("(none)")));
		TestEqual(TEXT("Route holds every completed journey"), Journeys.Routes[0].Stats.Count, 5);
	}

	// Trimmed to 3 s: everyone there then started before the recording: partial, not timed
	Track.TrimBefore(3.0);
	const FCrowdReport Trimmed = FCrowdReportBuilder::Build(MakeInput(Track));
	TestEqual(TEXT("Trimmed: none completed"), Trimmed.Journeys.Completed, 0);
	TestEqual(TEXT("Trimmed: the ones there at 3 s that left are partial"), Trimmed.Journeys.Partial, 6);
	TestEqual(TEXT("Trimmed: still inside"), Trimmed.Journeys.StillInside, 2);
	TestEqual(TEXT("Trimmed: nothing timed"), Trimmed.Journeys.Overall.Count, 0);
	TestEqual(TEXT("Trimmed: no histogram"), Trimmed.Journeys.Histogram.Num(), 0);
	TestEqual(TEXT("Trimmed: no routes"), Trimmed.Journeys.Routes.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportJourneyRoutes, "CrowdCrush.Report.Builder.JourneysRoutes", CC_TEST_FLAGS)
bool FCrowdCrushReportJourneyRoutes::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	FReplayAgentTrack Track;
	const FString SpawnerClass = TEXT("/Script/CrowdSim.SpawnerWaypoint");
	const FString WaypointClass = TEXT("/Script/CrowdSim.Waypoint");
	const int32 North = Track.AddPoint(SpawnerClass, TEXT("North"));
	const int32 South = Track.AddPoint(SpawnerClass, TEXT("South"));
	const int32 ExitA = Track.AddPoint(WaypointClass, TEXT("Exit A"));
	const int32 ExitB = Track.AddPoint(WaypointClass, TEXT("Exit B"));

	// All spawned at 1 s and gone by 10 s: North -> Exit A in 2, 4 and 6 s, South -> Exit A in 5 and 7 s
	TArray<FLife> Lives;
	auto AddJourney = [&Lives](int32 Spawner, int32 Seconds, TArray<TPair<int32, int32>> States) {
		FLife& Life = Lives.Add_GetRef(MakeLife(1, 1 + Seconds + 1, Spawner));
		Life.States = MoveTemp(States);
	};
	for (const int32 Seconds : { 2, 4, 6 }) {
		AddJourney(North, Seconds, { { 1, ExitA } });
	}
	for (const int32 Seconds : { 5, 7 }) {
		AddJourney(South, Seconds, { { 1, ExitA } });
	}
	// North heading to Exit B, then to nothing and then to an unknown point: still Exit B, the last one known
	AddJourney(North, 3, { { 1, ExitB }, { 2, INDEX_NONE }, { 3, 999 } });
	// No spawner, no waypoint
	AddJourney(INDEX_NONE, 2, {});
	RecordLives(Track, 12, 1.0, Lives);

	const FCrowdReport Report = FCrowdReportBuilder::Build(MakeInput(Track));
	const TArray<FCrowdReportRoute>& Routes = Report.Journeys.Routes;
	TestTrue(TEXT("The journeys-only build gives the same routes"), SameJourneys(FCrowdReportBuilder::BuildJourneys(Track, MakeInput(Track).Params), Report.Journeys));
	TestEqual(TEXT("All completed"), Report.Journeys.Completed, 7);
	if (!TestEqual(TEXT("One route per spawner and destination"), Routes.Num(), 4)) return false;

	TestEqual(TEXT("Most journeys first: origin"), Routes[0].Origin, FString(TEXT("North")));
	TestEqual(TEXT("Most journeys first: destination"), Routes[0].Destination, FString(TEXT("Exit A")));
	TestEqual(TEXT("North -> Exit A count"), Routes[0].Stats.Count, 3);
	TestEqual(TEXT("North -> Exit A median"), Routes[0].Stats.Median, 4.0, 1e-6);
	TestEqual(TEXT("North -> Exit A mean"), Routes[0].Stats.Mean, 4.0, 1e-6);

	TestEqual(TEXT("Second: South"), Routes[1].Origin, FString(TEXT("South")));
	TestEqual(TEXT("Second: Exit A"), Routes[1].Destination, FString(TEXT("Exit A")));
	TestEqual(TEXT("South -> Exit A count"), Routes[1].Stats.Count, 2);
	TestEqual(TEXT("South -> Exit A median: the lower middle"), Routes[1].Stats.Median, 5.0, 1e-6);
	TestEqual(TEXT("South -> Exit A max"), Routes[1].Stats.Max, 7.0, 1e-6);

	// Ties by name: "(unknown)" before "North"
	TestEqual(TEXT("Unknown spawner"), Routes[2].Origin, FString(TEXT("(unknown)")));
	TestEqual(TEXT("No destination"), Routes[2].Destination, FString(TEXT("(none)")));
	TestEqual(TEXT("North again"), Routes[3].Origin, FString(TEXT("North")));
	TestEqual(TEXT("Last known waypoint"), Routes[3].Destination, FString(TEXT("Exit B")));
	TestEqual(TEXT("North -> Exit B time"), Routes[3].Stats.Mean, 3.0, 1e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportGatesCrossing, "CrowdCrush.Report.Builder.GatesCrossing", CC_TEST_FLAGS)
bool FCrowdCrushReportGatesCrossing::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// 0 to 20 s at 1 Hz, everyone walking at 1 m/s through x = 0 between 4 s and 5 s, a 2 m wide gate there (arrow +X)
	FReplayAgentTrack Track;
	Record(Track, 21, 1.0, [](int32 Sample) {
		const double Forward = -450.0 + 100.0 * Sample;
		return TArray<FVector>{
			FVector(Forward, 0.0, 0.0),	// Counts
			FVector(-Forward, 50.0, 0.0),	// Backwards: doesn't
			FVector(Forward, 300.0, 0.0),	// Beyond its end: doesn't
			FVector(Forward, 1000.0, 0.0),	// Far beyond its end: doesn't
			FVector(Forward, 0.0, 400.0),	// Above it, past the height tolerance: doesn't
			FVector(Forward, 0.0, 200.0)	// Above it, within the tolerance: counts
		};
	});

	FCrowdReportInput Input = MakeInput(Track);
	Input.Gates.Add(MakeGate(TEXT("Gate"), 100.0));
	Input.Gates.Add(MakeGate(TEXT("Turned"), 100.0, 150.0, 180.0));	// Arrow towards -X
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
	if (!TestEqual(TEXT("A result per gate"), Report.Gates.Num(), 2)) return false;

	const FCrowdReportGateResult& Gate = Report.Gates[0];
	TestEqual(TEXT("In input order"), Gate.Name, FString(TEXT("Gate")));
	TestEqual(TEXT("Forward within the plane counts, the rest doesn't"), Gate.Count, 2);
	if (TestEqual(TEXT("A time per crossing"), Gate.CrossingTimes.Num(), 2)) {
		TestEqual(TEXT("Crossed between the samples"), Gate.CrossingTimes[0], 4.5, 1e-3);
	}
	TestEqual(TEXT("Width"), Gate.WidthMetres, 2.f, 1e-4f);
	TestEqual(TEXT("Mean flow: 2 in 20 s"), Gate.MeanFlowPerMinute, 6.f, 1e-3f);
	TestEqual(TEXT("Peak minute"), Gate.PeakMinuteCount, 2);
	TestEqual(TEXT("Peak minute starts"), Gate.PeakMinuteStart, 4.5, 1e-3);
	TestEqual(TEXT("Per metre"), Gate.PeakFlowPerMetre, 1.f, 1e-3f);
	TestEqual(TEXT("1 p/m/min is A"), Gate.Level, TCHAR('A'));
	if (TestEqual(TEXT("Flow per station bucket"), Gate.FlowPerMinute.Num(), Report.StationSeries.Num())) {
		TestEqual(TEXT("2 in the first 5 s: 24 /min"), Gate.FlowPerMinute[0], 24.f, 1e-3f);
		TestEqual(TEXT("None later"), Gate.FlowPerMinute[1], 0.f);
	}

	TestEqual(TEXT("Turned gate: only the one walking towards -X"), Report.Gates[1].Count, 1);

	// Gates without heatmaps: still a report, with journeys
	FCrowdReportInput GatesOnly;
	GatesOnly.Track = &Track;
	GatesOnly.Gates.Add(MakeGate(TEXT("Gate"), 100.0));
	const FCrowdReport GateReport = FCrowdReportBuilder::Build(GatesOnly);
	TestTrue(TEXT("Gates only: valid"), GateReport.bValid);
	TestEqual(TEXT("Gates only: no grids"), GateReport.Grids.Num(), 0);
	if (TestEqual(TEXT("Gates only: the gate"), GateReport.Gates.Num(), 1)) {
		TestEqual(TEXT("Gates only: same count"), GateReport.Gates[0].Count, 2);
	}
	TestEqual(TEXT("Gates only: journeys too (all there start to end)"), GateReport.Journeys.StillInside, 6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportGatesRecross, "CrowdCrush.Report.Builder.GatesRecrossOnce", CC_TEST_FLAGS)
bool FCrowdCrushReportGatesRecross::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// Two agents jittering on the plane: forward at 0.5, 2.5, 4.5, 6.5 and 8.5 s, back in between
	FReplayAgentTrack Track;
	Record(Track, 11, 1.0, [](int32 Sample) {
		const double X = Sample % 2 == 0 ? -10.0 : 10.0;
		return TArray<FVector>{ FVector(X, 20.0, 0.0), FVector(X, -20.0, 0.0) };
	});

	FCrowdReportInput Input = MakeInput(Track);
	Input.Gates.Add(MakeGate(TEXT("Gate"), 100.0));
	Input.Params.RecrossSeconds = 0.f;
	TestEqual(TEXT("Every forward crossing without a re-cross time"), FCrowdReportBuilder::Build(Input).Gates[0].Count, 10);

	// Within 3 s of the last counted: 0.5, 4.5 and 8.5 count, per agent
	Input.Params.RecrossSeconds = 3.f;
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
	TestEqual(TEXT("Re-crossing within the time counts once, per agent"), Report.Gates[0].Count, 6);
	if (TestEqual(TEXT("Times kept"), Report.Gates[0].CrossingTimes.Num(), 6)) {
		TestEqual(TEXT("First"), Report.Gates[0].CrossingTimes[0], 0.5, 1e-3);
		TestEqual(TEXT("Next after the re-cross time"), Report.Gates[0].CrossingTimes[2], 4.5, 1e-3);
		TestEqual(TEXT("Last"), Report.Gates[0].CrossingTimes[5], 8.5, 1e-3);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportGatesPeak, "CrowdCrush.Report.Builder.GatesPeakMinuteAndLOS", CC_TEST_FLAGS)
bool FCrowdCrushReportGatesPeak::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// 0 to 180 s at 1 Hz, one agent per crossing at Second - 0.5 (walking at 1 m/s along +X): three spread out, six
	// within 6 s from 99.5 s, two at the end, in no particular order
	const TArray<int32> Seconds = { 170, 175, 10, 100, 101, 102, 103, 104, 105, 20, 30 };
	FReplayAgentTrack Track;
	Record(Track, 181, 1.0, [&Seconds](int32 Sample) {
		TArray<FVector> Positions;
		for (const int32 Second : Seconds) {
			Positions.Add(FVector(100.0 * (Sample - Second) + 50.0, 0.0, 0.0));
		}
		return Positions;
	});

	FCrowdReportInput Input = MakeInput(Track);
	Input.Gates.Add(MakeGate(TEXT("Wide"), 100.0));
	Input.Gates.Add(MakeGate(TEXT("Narrow"), 5.0));
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
	if (!TestEqual(TEXT("Two gates"), Report.Gates.Num(), 2)) return false;

	const FCrowdReportGateResult& Wide = Report.Gates[0];
	TestEqual(TEXT("Input order"), Wide.Name, FString(TEXT("Wide")));
	TestEqual(TEXT("Every crossing"), Wide.Count, 11);
	TestTrue(TEXT("Crossing times sorted"), Algo::IsSorted(Wide.CrossingTimes));
	if (Wide.CrossingTimes.Num() == 11) {
		TestEqual(TEXT("Earliest"), Wide.CrossingTimes[0], 9.5, 1e-3);
		TestEqual(TEXT("Latest"), Wide.CrossingTimes.Last(), 174.5, 1e-3);
	}
	TestEqual(TEXT("Mean flow: 11 in 3 min"), Wide.MeanFlowPerMinute, 11.f / 3.f, 1e-3f);
	TestEqual(TEXT("Busiest 60 s: the six"), Wide.PeakMinuteCount, 6);
	TestEqual(TEXT("It starts with the first of them"), Wide.PeakMinuteStart, 99.5, 1e-3);
	TestEqual(TEXT("Per metre of 2 m"), Wide.PeakFlowPerMetre, 3.f, 1e-3f);
	TestEqual(TEXT("3 p/m/min is A"), Wide.Level, TCHAR('A'));
	if (TestEqual(TEXT("36 buckets of 5 s"), Wide.FlowPerMinute.Num(), 36)) {
		TestEqual(TEXT("9.5 s: one in bucket 1"), Wide.FlowPerMinute[1], 12.f, 1e-3f);
		TestEqual(TEXT("99.5 s: one in bucket 19"), Wide.FlowPerMinute[19], 12.f, 1e-3f);
		TestEqual(TEXT("100.5 to 104.5 s: five in bucket 20"), Wide.FlowPerMinute[20], 60.f, 1e-3f);
	}

	// 10 cm wide: 60 p/m/min, D (49 to 66)
	const FCrowdReportGateResult& Narrow = Report.Gates[1];
	TestEqual(TEXT("Narrow: same crossings"), Narrow.Count, 11);
	TestEqual(TEXT("Narrow: per metre"), Narrow.PeakFlowPerMetre, 60.f, 0.01f);
	TestEqual(TEXT("Narrow: LOS D"), Narrow.Level, TCHAR('D'));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportGatesLastBucket, "CrowdCrush.Report.Builder.GatesLastBucketOverItsLength", CC_TEST_FLAGS)
bool FCrowdCrushReportGatesLastBucket::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// 0 to 12 s at 1 Hz in 5 s buckets: 0-5, 5-10 and a last one of only 2 s. One crossing at 2.5 s, one at 10.5 s.
	FReplayAgentTrack Track;
	Record(Track, 13, 1.0, [](int32 Sample) {
		return TArray<FVector>{ FVector(100.0 * (Sample - 3) + 50.0, 0.0, 0.0), FVector(100.0 * (Sample - 11) + 50.0, 100.0, 0.0) };
	});
	FCrowdReportInput Input = MakeInput(Track);
	Input.Params.BucketSeconds = 5.f;
	Input.Gates.Add(MakeGate(TEXT("Gate"), 300.0));
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
	if (!TestEqual(TEXT("Three buckets"), Report.Gates[0].FlowPerMinute.Num(), 3)) return false;
	TestEqual(TEXT("A whole bucket: 1 in 5 s = 12 /min"), Report.Gates[0].FlowPerMinute[0], 12.f, 1e-3f);
	TestEqual(TEXT("Nothing in the middle"), Report.Gates[0].FlowPerMinute[1], 0.f);
	TestEqual(TEXT("The last, 2 s long: 1 in 2 s = 30 /min"), Report.Gates[0].FlowPerMinute[2], 30.f, 1e-3f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportMatchesMarkers, "CrowdCrush.Report.Builder.ProblemAreasMatchCongestionMarkers", CC_TEST_FLAGS)
bool FCrowdCrushReportMatchesMarkers::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// 60 s at 2 Hz: E from 5 to 15 s with a 0.5 s dip at 10 s (merged), a 1 s spike at 25 s (too short), F from 40 to 50 s
	FReplayAgentTrack Track;
	Record(Track, 120, 0.5, [](int32 Sample) {
		const double Time = Sample * 0.5;
		const int32 Clustered = (Time >= 5.0 && Time < 15.0 && Time != 10.0) ? 2 : (Time >= 25.0 && Time < 26.0) ? 2 : (Time >= 40.0 && Time < 50.0) ? 3 : 0;
		return Crowd(6, Clustered);
	});
	FCrowdReportInput Input = MakeInput(Track);
	Input.Params.MinCongestionSeconds = 2.f;
	Input.Params.MergeGapSeconds = 1.f;
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);

	// What UCongestionMarkerSubsystem does: each recorded sample measured with the region's probe and tables (the worst
	// cell's level value as the peak), then the scanner at the congestion level's value
	TArray<FDensitySample> Peaks;
	FCrowdReportHeatmapRegion Region = MakeRegion(TEXT("Concourse"));
	const TArray<TArray<FVector>> Samples = ReadBack(Track);
	for (int32 Index = 0; Index < Samples.Num(); ++Index) {
		const FDensityProbeResult Result = Region.Probe.Measure(Samples[Index], &Region.Scales);
		FDensitySample& Peak = Peaks.AddDefaulted_GetRef();
		Peak.Time = Track.GetSampleTime(Track.GetBaseSample() + Index);
		Peak.Peak = Result.PeakLevelValue;
		Peak.Density = Result.PeakDensity;
		Peak.AreaType = Result.PeakAreaType;
		Peak.Location = Result.PeakLocation;
	}
	const TArray<FDensityBreach> Breaches = FDensityBreachScanner::Scan(Peaks, GetCongestionThreshold(Input.Params.CongestionLevel),
		Input.Params.MinCongestionSeconds, Input.Params.MergeGapSeconds);
	TestEqual(TEXT("Two bands: the dip merged, the spike dropped"), Breaches.Num(), 2);

	// The report sorts worst first: compare in time order
	TArray<FCrowdReportProblemArea> Problems = Report.ProblemAreas;
	Problems.Sort([](const FCrowdReportProblemArea& A, const FCrowdReportProblemArea& B) { return A.Start < B.Start; });
	if (!TestEqual(TEXT("A problem area per marker"), Problems.Num(), Breaches.Num())) return false;
	for (int32 Index = 0; Index < Breaches.Num(); ++Index) {
		const FString What = FString::Printf(TEXT("Band %d: "), Index);
		TestEqual(*(What + TEXT("start")), Problems[Index].Start, Breaches[Index].Start);
		TestEqual(*(What + TEXT("end")), Problems[Index].End, Breaches[Index].End);
		TestEqual(*(What + TEXT("peak")), Problems[Index].PeakDensity, Breaches[Index].PeakDensity);
		TestEqual(*(What + TEXT("peak time")), Problems[Index].PeakTime, Breaches[Index].PeakTime);
		TestTrue(*(What + TEXT("peak place")), Problems[Index].PeakLocation.Equals(Breaches[Index].PeakLocation, 1e-3));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportCongestionLevel, "CrowdCrush.Report.Params.CongestionLevel", CC_TEST_FLAGS)
bool FCrowdCrushReportCongestionLevel::RunTest(const FString& Parameters) {
	// The default circulation table is the heatmap's standard walkway table
	const FCrowdLOSTable Walkway = FCrowdLOSTable::Walkway();
	for (const TCHAR Level : { TCHAR('B'), TCHAR('C'), TCHAR('D'), TCHAR('E'), TCHAR('F') }) {
		TestEqual(*FString::Printf(TEXT("Walkway %c = FruinLOS"), Level), Walkway.GetMinDensity(Level), FruinLOS::GetMinDensity(Level));
	}

	// The level as the congestion markers compare it
	FCrowdReportParams Params;
	TestEqual(TEXT("Default: E"), Params.GetEffectiveCongestionLetter(), TCHAR('E'));
	for (const ECongestionLevel Level : { ECongestionLevel::D, ECongestionLevel::E, ECongestionLevel::F }) {
		Params.CongestionLevel = Level;
		TestEqual(*FString::Printf(TEXT("%c: the markers' threshold"), GetCongestionLetter(Level)), Params.GetCongestionThresholdValue(), GetCongestionThreshold(Level));
	}
	Params.CongestionLevel = ECongestionLevel::Off;
	TestTrue(TEXT("Off counts as E"), Params.GetEffectiveCongestionLevel() == ECongestionLevel::E);
	TestEqual(TEXT("Off's letter is E"), Params.GetEffectiveCongestionLetter(), TCHAR('E'));
	TestEqual(TEXT("Off's value is E's"), Params.GetCongestionThresholdValue(), GetCongestionThreshold(ECongestionLevel::E));

	TestTrue(TEXT("Settings: the heatmap's congestion level"), FCrowdReportParams::FromSettings().CongestionLevel == UCrowdHeatmapSettings::Get()->CongestionLevel);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportAreaTypes, "CrowdCrush.Report.Builder.GradedByKindOfArea", CC_TEST_FLAGS)
bool FCrowdCrushReportAreaTypes::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// 30 s at 1 Hz, one agent on the hot cell throughout: 1 person/m², LOS D on a walkway but C on a stairway
	FReplayAgentTrack Track;
	Record(Track, 30, 1.0, [](int32) { return Crowd(0, 1); });

	auto BuildWith = [&](TOptional<EFruinAreaType> HotCellType) {
		FCrowdReportInput Input = MakeInput(Track);
		Input.Params.CongestionLevel = ECongestionLevel::D;
		if (HotCellType) {
			FDensityAreaBox Box;
			Box.Transform = FTransform(HotCell);
			Box.Extent = FVector(40.0, 40.0, 500.0);
			Box.Type = *HotCellType;
			Input.HeatmapRegions[0].Probe.SetAreaTypes({ Box });
		}
		return FCrowdReportBuilder::Build(Input);
	};

	const FCrowdReport Walkway = BuildWith({});
	TestEqual(TEXT("Walkway: D"), Walkway.WorstCellLevel, TCHAR('D'));
	TestEqual(TEXT("Walkway: graded D"), Walkway.OverallGrade, TCHAR('D'));
	if (TestEqual(TEXT("Walkway: a problem area at D"), Walkway.ProblemAreas.Num(), 1)) {
		TestEqual(TEXT("Its level"), Walkway.ProblemAreas[0].PeakLevel, TCHAR('D'));
		TestTrue(TEXT("Its kind of area"), Walkway.ProblemAreas[0].PeakAreaType == EFruinAreaType::Walkway);
		TestEqual(TEXT("Its density"), Walkway.ProblemAreas[0].PeakDensity, 1.f, 1e-3f);
	}

	const FCrowdReport Stairway = BuildWith(EFruinAreaType::Stairway);
	TestEqual(TEXT("Stairway: the same density"), Stairway.WorstCellDensity, 1.f, 1e-3f);
	TestEqual(TEXT("Stairway: C"), Stairway.WorstCellLevel, TCHAR('C'));
	TestTrue(TEXT("Stairway: its kind of area"), Stairway.WorstCellAreaType == EFruinAreaType::Stairway);
	TestEqual(TEXT("Stairway: graded C"), Stairway.OverallGrade, TCHAR('C'));
	TestEqual(TEXT("Stairway: no time at D"), Stairway.SecondsAtOrAbove[GetCrowdLOSIndex('D')], 0.0);
	TestTrue(TEXT("Stairway: no problem area"), Stairway.ProblemAreas.IsEmpty());

	// A queuing cell denser than a walkway cell can still be the better one: the KPI is the worst spot, the series the densest
	{
		FReplayAgentTrack Mixed;
		Record(Mixed, 10, 1.0, [](int32) {
			TArray<FVector> Positions = Crowd(0, 2);	// Walkway at 2 p/m²: E
			const FVector QueueCell(-550, -550, 0);
			Positions.Append({ QueueCell, QueueCell, QueueCell });	// Queuing at 3 p/m²: D
			return Positions;
		});
		FCrowdReportInput Input = MakeInput(Mixed);
		FDensityAreaBox Queue;
		Queue.Transform = FTransform(FVector(-550, -550, 0));
		Queue.Extent = FVector(40.0, 40.0, 500.0);
		Queue.Type = EFruinAreaType::Queuing;
		Input.HeatmapRegions[0].Probe.SetAreaTypes({ Queue });
		const FCrowdReport Report = FCrowdReportBuilder::Build(Input);
		TestEqual(TEXT("Mixed: the worst spot is the walkway"), Report.WorstCellDensity, 2.f, 1e-3f);
		TestEqual(TEXT("Mixed: at E"), Report.WorstCellLevel, TCHAR('E'));
		TestEqual(TEXT("Mixed: the series' peak is the densest cell"), FMath::Max(Report.StationSeries.PeakDensity), 3.f, 1e-3f);
	}

	// The grid keeps the cells' kinds of area, so its picture colours the stairway by its own table
	if (!TestEqual(TEXT("One grid"), Stairway.Grids.Num(), 1)) return false;
	const FCrowdReportDensityGrid& Grid = Stairway.Grids[0];
	const int32 Cell = MakeRegion(TEXT("Concourse")).Probe.GetCellIndex(HotCell);
	if (!TestTrue(TEXT("Area types per cell"), Grid.AreaTypes.IsValidIndex(Cell))) return false;
	TestTrue(TEXT("The hot cell is a stairway"), Grid.AreaTypes[Cell] == EFruinAreaType::Stairway);
	TestTrue(TEXT("Others are walkways"), Grid.AreaTypes[0] == EFruinAreaType::Walkway);
	TArray<FColor> Pixels;
	FIntPoint Size;
	CrowdReportPictures::MakeGridPixels(Grid, FColor(0, 0, 0, 0), Pixels, Size);
	const int32 CellX = Cell % Grid.GridX;
	const int32 CellY = Cell / Grid.GridX;
	if (TestEqual(TEXT("A picture"), Pixels.Num(), Grid.GridX * Grid.GridY)) {
		TestTrue(TEXT("Hot cell drawn at C"), Pixels[(Grid.GridX - 1 - CellX) * Size.X + CellY] == CrowdReportStyle::GetLOSColor('C'));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportLevelBands, "CrowdCrush.Report.Builder.LevelBands", CC_TEST_FLAGS)
bool FCrowdCrushReportLevelBands::RunTest(const FString& Parameters) {
	using namespace ReportTestUtil;
	// Two levels of one heatmap as FDensityProbe::FromHeatmapLevels makes them: the lower band from -500 to 0 cm (its top
	// not in it), the upper from 0 to 500. One agent stands exactly on the boundary; from 10 s, 3 more crowd the upper level
	FReplayAgentTrack Track;
	Record(Track, 30, 1.0, [](int32 Sample) {
		TArray<FVector> Positions = { FVector(-550, -550, 0) };
		if (Sample >= 10) {
			Positions.Append({ HotCell + FVector(0, 0, 200), HotCell + FVector(0, 0, 200), HotCell + FVector(0, 0, 200) });
		}
		return Positions;
	});

	FCrowdReportInput Input = MakeInput(Track);
	Input.HeatmapRegions.Reset();
	const FVector BandExtent(RegionExtent.X, RegionExtent.Y, 250.0);
	FCrowdReportHeatmapRegion& Lower = Input.HeatmapRegions.AddDefaulted_GetRef();
	Lower.Name = TEXT("Concourse · Level 1");
	Lower.Probe.Configure(FTransform(FVector(0, 0, -250)), BandExtent, 100.f);
	Lower.Probe.SetIncludesTop(false);
	FCrowdReportHeatmapRegion& Upper = Input.HeatmapRegions.AddDefaulted_GetRef();
	Upper.Name = TEXT("Concourse · Level 2");
	Upper.Probe.Configure(FTransform(FVector(0, 0, 250)), BandExtent, 100.f);
	const FCrowdReport Report = FCrowdReportBuilder::Build(Input);

	TestEqual(TEXT("The agent on the boundary counts once"), Report.StationSeries.AgentCounts[0], 1);
	TestEqual(TEXT("Then four"), Report.PeakAgents, 4);
	if (TestEqual(TEXT("A grid per level"), Report.Grids.Num(), 2)) {
		TestEqual(TEXT("Nobody measured on the lower level: the boundary is the upper one's"), FMath::Max(Report.Grids[0].MaxDensity), 0.f);
	}
	if (TestEqual(TEXT("One problem area"), Report.ProblemAreas.Num(), 1)) {
		TestEqual(TEXT("On the upper level"), Report.ProblemAreas[0].HeatmapRegionName, FString(TEXT("Concourse · Level 2")));
		TestEqual(TEXT("Its peak"), Report.ProblemAreas[0].PeakDensity, 3.f, 1e-3f);
	}
	return true;
}

#endif
