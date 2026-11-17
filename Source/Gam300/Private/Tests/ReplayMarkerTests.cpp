// Tests of the replay timeline's markers and recording revision, and of the heatmaps replayed by their own track.

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdReplaySettings.h"
#include "DensityHeatmap.h"
#include "HAL/FileManager.h"
#include "HeatmapReplayTrack.h"
#include "Kismet/GameplayStatics.h"
#include "LayoutReplayTrack.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayMarkersBySource, "CrowdCrush.Replay.Markers.SetAndClearBySource", CC_TEST_FLAGS)
bool FCrowdCrushReplayMarkersBySource::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Replay exists"), Replay)) return false;

	const FName Congestion(TEXT("Congestion"));
	const FName Gates(TEXT("Gates"));
	FReplayTimelineMarker Jam;
	Jam.Start = 1.0;
	Jam.End = 3.0;
	Jam.Label = TEXT("Jam");
	Jam.Focus = FVector(100, 0, 0);
	Replay->SetMarkers(Congestion, { Jam, Jam });
	Replay->SetMarkers(Gates, { FReplayTimelineMarker() });
	TestEqual(TEXT("Two sources"), Replay->GetMarkers().Num(), 2);
	const TArray<FReplayTimelineMarker>* CongestionMarkers = Replay->GetMarkers().Find(Congestion);
	TestTrue(TEXT("The first source's own list"), CongestionMarkers && CongestionMarkers->Num() == 2 && (*CongestionMarkers)[0].Label == TEXT("Jam"));

	// Markers compare field by field
	FReplayTimelineMarker Other = Jam;
	TestTrue(TEXT("A copy is equal"), Other == Jam);
	Other.Focus.Reset();
	TestFalse(TEXT("The focus counts"), Other == Jam);
	Other = Jam;
	Other.Label = TEXT("jam");
	TestFalse(TEXT("The label counts, case too"), Other == Jam);

	// The same list again leaves the stored one alone (its array isn't replaced)
	const FReplayTimelineMarker* Stored = CongestionMarkers ? CongestionMarkers->GetData() : nullptr;
	Replay->SetMarkers(Congestion, { Jam, Jam });
	CongestionMarkers = Replay->GetMarkers().Find(Congestion);
	TestTrue(TEXT("An unchanged list is kept"), CongestionMarkers && CongestionMarkers->GetData() == Stored);

	// Setting again replaces only that source's list
	Replay->SetMarkers(Congestion, { Jam });
	CongestionMarkers = Replay->GetMarkers().Find(Congestion);
	TestTrue(TEXT("Replaced"), CongestionMarkers && CongestionMarkers->Num() == 1);
	TestTrue(TEXT("The other source untouched"), Replay->GetMarkers().Contains(Gates) && Replay->GetMarkers()[Gates].Num() == 1);

	Replay->ClearMarkers(Congestion);
	TestFalse(TEXT("Cleared source gone"), Replay->GetMarkers().Contains(Congestion));
	TestTrue(TEXT("Other source kept"), Replay->GetMarkers().Contains(Gates));
	Replay->ClearMarkers(Congestion);
	TestTrue(TEXT("Clearing a source without markers changes nothing"), Replay->GetMarkers().Num() == 1 && Replay->GetMarkers().Contains(Gates));

	// A new recording leaves them to their source (it recomputes from the revision)
	Replay->ResetRecording();
	TestTrue(TEXT("Kept over a new recording"), Replay->GetMarkers().Contains(Gates));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayRevision, "CrowdCrush.Replay.Markers.RevisionBumps", CC_TEST_FLAGS)
bool FCrowdCrushReplayRevision::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Layout exists"), Run.Layout)) return false;

	const FString Directory = FPaths::AutomationTransientDir() / (TEXT("CrowdCrushReplay_") + FGuid::NewGuid().ToString());
	UCrowdReplaySubsystem::SetReplayDirectoryOverride(Directory);
	ON_SCOPE_EXIT {
		UCrowdReplaySubsystem::SetReplayDirectoryOverride(FString());
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};

	uint32 Revision = Run.Replay->GetRecordingRevision();
	Run.Replay->ResetRecording();
	TestTrue(TEXT("A new recording bumps it"), Run.Replay->GetRecordingRevision() != Revision);

	Run.PlaceExit();
	Run.PlaceSpawner();
	if (!TestNotNull(TEXT("Exit placed"), Run.Exit) || !TestNotNull(TEXT("Spawner placed"), Run.Spawner)) return false;
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.SpawnBatch();
	Run.Advance(2.0);

	// Recording on and scrubbing don't change history
	Revision = Run.Replay->GetRecordingRevision();
	Run.Replay->Seek(1.0);
	Run.Replay->SettleSeek();
	TestEqual(TEXT("Seeking keeps it"), Run.Replay->GetRecordingRevision(), Revision);

	// The samples as they were before the cut (scrubbing has recorded the end already)
	const FReplayAgentTrack& Agents = Run.Replay->GetAgentTrack();
	const int32 BaseBefore = Agents.GetBaseSample();
	const TArray<double> TimesBefore(Agents.GetSampleTimes());
	if (!TestTrue(TEXT("Samples after the cut"), !TimesBefore.IsEmpty() && TimesBefore.Last() > 1.0)) return false;

	// Edited at the head, then Run from Here: what came after is dropped, what came before kept as it was
	Run.Exit->SetActorLocation(FVector(1000, 50, 0));
	FString Message;
	TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));
	TestEqual(TEXT("The recording was cut"), Run.Replay->GetEndTime(), 1.0);
	TestEqual(TEXT("Cutting the recording keeps it"), Run.Replay->GetRecordingRevision(), Revision);
	TestEqual(TEXT("The cut keeps the base sample"), Agents.GetBaseSample(), BaseBefore);
	const int32 EndAfterCut = Agents.GetEndSample();
	if (!TestTrue(TEXT("Samples after the cut are gone"), EndAfterCut > BaseBefore && EndAfterCut < BaseBefore + TimesBefore.Num())) return false;
	TestEqual(TEXT("The last sample is at the cut"), Agents.GetSampleTime(EndAfterCut - 1), 1.0);
	for (int32 Sample = BaseBefore; Sample < EndAfterCut; ++Sample) {
		if (TimesBefore[Sample - BaseBefore] <= 1.0) {
			TestEqual(TEXT("Samples up to the cut unchanged"), Agents.GetSampleTime(Sample), TimesBefore[Sample - BaseBefore]);
		}
	}

	// Recording on reuses the indices after the cut, at other times: that's how a source sees the cut
	Run.Advance(2.5);
	if (TestTrue(TEXT("Recorded on"), Agents.GetEndSample() > EndAfterCut)) {
		TestTrue(TEXT("A reused index has another time"), Agents.GetSampleTime(EndAfterCut) != TimesBefore[EndAfterCut - BaseBefore]);
	}

	// Trimmed at the cap: the oldest samples go, the rest keep their index and time
	UCrowdReplaySettings* Settings = GetMutableDefault<UCrowdReplaySettings>();
	const float MaxMinutes = Settings->MaxRecordedMinutes;
	Settings->MaxRecordedMinutes = 1.f;
	ON_SCOPE_EXIT { Settings->MaxRecordedMinutes = MaxMinutes; };
	const int32 EndBeforeTrim = Agents.GetEndSample();
	Run.Advance(100.0);
	TestTrue(TEXT("Trimmed"), Run.Replay->GetStartTime() > 0.0 && Agents.GetBaseSample() > BaseBefore);
	TestEqual(TEXT("Trimming keeps it"), Run.Replay->GetRecordingRevision(), Revision);
	TestEqual(TEXT("The new sample after the kept ones"), Agents.GetEndSample(), EndBeforeTrim + 1);
	TestEqual(TEXT("Kept samples keep their index"), Agents.GetSampleTime(EndBeforeTrim), 100.0);
	Settings->MaxRecordedMinutes = MaxMinutes;	// Before the load below (also put back on an early return)

	// A file loaded replaces the recording
	const FString File = UCrowdReplaySubsystem::GetReplayFilePath(TEXT("Revision"));
	if (!TestTrue(TEXT("Saved"), Run.Replay->SaveToFile(File, Message))) return false;
	Revision = Run.Replay->GetRecordingRevision();
	if (!TestTrue(TEXT("Loaded"), Run.Replay->LoadFromFile(File, Message))) return false;
	TestTrue(TEXT("Loading bumps it"), Run.Replay->GetRecordingRevision() != Revision);
	Revision = Run.Replay->GetRecordingRevision();
	Run.Replay->ResetRecording();
	TestTrue(TEXT("A reset after a load bumps it"), Run.Replay->GetRecordingRevision() != Revision);

	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayHeatmapTrack, "CrowdCrush.Replay.Heatmap.TrackRegistered", CC_TEST_FLAGS)
bool FCrowdCrushReplayHeatmapTrack::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Layout exists"), Run.Layout)) return false;
	ULayoutReplaySubsystem* LayoutReplay = World.GetSubsystem<ULayoutReplaySubsystem>();
	FHeatmapReplayTrack* Track = LayoutReplay ? LayoutReplay->GetHeatmapTrack() : nullptr;
	if (!TestNotNull(TEXT("The heatmap track is registered"), Track)) return false;
	TestTrue(TEXT("Its name in files"), Track->GetTrackName() == FName(TEXT("Heatmaps")));

	ADensityHeatmap* Heatmap = World.SpawnActor<ADensityHeatmap>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;

	// A batch at the spawner (the origin), recorded at 1 s and 2 s
	Run.PlaceExit();
	Run.PlaceSpawner();
	if (!TestNotNull(TEXT("Exit placed"), Run.Exit) || !TestNotNull(TEXT("Spawner placed"), Run.Spawner)) return false;
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.Advance(2.0);

	// An empty live map, so only the replay can fill it
	Heatmap->AddRecordedSample({}, 0.0);
	Heatmap->RefreshDisplay();
	TestEqual(TEXT("Empty before scrubbing"), Heatmap->GetPeakDensity(), 0.f);

	// Scrubbing from the live end: the heatmaps show that end already, nothing to rebuild
	Run.Replay->BeginScrub();
	TestEqual(TEXT("Shows the live end"), Track->GetCumulativeTime(), Run.Replay->GetEndTime());

	Run.Replay->Seek(1.0);
	TestTrue(TEXT("A seek shows the recorded crowd on the live map"), Heatmap->GetPeakDensity() > 0.f);
	Run.Replay->SettleSeek();
	TestEqual(TEXT("Letting go rebuilds the cumulative map for the head"), Track->GetCumulativeTime(), 1.0);

	FString Message;
	TestTrue(TEXT("Live"), Run.Replay->ReturnToLive(Message));
	TestEqual(TEXT("Live rebuilds the cumulative map for the end"), Track->GetCumulativeTime(), Run.Replay->GetEndTime());
	TestTrue(TEXT("The live map shows the end's crowd"), Heatmap->GetPeakDensity() > 0.f);

	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

#endif
