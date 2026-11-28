// Congestion markers on the replay timeline (UCongestionMarkerSubsystem)

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CongestionMarkerSubsystem.h"
#include "DensityHeatmap.h"
#include "FruinScale.h"
#include "Kismet/GameplayStatics.h"
#include "MassCommonFragments.h"

namespace CongestionTestUtil {
	// 1 m cells over 60 x 60 m: cell centres at ..., 450, 550, ... (the grid starts at -3000)
	const FVector ClusterCentre(550, 550, 0);
	const FVector HeatmapExtent(3000, 3000, 500);

	ADensityHeatmap* SpawnHeatmap(UWorld& World) {
		ADensityHeatmap* Heatmap = World.SpawnActor<ADensityHeatmap>(FVector::ZeroVector, FRotator::ZeroRotator);
		if (Heatmap) {
			Heatmap->SetArea(FVector::ZeroVector, HeatmapExtent);
		}
		return Heatmap;
	}

	/** Spread: 3 m apart on cell corners (a quarter of an agent per cell). Clustered: all within 40 cm of ClusterCentre. */
	void PlaceAgents(UWorld& World, TConstArrayView<FMassEntityHandle> Agents, bool bClustered) {
		FMassEntityManager& Entities = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
		for (int32 Index = 0; Index < Agents.Num(); ++Index) {
			FTransformFragment* Transform = Entities.GetFragmentDataPtr<FTransformFragment>(Agents[Index]);
			const FVector Location = bClustered
				? ClusterCentre + FVector((Index % 5) * 20.0 - 40.0, (Index / 5) * 20.0 - 30.0, 0.0)
				: FVector(-2000.0 + (Index % 10) * 300.0, -2000.0 + (Index / 10) * 300.0, 0.0);
			if (Transform) Transform->GetMutableTransform().SetLocation(Location);
		}
	}

	/** Twenty agents of one batch, or none if the run couldn't be set up */
	TArray<FMassEntityHandle> SpawnTwenty(UWorld& World, CrowdCrushTests::FReplayRun& Run) {
		Run.PlaceExit();
		Run.PlaceSpawner();
		if (!Run.Spawner) return {};
		Run.Spawner->batchCount = 20;
		Run.SpawnBatch();
		TArray<FMassEntityHandle> Agents = CrowdCrushTests::FindStepAgents(World);
		return Agents.Num() == 20 ? Agents : TArray<FMassEntityHandle>();
	}

	/** Records a sample every Step seconds from Step to EndTime, packed together while Clustered(Time) says so */
	void Record(UWorld& World, CrowdCrushTests::FReplayRun& Run, TConstArrayView<FMassEntityHandle> Agents, double Step, double EndTime,
		TFunctionRef<bool(double Time)> Clustered) {
		for (int32 Index = 1; Index * Step <= EndTime + 0.001; ++Index) {
			const double Time = Index * Step;
			PlaceAgents(World, Agents, Clustered(Time));
			Run.Advance(Time);
		}
	}

	bool SameSamples(TConstArrayView<FDensitySample> A, TConstArrayView<FDensitySample> B) {
		if (A.Num() != B.Num()) return false;
		for (int32 Index = 0; Index < A.Num(); ++Index) {
			if (A[Index].Time != B[Index].Time || A[Index].Peak != B[Index].Peak || !A[Index].Location.Equals(B[Index].Location)) return false;
		}
		return true;
	}

	TArray<FReplayTimelineMarker> GetMarkers(const UCrowdReplaySubsystem& Replay) {
		const TArray<FReplayTimelineMarker>* Markers = Replay.GetMarkers().Find(UCongestionMarkerSubsystem::MarkerSource);
		return Markers ? *Markers : TArray<FReplayTimelineMarker>();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCongestionMarks, "CrowdCrush.Replay.Congestion.MarksDenseMoment", CC_TEST_FLAGS)
bool FCrowdCrushCongestionMarks::RunTest(const FString& Parameters) {
	using namespace CongestionTestUtil;
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UCongestionMarkerSubsystem* Congestion = World.GetSubsystem<UCongestionMarkerSubsystem>();
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Congestion subsystem exists"), Congestion)) return false;

	if (!TestNotNull(TEXT("Heatmap spawned"), SpawnHeatmap(World))) return false;
	Congestion->SetLevelTicked(ECongestionLevel::E, true);	// One marker per stretch; all levels are checked below

	const TArray<FMassEntityHandle> Agents = SpawnTwenty(World, Run);
	if (!TestEqual(TEXT("Twenty agents"), Agents.Num(), 20)) return false;

	// Packed together from 1 s to 3.5 s, spread out before and after
	Record(World, Run, Agents, 0.5, 5.0, [](double Time) { return Time >= 0.99 && Time <= 3.51; });
	Congestion->Update();

	TestTrue(TEXT("Every sample measured"), Congestion->GetSamples().Num() >= 10);
	const TArray<FReplayTimelineMarker>* Markers = Run.Replay->GetMarkers().Find(UCongestionMarkerSubsystem::MarkerSource);
	if (TestTrue(TEXT("One congestion marker"), Markers && Markers->Num() == 1)) {
		const FReplayTimelineMarker& Marker = (*Markers)[0];
		TestEqual(TEXT("Starts when they pack together"), Marker.Start, 1.0, 0.3);
		TestEqual(TEXT("Ends when they spread out"), Marker.End, 3.5, 0.6);
		TestTrue(TEXT("Has a focus"), Marker.Focus.IsSet());
		if (Marker.Focus.IsSet()) {
			TestTrue(TEXT("Focus on the cluster"), FVector::Dist2D(Marker.Focus.GetValue(), ClusterCentre) <= 100.0);
		}
		TestFalse(TEXT("Labelled"), Marker.Label.IsEmpty());
		TestTrue(TEXT("In E's colour"), Marker.Color == FLinearColor(FruinLOS::GetColor(TEXT('E'))));
	}

	// Filter cleared: every level marked (about 20 people in a square metre crosses F), mildest first, each in its colour,
	// a worse level's stretch inside the milder one's
	Congestion->ClearLevelFilter();
	TestTrue(TEXT("Cleared"), Congestion->IsFilterCleared());
	TArray<FReplayTimelineMarker> All = GetMarkers(*Run.Replay);
	if (TestEqual(TEXT("One marker per level when cleared"), All.Num(), 3)) {
		const TCHAR Letters[] = { TEXT('D'), TEXT('E'), TEXT('F') };
		for (int32 Index = 0; Index < 3; ++Index) {
			TestTrue(*FString::Printf(TEXT("Marker %d in %c's colour"), Index, Letters[Index]), All[Index].Color == FLinearColor(FruinLOS::GetColor(Letters[Index])));
		}
		TestTrue(TEXT("E inside D"), All[1].Start >= All[0].Start && All[1].End <= All[0].End);
		TestTrue(TEXT("F inside E"), All[2].Start >= All[1].Start && All[2].End <= All[1].End);
		const TConstArrayView<ECongestionLevel> Levels = Congestion->GetMarkerLevels();
		TestTrue(TEXT("Marker levels in order"), Levels.Num() == 3 && Levels[0] == ECongestionLevel::D && Levels[1] == ECongestionLevel::E
			&& Levels[2] == ECongestionLevel::F);
	}

	// Only the ticked levels
	Congestion->SetLevelTicked(ECongestionLevel::F, true);
	All = GetMarkers(*Run.Replay);
	TestTrue(TEXT("Only F"), All.Num() == 1 && All[0].Color == FLinearColor(FruinLOS::GetColor(TEXT('F'))));
	Congestion->SetLevelTicked(ECongestionLevel::E, true);
	TestEqual(TEXT("E and F"), GetMarkers(*Run.Replay).Num(), 2);
	Congestion->SetLevelTicked(ECongestionLevel::E, false);
	Congestion->SetLevelTicked(ECongestionLevel::F, false);
	TestTrue(TEXT("Unticking all clears the filter"), Congestion->IsFilterCleared());
	TestEqual(TEXT("All levels again"), GetMarkers(*Run.Replay).Num(), 3);

	// A new recording: measured again, nothing congested in it
	Run.Replay->ResetRecording();
	Congestion->Update();
	Markers = Run.Replay->GetMarkers().Find(UCongestionMarkerSubsystem::MarkerSource);
	TestTrue(TEXT("Markers gone with the recording"), !Markers || Markers->IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCongestionBudget, "CrowdCrush.Replay.Congestion.BudgetedUpdate", CC_TEST_FLAGS)
bool FCrowdCrushCongestionBudget::RunTest(const FString& Parameters) {
	using namespace CongestionTestUtil;
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UCongestionMarkerSubsystem* Congestion = World.GetSubsystem<UCongestionMarkerSubsystem>();
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Congestion subsystem exists"), Congestion)) return false;
	ADensityHeatmap* Heatmap = SpawnHeatmap(World);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;
	Congestion->SetLevelTicked(ECongestionLevel::E, true);	// One marker per stretch

	const TArray<FMassEntityHandle> Agents = SpawnTwenty(World, Run);
	if (!TestEqual(TEXT("Twenty agents"), Agents.Num(), 20)) return false;

	// 20 s at 10 Hz, packed together twice: the second time is several chunks in
	Record(World, Run, Agents, 0.1, 20.0, [](double Time) { return (Time >= 0.99 && Time <= 3.51) || (Time >= 11.99 && Time <= 15.01); });
	const FReplayAgentTrack& Track = Run.Replay->GetAgentTrack();
	const int32 Recorded = Track.GetEndSample() - Track.GetBaseSample();
	TestTrue(TEXT("More samples than one chunk"), Recorded > 2 * UCongestionMarkerSubsystem::MeasureChunkSamples);

	// A budget too small for anything: one chunk per call, until it has caught up
	int32 Calls = 0;
	for (; Calls < 1000 && Congestion->GetSamples().Num() < Recorded; ++Calls) {
		Congestion->Update(1e-9);
	}
	TestTrue(TEXT("Took more than one call"), Calls > 1);
	const TArray<FDensitySample> Budgeted(Congestion->GetSamples());
	const TArray<FReplayTimelineMarker> BudgetedMarkers = GetMarkers(*Run.Replay);
	TestEqual(TEXT("Both congested stretches marked"), BudgetedMarkers.Num(), 2);

	// The heatmap's area changes: measured again from the start
	const int32 FullMeasures = Congestion->GetFullMeasureCount();
	Heatmap->SetArea(FVector::ZeroVector, HeatmapExtent + FVector(0, 0, 100));
	Congestion->Update(1e-9);
	TestEqual(TEXT("A new area measures everything again"), Congestion->GetFullMeasureCount(), FullMeasures + 1);
	TestTrue(TEXT("Not caught up after one chunk"), Congestion->GetSamples().Num() < Recorded);
	TestTrue(TEXT("The markers shown stay until it has caught up"), GetMarkers(*Run.Replay) == BudgetedMarkers);

	// Back to the first area, all at once: the same as measured in chunks
	Heatmap->SetArea(FVector::ZeroVector, HeatmapExtent);
	Congestion->Update(0.0);
	TestEqual(TEXT("Measured again"), Congestion->GetFullMeasureCount(), FullMeasures + 2);
	TestTrue(TEXT("Same samples as in chunks"), SameSamples(Congestion->GetSamples(), Budgeted));
	TestTrue(TEXT("Same markers as in chunks"), GetMarkers(*Run.Replay) == BudgetedMarkers);

	// Nothing changed: nothing measured again
	Congestion->Update(0.0);
	TestEqual(TEXT("Unchanged heatmaps aren't measured again"), Congestion->GetFullMeasureCount(), FullMeasures + 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCongestionNeedsHeatmap, "CrowdCrush.Replay.Congestion.NeedsHeatmap", CC_TEST_FLAGS)
bool FCrowdCrushCongestionNeedsHeatmap::RunTest(const FString& Parameters) {
	using namespace CongestionTestUtil;
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UCongestionMarkerSubsystem* Congestion = World.GetSubsystem<UCongestionMarkerSubsystem>();
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Congestion subsystem exists"), Congestion)) return false;
	Congestion->SetLevelTicked(ECongestionLevel::E, true);	// One marker per stretch

	const TArray<FMassEntityHandle> Agents = SpawnTwenty(World, Run);
	if (!TestEqual(TEXT("Twenty agents"), Agents.Num(), 20)) return false;
	Record(World, Run, Agents, 0.5, 5.0, [](double Time) { return Time >= 0.99 && Time <= 3.51; });

	// Without a heatmap nothing is measured
	Congestion->Update();
	TestEqual(TEXT("Nothing measured without a heatmap"), Congestion->GetSamples().Num(), 0);
	TestTrue(TEXT("No markers without a heatmap"), GetMarkers(*Run.Replay).IsEmpty());

	// One placed: the whole recording is measured
	ADensityHeatmap* Heatmap = SpawnHeatmap(World);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;
	Congestion->Update();
	TestEqual(TEXT("Marked once there is a heatmap"), GetMarkers(*Run.Replay).Num(), 1);

	// The last one gone: so are the markers
	Heatmap->Destroy();
	Congestion->Update();
	TestEqual(TEXT("Nothing measured once it's gone"), Congestion->GetSamples().Num(), 0);
	TestTrue(TEXT("Markers gone with the last heatmap"), GetMarkers(*Run.Replay).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCongestionKeepsBeforeCut, "CrowdCrush.Replay.Congestion.KeepsSamplesBeforeCut", CC_TEST_FLAGS)
bool FCrowdCrushCongestionKeepsBeforeCut::RunTest(const FString& Parameters) {
	using namespace CongestionTestUtil;
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UCongestionMarkerSubsystem* Congestion = World.GetSubsystem<UCongestionMarkerSubsystem>();
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Congestion subsystem exists"), Congestion)) return false;
	if (!TestNotNull(TEXT("Heatmap spawned"), SpawnHeatmap(World))) return false;
	Congestion->SetLevelTicked(ECongestionLevel::E, true);	// One marker per stretch

	const TArray<FMassEntityHandle> Agents = SpawnTwenty(World, Run);
	if (!TestEqual(TEXT("Twenty agents"), Agents.Num(), 20)) return false;
	Record(World, Run, Agents, 0.5, 5.0, [](double Time) { return Time >= 0.99 && Time <= 3.51; });
	Congestion->Update();
	const TArray<FDensitySample> Before(Congestion->GetSamples());
	const TArray<FReplayTimelineMarker> MarkersBefore = GetMarkers(*Run.Replay);
	if (!TestEqual(TEXT("Marked before the cut"), MarkersBefore.Num(), 1)) return false;
	const int32 FullMeasures = Congestion->GetFullMeasureCount();

	// Edited between two samples, then Run from Here: the recording is cut there and a sample made at the cut
	constexpr double CutTime = 3.75;
	Run.Replay->Seek(CutTime);
	Run.Replay->SettleSeek();
	Run.Exit->SetActorLocation(FVector(1000, 50, 0));
	FString Message;
	TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));
	TestEqual(TEXT("The recording was cut"), Run.Replay->GetEndTime(), CutTime);

	Congestion->Update();
	TestEqual(TEXT("A cut doesn't measure everything again"), Congestion->GetFullMeasureCount(), FullMeasures);
	TConstArrayView<FDensitySample> After = Congestion->GetSamples();
	int32 Kept = 0;
	while (Kept < Before.Num() && Before[Kept].Time < CutTime) {
		++Kept;
	}
	if (TestEqual(TEXT("The samples before the cut and the one at it"), After.Num(), Kept + 1)) {
		TestTrue(TEXT("The samples before the cut unchanged"), SameSamples(After.Left(Kept), TConstArrayView<FDensitySample>(Before).Left(Kept)));
		TestEqual(TEXT("The sample at the cut measured"), After.Last().Time, CutTime);
	}
	const TArray<FReplayTimelineMarker> MarkersAfter = GetMarkers(*Run.Replay);
	if (TestEqual(TEXT("Still marked"), MarkersAfter.Num(), 1)) {
		TestEqual(TEXT("Same start"), MarkersAfter[0].Start, MarkersBefore[0].Start);
	}

	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCongestionAdjacentMarker, "CrowdCrush.Replay.Congestion.AdjacentMarker", CC_TEST_FLAGS)
bool FCrowdCrushCongestionAdjacentMarker::RunTest(const FString& Parameters) {
	// Starts 20, 2, 10 (out of order); with a 3 s lead from a recording starting at 0 they land at 17, 0 (not -1) and 7
	TArray<FReplayTimelineMarker> Markers;
	for (const double Start : { 20.0, 2.0, 10.0 }) {
		FReplayTimelineMarker& Marker = Markers.AddDefaulted_GetRef();
		Marker.Start = Start;
		Marker.End = Start + 1.0;
	}
	constexpr double Lead = 3.0;
	auto Find = [&](double Head, bool bForward) {
		const FReplayTimelineMarker* Found = UCongestionMarkerSubsystem::FindAdjacentMarker(Markers, Head, Lead, 0.0, bForward);
		return Found ? Found->Start : -1.0;
	};

	TestNull(TEXT("Nothing in an empty list"), UCongestionMarkerSubsystem::FindAdjacentMarker(TConstArrayView<FReplayTimelineMarker>(), 5.0, Lead, 0.0, true));
	TestEqual(TEXT("At the start: nothing before"), Find(0.0, false), -1.0);
	TestEqual(TEXT("At the start, where the first lands: the next is the second"), Find(0.0, true), 10.0);
	TestEqual(TEXT("Just after jumping to 10: next is 20"), Find(7.0, true), 20.0);
	TestEqual(TEXT("Just after jumping to 10: previous is 2"), Find(7.0, false), 2.0);
	TestEqual(TEXT("Between landings: next"), Find(8.0, true), 20.0);
	TestEqual(TEXT("Between landings: previous"), Find(8.0, false), 10.0);
	TestEqual(TEXT("Just after jumping to 20: nothing after"), Find(17.0, true), -1.0);
	TestEqual(TEXT("Just after jumping to 20: previous is 10"), Find(17.0, false), 10.0);
	TestEqual(TEXT("Past the last: previous is the last"), Find(30.0, false), 20.0);
	TestEqual(TEXT("Past the last: nothing after"), Find(30.0, true), -1.0);
	return true;
}

#endif
