// Tests of UReplaySnapshotSubsystem (LayoutEditor): pictures of recorded moments for the timeline, rendered once and cached.
// The tests run without a GPU (-nullrhi): they check what is rendered when and what is kept, not the pixels.

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "CrowdReplayTypes.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "ReplayPreviewActor.h"
#include "ReplaySnapshotSubsystem.h"

namespace {
	/** Instances drawn by every AReplayPreviewActor in World (the scrubbed crowd, the pictures' crowd) */
	int32 CountPreviewInstances(UWorld& World) {
		int32 Count = 0;
		for (TActorIterator<AReplayPreviewActor> It(&World); It; ++It) {
			It->ForEachComponent<UInstancedStaticMeshComponent>(false, [&Count](const UInstancedStaticMeshComponent* Instances) {
				Count += Instances->GetInstanceCount();
			});
		}
		return Count;
	}

	/** A recording with agents at 1, 2 and 3 s */
	void RecordThreeSeconds(CrowdCrushTests::FReplayRun& Run) {
		Run.PlaceExit();
		Run.PlaceSpawner();
		Run.SpawnBatch();
		Run.Advance(1.0);
		Run.Advance(2.0);
		Run.Advance(3.0);
	}

	FReplayTimelineMarker MakeMarker() {
		FReplayTimelineMarker Marker;
		Marker.Start = 1.0;
		Marker.End = 2.5;
		Marker.Focus = FVector(300, 0, 0);
		Marker.FocusTime = 2.0;
		return Marker;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplaySnapshotCache, "CrowdCrush.Replay.Snapshot.RenderedOnceAndCached", CC_TEST_FLAGS)
bool FCrowdCrushReplaySnapshotCache::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UReplaySnapshotSubsystem* Snapshots = World.GetSubsystem<UReplaySnapshotSubsystem>();
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Snapshots exist"), Snapshots)) return false;
	RecordThreeSeconds(Run);
	const FReplayTimelineMarker Marker = MakeMarker();

	// Rendered the first time, then the same picture
	UTexture2D* Picture = Snapshots->FindOrRender(Marker);
	if (!TestNotNull(TEXT("A picture"), Picture)) return false;
	TestEqual(TEXT("Its size"), FIntPoint(Picture->GetSizeX(), Picture->GetSizeY()), FIntPoint(UReplaySnapshotSubsystem::Width, UReplaySnapshotSubsystem::Height));
	TestEqual(TEXT("Rendered once"), Snapshots->GetRenderCount(), 1);
	TestTrue(TEXT("Cached"), Snapshots->FindOrRender(Marker) == Picture);
	TestEqual(TEXT("Not rendered again"), Snapshots->GetRenderCount(), 1);

	// The picture's crowd is drawn only while it's taken: other scene captures (e.g. the layout agent's) never see it
	TestEqual(TEXT("No recorded crowd left drawn"), CountPreviewInstances(World), 0);

	// Another band's moment is another picture
	FReplayTimelineMarker Other = Marker;
	Other.Start = 2.2;
	Other.FocusTime = 2.5;
	TestTrue(TEXT("Another moment, another picture"), Snapshots->FindOrRender(Other) != Picture);
	TestEqual(TEXT("Rendered"), Snapshots->GetRenderCount(), 2);

	// Nothing to show: no focus, no moment, a moment not recorded
	FReplayTimelineMarker NoFocus = Marker;
	NoFocus.Focus.Reset();
	TestNull(TEXT("No focus"), Snapshots->FindOrRender(NoFocus));
	FReplayTimelineMarker NoTime = Marker;
	NoTime.FocusTime.Reset();
	TestNull(TEXT("No moment"), Snapshots->FindOrRender(NoTime));
	FReplayTimelineMarker Future = Marker;
	Future.FocusTime = 10.0;
	TestNull(TEXT("Not recorded"), Snapshots->FindOrRender(Future));
	TestEqual(TEXT("Nothing rendered for those"), Snapshots->GetRenderCount(), 2);

	// A full cache drops the least recently used pictures (here the first ones asked for), keeping the recent ones.
	// Each its own band: pictures of one band are throttled (see LiveBandThrottled).
	auto MarkerAt = [&Marker](int32 Index) {
		FReplayTimelineMarker Many = Marker;
		Many.Start = 10.0 + Index;
		Many.FocusTime = 1.0 + Index * 0.01;
		return Many;
	};
	const int32 Many = UReplaySnapshotSubsystem::MaxCached + 5;
	for (int32 Index = 0; Index < Many; ++Index) {
		TestNotNull(TEXT("A picture"), Snapshots->FindOrRender(MarkerAt(Index)));
	}
	const int32 AfterFilling = Snapshots->GetRenderCount();
	TestEqual(TEXT("One picture per band"), AfterFilling, 2 + Many);
	Snapshots->FindOrRender(MarkerAt(Many - 1));
	TestEqual(TEXT("The latest is still cached"), Snapshots->GetRenderCount(), AfterFilling);
	Snapshots->FindOrRender(MarkerAt(0));
	TestEqual(TEXT("The oldest was dropped: rendered again"), Snapshots->GetRenderCount(), AfterFilling + 1);

	// A replaced recording's pictures show another run: rendered again
	Run.Replay->ResetRecording();
	Run.Advance(1.0);
	Run.Advance(2.0);
	Run.Advance(3.0);
	const int32 Before = Snapshots->GetRenderCount();
	TestNotNull(TEXT("A picture of the new recording"), Snapshots->FindOrRender(Marker));
	TestEqual(TEXT("Rendered again"), Snapshots->GetRenderCount(), Before + 1);
	TestEqual(TEXT("No recorded crowd left drawn after a new recording either"), CountPreviewInstances(World), 0);
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplaySnapshotLiveBand, "CrowdCrush.Replay.Snapshot.LiveBandThrottled", CC_TEST_FLAGS)
bool FCrowdCrushReplaySnapshotLiveBand::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UReplaySnapshotSubsystem* Snapshots = World.GetSubsystem<UReplaySnapshotSubsystem>();
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Snapshots exist"), Snapshots)) return false;
	RecordThreeSeconds(Run);
	const FReplayTimelineMarker Marker = MakeMarker();

	UTexture2D* Picture = Snapshots->FindOrRender(Marker);
	if (!TestNotNull(TEXT("A picture"), Picture)) return false;

	// A live congestion: the same band (same start) grew, its peak moved to a later moment and another spot. Asked again
	// well within LiveBandRefreshSeconds (the test runs in far less), so the picture just made does.
	FReplayTimelineMarker Grown = Marker;
	Grown.End = 3.0;
	Grown.FocusTime = 2.8;
	Grown.Focus = FVector(500, 200, 0);
	TestTrue(TEXT("The band's recent picture"), Snapshots->FindOrRender(Grown) == Picture);
	TestEqual(TEXT("Not rendered again"), Snapshots->GetRenderCount(), 1);

	// Another band isn't throttled by it
	FReplayTimelineMarker Other = Grown;
	Other.Start = 2.5;
	TestTrue(TEXT("Another band, another picture"), Snapshots->FindOrRender(Other) != Picture);
	TestEqual(TEXT("Rendered"), Snapshots->GetRenderCount(), 2);
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayCrowdDrawingActors, "CrowdCrush.Replay.Snapshot.CrowdDrawingActors", CC_TEST_FLAGS)
bool FCrowdCrushReplayCrowdDrawingActors::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay)) return false;
	RecordThreeSeconds(Run);

	// Scrubbing: the recorded crowd at the head is drawn by a preview actor, which a capture must be able to leave out
	Run.Replay->Seek(2.0);
	TArray<AActor*> Drawing;
	Run.Replay->GetCrowdDrawingActors(Drawing);
	AReplayPreviewActor* ScrubPreview = nullptr;
	for (AActor* Actor : Drawing) {
		if (AReplayPreviewActor* Preview = Cast<AReplayPreviewActor>(Actor)) {
			ScrubPreview = Preview;
		}
	}
	if (!TestNotNull(TEXT("The scrubbed crowd is listed"), ScrubPreview)) return false;

	TArray<AActor*> AllBut;
	Run.Replay->GetCrowdDrawingActors(AllBut, ScrubPreview);
	TestFalse(TEXT("Except is left out"), AllBut.Contains(ScrubPreview));
	TestEqual(TEXT("Only Except is left out"), AllBut.Num(), Drawing.Num() - 1);

	// Every preview actor is listed, including one spawned for a picture
	AReplayPreviewActor* Extra = Run.Replay->SpawnPreviewActor(/*bWithPreviewMaterial*/ false);
	if (TestNotNull(TEXT("A preview actor for pictures"), Extra)) {
		TArray<AActor*> WithExtra;
		Run.Replay->GetCrowdDrawingActors(WithExtra);
		TestTrue(TEXT("Listed"), WithExtra.Contains(Extra));
		Extra->Destroy();
	}
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

#endif
