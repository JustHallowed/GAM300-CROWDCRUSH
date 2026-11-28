// Tests of the analysis report in a world (UCrowdReportSubsystem, LayoutEditor) and its pictures without one
// (CrowdReportPictures): the bottleneck picture made from a density grid, the written sections' file and where it goes,
// and when a build begins, stops and is cancelled, and the areas taken from a layout (CrowdReportSources). No GPU needed.

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/BoxComponent.h"
#include "CrowdEscalator.h"
#include "CrowdReportPictures.h"
#include "CrowdReportSources.h"
#include "CrowdReportStyle.h"
#include "CrowdReportSubsystem.h"
#include "DensityArea.h"
#include "DensityHeatmap.h"
#include "HAL/PlatformProcess.h"
#include "HeatmapLayoutSubsystem.h"
#include "LayoutEditorSystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportSubsystemGridPicture, "CrowdCrush.Report.Subsystem.GridPicture", CC_TEST_FLAGS)

bool FCrowdCrushReportSubsystemGridPicture::RunTest(const FString& Parameters) {
	// 3 cells along X, 2 along Y: one empty, one at LOS A, one at F
	FCrowdReportDensityGrid Grid;
	Grid.GridX = 3;
	Grid.GridY = 2;
	Grid.MaxDensity.Init(0.f, 6);
	Grid.MaxDensity[0 * 3 + 2] = 0.1f;	// X 2, Y 0: the +X end, left column
	Grid.MaxDensity[1 * 3 + 0] = 5.f;	// X 0, Y 1: the -X end, right column
	Grid.AreaTypes.Init(EFruinAreaType::Walkway, 6);
	const FColor Empty(1, 2, 3, 0);

	TArray<FColor> Pixels;
	FIntPoint Size;
	CrowdReportPictures::MakeGridPixels(Grid, Empty, Pixels, Size);
	TestTrue(TEXT("A column per Y cell, a row per X cell"), Size == FIntPoint(2, 3));
	TestTrue(TEXT("The size it says"), Size == CrowdReportPictures::GetGridPictureSize(Grid));
	TestEqual(TEXT("One pixel per cell"), Pixels.Num(), 6);
	if (Pixels.Num() != 6) {
		return false;
	}
	TestTrue(TEXT("Top left is +X, -Y"), Pixels[0] == CrowdReportStyle::GetLOSColor('A'));
	TestTrue(TEXT("Bottom right is -X, +Y"), Pixels[2 * 2 + 1] == CrowdReportStyle::GetLOSColor('F'));
	TestTrue(TEXT("Nobody there: the empty colour"), Pixels[1] == Empty);

	// A grid that doesn't match its size gives no picture
	Grid.MaxDensity.SetNum(2);
	CrowdReportPictures::MakeGridPixels(Grid, Empty, Pixels, Size);
	TestTrue(TEXT("Mismatched grid: no pixels"), Pixels.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportSubsystemUserText, "CrowdCrush.Report.Subsystem.UserTextRoundTrip", CC_TEST_FLAGS)

bool FCrowdCrushReportSubsystemUserText::RunTest(const FString& Parameters) {
	FCrowdReportUserText Text;
	Text.ExecutiveSummary = TEXT("Busy at 8:15 · two gantries");
	Text.Assessment = TEXT("Line one\nLine two \"quoted\"");
	Text.Conclusion = TEXT("Fine");

	FCrowdReportUserText Read;
	TestTrue(TEXT("Reads back"), UCrowdReportSubsystem::UserTextFromJson(UCrowdReportSubsystem::UserTextToJson(Text), Read));
	TestEqual(TEXT("Summary"), Read.ExecutiveSummary, Text.ExecutiveSummary);
	TestEqual(TEXT("Assessment"), Read.Assessment, Text.Assessment);
	TestEqual(TEXT("Conclusion"), Read.Conclusion, Text.Conclusion);
	TestTrue(TEXT("Unset stays empty"), Read.Recommendations.IsEmpty());

	FCrowdReportUserText Untouched;
	TestFalse(TEXT("Not JSON"), UCrowdReportSubsystem::UserTextFromJson(TEXT("not json"), Untouched));
	TestFalse(TEXT("A newer version is refused"), UCrowdReportSubsystem::UserTextFromJson(TEXT("{\"version\": 99}"), Untouched));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportSubsystemUserTextFile, "CrowdCrush.Report.Subsystem.UserTextFilePerUser", CC_TEST_FLAGS)

bool FCrowdCrushReportSubsystemUserTextFile::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	const UCrowdReportSubsystem* Reports = UCrowdReportSubsystem::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Report subsystem exists"), Reports)) return false;

	// Per user with the exported reports, never next to the team's layouts (in git and packaged)
	const FString File = Reports->GetUserTextFile();
	TestTrue(TEXT("In the reports folder"), FPaths::IsUnderDirectory(File, UCrowdReportSubsystem::GetReportDirectory()));
	TestFalse(TEXT("Not in StationLayouts"), File.Contains(TEXT("StationLayouts")));
	TestTrue(TEXT("A .ccreport file"), File.EndsWith(TEXT("_Report.ccreport")));
	return true;
}

namespace {
	/** Ticks Reports (a test world doesn't tick) until its build finishes; false if it never does */
	bool FinishBuild(UCrowdReportSubsystem& Reports) {
		for (int32 Tick = 0; Tick < 100000 && Reports.IsBuilding(); ++Tick) {
			Reports.Tick(0.f);
		}
		return !Reports.IsBuilding();
	}

	/** Waits (real time) until an unpaused build may begin, then ticks once */
	void SettleAndTick(UCrowdReportSubsystem& Reports) {
		FPlatformProcess::Sleep(float(UCrowdReportSubsystem::SettleSeconds) + 0.1f);
		Reports.Tick(0.f);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportSubsystemBuildLifecycle, "CrowdCrush.Report.Subsystem.BuildLifecycle", CC_TEST_FLAGS)

bool FCrowdCrushReportSubsystemBuildLifecycle::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UCrowdReportSubsystem* Reports = UCrowdReportSubsystem::Get(&World);
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Report subsystem exists"), Reports)) return false;
	Run.PlaceExit();
	Run.PlaceSpawner();
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.Advance(2.0);
	Run.Advance(3.0);
	if (!TestTrue(TEXT("Something recorded"), Reports->CanBuild())) return false;

	// Nothing builds on its own while the window is closed
	Reports->Tick(0.f);
	TestFalse(TEXT("Closed: no build"), Reports->IsBuilding() || Reports->IsWaitingToBuild() || Reports->HasReport());

	// Opening asks for one; unpaused it waits for the recording to hold still, a new sample starts the wait again
	Reports->OpenReport();
	TestTrue(TEXT("Waiting to build"), Reports->IsWaitingToBuild());
	Reports->Tick(0.f);
	TestFalse(TEXT("Not begun at once while unpaused"), Reports->IsBuilding());
	Run.Advance(4.0);
	Reports->Tick(0.f);
	TestTrue(TEXT("Still waiting after a new sample"), Reports->IsWaitingToBuild());
	SettleAndTick(*Reports);
	TestTrue(TEXT("Begins once the recording held still"), Reports->IsBuilding());
	if (!TestTrue(TEXT("Finishes"), FinishBuild(*Reports))) return false;
	TestTrue(TEXT("A report"), Reports->HasReport());
	TestFalse(TEXT("Up to date"), Reports->IsStale());
	TestTrue(TEXT("Of the current recording"), Reports->IsFromCurrentRecording());

	// The recording only grew: stale, but still the same recording
	Run.Advance(5.0);
	TestTrue(TEXT("Grown: stale"), Reports->IsStale());
	TestTrue(TEXT("Grown: same recording"), Reports->IsFromCurrentRecording());
	Reports->Tick(0.f);
	TestFalse(TEXT("A stale report isn't rebuilt on its own"), Reports->IsBuilding() || Reports->IsWaitingToBuild());

	// A change during a build stops it; with the window open another waits
	TestTrue(TEXT("Rebuild asked for"), Reports->BuildReport());
	SettleAndTick(*Reports);
	TestTrue(TEXT("Rebuilding"), Reports->IsBuilding());
	Run.Advance(6.0);
	Reports->Tick(0.f);
	TestFalse(TEXT("Stopped by the new sample"), Reports->IsBuilding());
	TestTrue(TEXT("Waits to begin again"), Reports->IsWaitingToBuild());

	// Closing cancels it, and nothing starts again
	Reports->CloseReport();
	TestFalse(TEXT("Closed: cancelled"), Reports->IsBuilding() || Reports->IsWaitingToBuild());
	SettleAndTick(*Reports);
	TestFalse(TEXT("Closed: stays cancelled"), Reports->IsBuilding() || Reports->IsWaitingToBuild());
	TestTrue(TEXT("The last report stays"), Reports->HasReport());

	// A new recording (Restart): the report's moments are gone, so it can't be exported
	Run.Replay->ResetRecording();
	TestFalse(TEXT("Restarted: another recording"), Reports->IsFromCurrentRecording());
	FString Message;
	TestTrue(TEXT("Not exported"), Reports->ExportHtml(Message).IsEmpty());
	TestFalse(TEXT("Says why"), Message.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportAreasFromLayout, "CrowdCrush.Report.Subsystem.AreasFromLayout", CC_TEST_FLAGS)
bool FCrowdCrushReportAreasFromLayout::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UHeatmapLayoutSubsystem* HeatmapLayout = TestWorld.World->GetSubsystem<UHeatmapLayoutSubsystem>();
	if (!TestNotNull(TEXT("Layout system"), Layout) || !TestNotNull(TEXT("Heatmap layout subsystem"), HeatmapLayout)) return false;

	// A 20 x 20 m heatmap from -1 m to 8 m high with two levels, a concourse at 0 and a platform at 6 m (unnamed): bands
	// -100..300 and 300..800. Its queuing table edited, so the areas are seen to be graded by the heatmap's tables
	ADensityHeatmap* Heatmap = TestWorld.World->SpawnActor<ADensityHeatmap>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;
	Heatmap->SetArea(FVector(0, 0, 350), FVector(1000, 1000, 450));
	FDensityHeatmapSettings Settings = HeatmapLayout->GetSettings();
	Settings.Levels = HeatmapLevels::MakeLevels({ 0.0, 600.0 });
	Settings.Levels[0].Name = TEXT("Concourse");
	Settings.Levels[1].Name.Empty();
	Settings.Scales.Queuing.E = 3.f;
	HeatmapLayout->SetSettings(Settings);

	// No areas yet
	TestEqual(TEXT("None without Density Areas or escalators"), CrowdReportSources::MakeAreas(TestWorld.World).Num(), 0);

	// A queuing Density Area on the concourse floor, an escalator from the concourse up 4.5 m (into the platform's band),
	// and a Density Area outside the heatmap
	ADensityArea* Queue = Cast<ADensityArea>(Layout->SpawnObject(Layout->GetDensityAreaType(), FVector(500, 500, 0)));
	ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Escalator (2 lanes)")), FVector(-500, -500, 0)));
	ADensityArea* Away = Cast<ADensityArea>(Layout->SpawnObject(Layout->GetDensityAreaType(), FVector(5000, 0, 0)));
	if (!TestNotNull(TEXT("Queue placed"), Queue) || !TestNotNull(TEXT("Escalator placed"), Escalator) || !TestNotNull(TEXT("Away placed"), Away)) return false;
	auto NameOf = [Layout](const AActor* Actor) { return Layout->GetObjectName(Layout->GetObjects()[Layout->FindObject(Actor)]); };

	const TArray<FCrowdReportArea> Areas = CrowdReportSources::MakeAreas(TestWorld.World);
	// The heatmap's order: the escalator first (on both levels, lowest first), then the Density Area; none for the one outside
	if (!TestEqual(TEXT("Escalator on two levels, queue on one"), Areas.Num(), 3)) return false;
	const FCrowdReportArea& EscalatorLow = Areas[0];
	const FCrowdReportArea& EscalatorHigh = Areas[1];
	const FCrowdReportArea& QueueArea = Areas[2];

	TestEqual(TEXT("Escalator named after the concourse"), EscalatorLow.Name, NameOf(Escalator) + TEXT(" · Concourse"));
	TestEqual(TEXT("Unnamed level: its number"), EscalatorHigh.Name, NameOf(Escalator) + TEXT(" · Level 2"));
	TestEqual(TEXT("Level name kept"), EscalatorHigh.LevelName, FString(TEXT("Level 2")));
	TestTrue(TEXT("A stairway, graded by the heatmap's table"), EscalatorLow.Kind == EFruinAreaType::Stairway && EscalatorLow.Scale == Settings.Scales.Stairway);

	TestEqual(TEXT("Queue named after its level"), QueueArea.Name, NameOf(Queue) + TEXT(" · Concourse"));
	TestTrue(TEXT("Queuing, graded by the heatmap's edited table"), QueueArea.Kind == EFruinAreaType::Queuing && QueueArea.Scale.E == 3.f);

	// Measured over the band, so people on the floor (and a little below it) count; level, footprint the box's
	TestEqual(TEXT("Band bottom"), QueueArea.Transform.GetLocation().Z - QueueArea.Extent.Z, -100.0, 0.5);
	TestEqual(TEXT("Band top"), QueueArea.Transform.GetLocation().Z + QueueArea.Extent.Z, 300.0, 0.5);
	TestFalse(TEXT("A lower band's top isn't in it"), QueueArea.bIncludesTop);
	TestTrue(TEXT("The top band's is"), EscalatorHigh.bIncludesTop);
	TestTrue(TEXT("Centred on the box across the floor"), FVector2D(QueueArea.Transform.GetLocation()).Equals(FVector2D(500, 500), 0.5));
	TestEqual(TEXT("Footprint the box's"), QueueArea.Extent.X * QueueArea.Transform.GetScale3D().X,
		Queue->GetBox()->GetScaledBoxExtent().X, 0.5);
	TestTrue(TEXT("No pitch or roll"), QueueArea.Transform.Rotator().Pitch == 0.0 && QueueArea.Transform.Rotator().Roll == 0.0);

	// Its kind changed: graded by the new one
	Queue->SetAreaType(EFruinAreaType::Walkway);
	const TArray<FCrowdReportArea> Retyped = CrowdReportSources::MakeAreas(TestWorld.World);
	if (TestEqual(TEXT("Still three"), Retyped.Num(), 3)) {
		TestTrue(TEXT("Now a walkway, graded by its table"), Retyped[2].Kind == EFruinAreaType::Walkway && Retyped[2].Scale == Settings.Scales.Walkway);
	}
	return true;
}

#endif
