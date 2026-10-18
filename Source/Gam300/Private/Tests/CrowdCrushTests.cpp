// Automation tests for CrowdCrush. Run in the editor: Tools -> Session Frontend -> Automation -> filter "CrowdCrush",
// or from the command line:
//   UnrealEditor-Cmd.exe Gam300.uproject -ExecCmds="Automation RunTests CrowdCrush; Quit" -unattended -nullrhi -log

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdSettingsSubsystem.h"
#include "DensityHeatmap.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "JsonObjectConverter.h"
#include "LayoutEditorSystem.h"
#include "LayoutSaveLoad.h"
#include "Misc/FileHelper.h"
#include "ThroughputTrigger.h"

#define CC_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

namespace CrowdCrushTests {

	/** A throw-away game world that has begun play, so subsystems and actors behave as in the packaged game. */
	struct FTestWorld {
		UWorld* World = nullptr;

		FTestWorld() {
			World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("CrowdCrushTestWorld"));
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
			Context.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
			World->BeginPlay();
			// Without a game mode nothing flags the world as begun, and actors spawned later would never get BeginPlay
			if (!World->HasBegunPlay()) World->GetWorldSettings()->NotifyBeginPlay();
		}

		~FTestWorld() {
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};

	/** Writes a layout file by hand, and deletes every file it wrote when it goes out of scope. */
	struct FTempLayoutFiles {
		TArray<FString> Names;

		void Write(const FString& Name, const FString& Json) {
			FFileHelper::SaveStringToFile(Json, *(FLayoutSaveLoad::GetLayoutDirectory() / (Name + TEXT(".json"))));
			Names.Add(Name);
		}

		FString Reserve(const FString& Name) {
			Names.Add(Name);
			return Name;
		}

		~FTempLayoutFiles() {
			for (const FString& Name : Names) {
				IFileManager::Get().Delete(*(FLayoutSaveLoad::GetLayoutDirectory() / (Name + TEXT(".json"))), false, true, true);
			}
		}
	};

	/** Actor agent as the heatmap counts them. APawn has no root component, so a character is used. */
	APawn* SpawnAgent(UWorld* World, const FVector& Location) {
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		return World->SpawnActor<ACharacter>(ACharacter::StaticClass(), FTransform(Location), Params);
	}

	FString LayoutJson(int32 Version, const FString& ObjectsJson) {
		return FString::Printf(TEXT("{\"Version\":%d,\"Objects\":[%s]}"), Version, *ObjectsJson);
	}

	FString ObjectJson(const FString& Type, double X, double Y, double Z) {
		return FString::Printf(TEXT("{\"Type\":\"%s\",\"Location\":{\"X\":%f,\"Y\":%f,\"Z\":%f},\"Rotation\":{\"Pitch\":0,\"Yaw\":0,\"Roll\":0},\"Scale\":{\"X\":1,\"Y\":1,\"Z\":1}}"),
			*Type, X, Y, Z);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Crowd settings
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSettingsDefaults, "CrowdCrush.Settings.Defaults", CC_TEST_FLAGS)
bool FCrowdCrushSettingsDefaults::RunTest(const FString& Parameters) {
	const FCrowdSettings Defaults;
	TestEqual(TEXT("Walking speed"), Defaults.WalkingSpeed, 1.4f);
	TestEqual(TEXT("Min wait"), Defaults.MinWaitTime, 2.f);
	TestEqual(TEXT("Max wait"), Defaults.MaxWaitTime, 5.f);
	TestEqual(TEXT("Arrival spread"), Defaults.ArrivalSpread, 2.f);
	TestEqual(TEXT("Lane spread"), Defaults.LaneSpread, 1.2f);
	TestEqual(TEXT("Personal space"), Defaults.PersonalSpace, 0.28f);

	// No world, or a world without the subsystem, must fall back to the defaults instead of crashing
	TestEqual(TEXT("Null world falls back to defaults"), UCrowdSettingsSubsystem::Get(nullptr).WalkingSpeed, Defaults.WalkingSpeed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSettingsClamping, "CrowdCrush.Settings.Clamping", CC_TEST_FLAGS)
bool FCrowdCrushSettingsClamping::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdSettingsSubsystem* Subsystem = TestWorld.World->GetSubsystem<UCrowdSettingsSubsystem>();
	if (!TestNotNull(TEXT("Settings subsystem exists in a game world"), Subsystem)) return false;

	// Negative values are raised to the minimum
	FCrowdSettings Bad;
	Bad.WalkingSpeed = -5.f;
	Bad.MinWaitTime = -1.f;
	Bad.MaxWaitTime = -1.f;
	Bad.ArrivalSpread = -2.f;
	Bad.LaneSpread = -2.f;
	Bad.PersonalSpace = 0.f;
	Subsystem->SetSettings(Bad);
	const FCrowdSettings& Clamped = Subsystem->GetSettings();
	TestEqual(TEXT("Speed min"), Clamped.WalkingSpeed, 0.1f);
	TestEqual(TEXT("Min wait >= 0"), Clamped.MinWaitTime, 0.f);
	TestEqual(TEXT("Max wait >= 0"), Clamped.MaxWaitTime, 0.f);
	TestEqual(TEXT("Arrival spread >= 0"), Clamped.ArrivalSpread, 0.f);
	TestEqual(TEXT("Lane spread >= 0"), Clamped.LaneSpread, 0.f);
	TestEqual(TEXT("Personal space min"), Clamped.PersonalSpace, 0.05f);

	// Max wait can never be below min wait (min > max raises max)
	FCrowdSettings Swapped;
	Swapped.MinWaitTime = 10.f;
	Swapped.MaxWaitTime = 3.f;
	Subsystem->SetSettings(Swapped);
	TestEqual(TEXT("Min wait kept"), Subsystem->GetSettings().MinWaitTime, 10.f);
	TestEqual(TEXT("Max wait raised to min"), Subsystem->GetSettings().MaxWaitTime, 10.f);

	// Valid values pass through untouched
	FCrowdSettings Good;
	Good.WalkingSpeed = 1.9f;
	Good.MinWaitTime = 0.f;
	Good.MaxWaitTime = 30.f;
	Good.PersonalSpace = 0.5f;
	Subsystem->SetSettings(Good);
	TestEqual(TEXT("Valid speed kept"), Subsystem->GetSettings().WalkingSpeed, 1.9f);
	TestEqual(TEXT("Valid max wait kept"), Subsystem->GetSettings().MaxWaitTime, 30.f);
	TestEqual(TEXT("Valid personal space kept"), Subsystem->GetSettings().PersonalSpace, 0.5f);

	// The static accessor used by the processors sees the live values
	TestEqual(TEXT("Get(World) returns live settings"), UCrowdSettingsSubsystem::Get(TestWorld.World).WalkingSpeed, 1.9f);

	// Reset restores the defaults
	Subsystem->ResetSettings();
	TestEqual(TEXT("Reset speed"), Subsystem->GetSettings().WalkingSpeed, FCrowdSettings().WalkingSpeed);
	TestEqual(TEXT("Reset personal space"), Subsystem->GetSettings().PersonalSpace, FCrowdSettings().PersonalSpace);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Layout editor system (place / delete)
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutTypes, "CrowdCrush.Layout.ObjectTypes", CC_TEST_FLAGS)
bool FCrowdCrushLayoutTypes::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	for (const TCHAR* Name : { TEXT("Wall"), TEXT("Pillar"), TEXT("Barrier"), TEXT("Box"), TEXT("Waypoint") }) {
		TestNotEqual(FString::Printf(TEXT("Type %s registered"), Name), Layout->FindObjectType(Name), (int32)INDEX_NONE);
	}
	TestEqual(TEXT("Unknown type"), Layout->FindObjectType(TEXT("Spaceship")), (int32)INDEX_NONE);
	TestTrue(TEXT("Waypoint is a waypoint type"), Layout->IsWaypointType(Layout->FindObjectType(TEXT("Waypoint"))));
	TestFalse(TEXT("Wall is not a waypoint type"), Layout->IsWaypointType(Layout->FindObjectType(TEXT("Wall"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutSpawnDelete, "CrowdCrush.Layout.SpawnAndDelete", CC_TEST_FLAGS)
bool FCrowdCrushLayoutSpawnDelete::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	const int32 Wall = Layout->FindObjectType(TEXT("Wall"));
	const int32 Pillar = Layout->FindObjectType(TEXT("Pillar"));
	const int32 Waypoint = Layout->FindObjectType(TEXT("Waypoint"));

	// Invalid type indices fail cleanly
	TestNull(TEXT("Negative type"), Layout->SpawnObject(-1, FVector::ZeroVector));
	TestNull(TEXT("Out of range type"), Layout->SpawnObject(999, FVector::ZeroVector));

	AActor* WallActor = Layout->SpawnObject(Wall, FVector(100, 200, 0));
	if (!TestNotNull(TEXT("Wall spawned"), WallActor)) return false;

	// Tags used by the gizmo and the layout editor
	TestTrue(TEXT("Wall tagged Selectable"), WallActor->ActorHasTag(TEXT("Selectable")));
	TestTrue(TEXT("Wall tagged LayoutObject"), WallActor->ActorHasTag(TEXT("LayoutObject")));

	// Basic shapes are lifted so they stand on the given location, not half-buried in the floor
	TestTrue(TEXT("Wall stands on the floor (Z lifted)"), WallActor->GetActorLocation().Z > 1.0);
	TestEqual(TEXT("Wall X"), WallActor->GetActorLocation().X, 100.0);
	TestEqual(TEXT("Wall Y"), WallActor->GetActorLocation().Y, 200.0);

	// Names count up per type and start again after DeleteAll
	AActor* Wall2 = Layout->SpawnObject(Wall, FVector(0, 0, 0));
	AActor* PillarActor = Layout->SpawnObject(Pillar, FVector(0, 500, 0));
	TestEqual(TEXT("Three objects tracked"), Layout->GetObjects().Num(), 3);
	TestEqual(TEXT("First wall name"), Layout->GetObjects()[0].Name, FString(TEXT("Wall_1")));
	TestEqual(TEXT("Second wall name"), Layout->GetObjects()[1].Name, FString(TEXT("Wall_2")));
	TestEqual(TEXT("First pillar name"), Layout->GetObjects()[2].Name, FString(TEXT("Pillar_1")));
	TestEqual(TEXT("FindObject"), Layout->FindObject(Wall2), 1);

	// Delete one
	TestTrue(TEXT("Delete wall 2"), Layout->DeleteObject(Wall2));
	TestEqual(TEXT("Two objects left"), Layout->GetObjects().Num(), 2);
	TestEqual(TEXT("Deleted object no longer found"), Layout->FindObject(Wall2), (int32)INDEX_NONE);
	TestFalse(TEXT("Deleting it twice fails"), Layout->DeleteObject(Wall2));
	TestFalse(TEXT("Deleting null fails"), Layout->DeleteObject(nullptr));

	// An actor that wasn't placed through the system can't be deleted through it
	AActor* Stranger = TestWorld.World->SpawnActor<AActor>();
	TestFalse(TEXT("Foreign actor can't be deleted"), Layout->DeleteObject(Stranger));
	TestTrue(TEXT("Foreign actor still alive"), IsValid(Stranger));

	// An object destroyed by anything else (gizmo, gameplay) is dropped from the list too
	PillarActor->Destroy();
	TestEqual(TEXT("Externally destroyed actor removed"), Layout->GetObjects().Num(), 1);

	// Waypoints
	AActor* WaypointActor = Layout->SpawnObject(Waypoint, FVector(0, 0, 0));
	TestNotNull(TEXT("Waypoint spawned"), WaypointActor);
	TestEqual(TEXT("Waypoint count"), Layout->GetWaypointCount(), 1);

	// DeleteAllObjects(false) keeps the waypoints, DeleteAllObjects() removes everything
	Layout->DeleteAllObjects(false);
	TestEqual(TEXT("Waypoint kept"), Layout->GetObjects().Num(), 1);
	TestEqual(TEXT("Waypoint count kept"), Layout->GetWaypointCount(), 1);
	Layout->DeleteAllObjects();
	TestEqual(TEXT("Everything deleted"), Layout->GetObjects().Num(), 0);
	TestEqual(TEXT("No waypoints left (safe)"), Layout->GetWaypointCount(), 0);

	// Naming starts at _1 again
	Layout->SpawnObject(Wall, FVector::ZeroVector);
	TestEqual(TEXT("Names restart"), Layout->GetObjects()[0].Name, FString(TEXT("Wall_1")));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Layout save / load
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutNames, "CrowdCrush.Layout.SaveLoad.CleanName", CC_TEST_FLAGS)
bool FCrowdCrushLayoutNames::RunTest(const FString& Parameters) {
	TestEqual(TEXT("Trimmed"), FLayoutSaveLoad::CleanLayoutName(TEXT("  station  ")), FString(TEXT("station")));
	TestEqual(TEXT("Empty stays empty"), FLayoutSaveLoad::CleanLayoutName(TEXT("   ")), FString());
	const FString Cleaned = FLayoutSaveLoad::CleanLayoutName(TEXT("a/b\\c:d*e?f\"g<h>i|j"));
	for (const TCHAR Illegal : FString(TEXT("/\\:*?\"<>|"))) {
		TestFalse(FString::Printf(TEXT("'%c' removed"), Illegal), Cleaned.Contains(FString(1, &Illegal)));
	}
	TestFalse(TEXT("Layout directory is the Saved/Layouts folder"), FLayoutSaveLoad::GetLayoutDirectory().IsEmpty());
	TestTrue(TEXT("Layout directory name"), FLayoutSaveLoad::GetLayoutDirectory().EndsWith(TEXT("Layouts")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutFileFormat, "CrowdCrush.Layout.SaveLoad.FileFormat", CC_TEST_FLAGS)
bool FCrowdCrushLayoutFileFormat::RunTest(const FString& Parameters) {
	// Bump this test together with FLayoutSaveFile::Version
	TestEqual(TEXT("Current file version"), FLayoutSaveFile().Version, 2);

	FLayoutSaveFile File;
	FLayoutSaveObject& Object = File.Objects.AddDefaulted_GetRef();
	Object.Type = TEXT("Wall");
	Object.Location = FVector(1.5, -2.5, 300);
	Object.Rotation = FRotator(0, 90, 0);
	Object.Scale = FVector(4, 0.2, 3);

	FString Json;
	if (!TestTrue(TEXT("Serialises"), FJsonObjectConverter::UStructToJsonObjectString(File, Json))) return false;

	FLayoutSaveFile Read;
	if (!TestTrue(TEXT("Parses"), FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Read))) return false;
	if (!TestEqual(TEXT("Object count"), Read.Objects.Num(), 1)) return false;
	TestEqual(TEXT("Type"), Read.Objects[0].Type, FString(TEXT("Wall")));
	TestTrue(TEXT("Location"), Read.Objects[0].Location.Equals(Object.Location));
	TestTrue(TEXT("Rotation"), Read.Objects[0].Rotation.Equals(Object.Rotation));
	TestTrue(TEXT("Scale"), Read.Objects[0].Scale.Equals(Object.Scale));

	FLayoutSaveFile Garbage;
	TestFalse(TEXT("Garbage is rejected"), FJsonObjectConverter::JsonObjectStringToUStruct(TEXT("this is not json"), &Garbage));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutSaveErrors, "CrowdCrush.Layout.SaveLoad.Errors", CC_TEST_FLAGS)
bool FCrowdCrushLayoutSaveErrors::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;

	FString Message;
	TestFalse(TEXT("Saving without a name fails"), FLayoutSaveLoad::Save(*Layout, TEXT("   "), Message));
	TestFalse(TEXT("The UI gets a message"), Message.IsEmpty());

	Message.Reset();
	TestFalse(TEXT("Loading a missing file fails"), FLayoutSaveLoad::Load(*Layout, Files.Reserve(TEXT("CrowdCrushTest_DoesNotExist")), Message));
	TestFalse(TEXT("The UI gets a message"), Message.IsEmpty());

	// A bad file must not wipe the current layout
	Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector::ZeroVector);
	Files.Write(TEXT("CrowdCrushTest_Corrupt"), TEXT("{ not json"));
	TestFalse(TEXT("Corrupt file fails"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_Corrupt"), Message));
	TestEqual(TEXT("Layout untouched after a corrupt file"), Layout->GetObjects().Num(), 1);

	// A file from a newer editor must not be half-read
	Files.Write(TEXT("CrowdCrushTest_Future"), CrowdCrushTests::LayoutJson(99, CrowdCrushTests::ObjectJson(TEXT("Wall"), 0, 0, 0)));
	TestFalse(TEXT("Newer version refused"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_Future"), Message));
	TestEqual(TEXT("Layout untouched after a newer file"), Layout->GetObjects().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutRoundTrip, "CrowdCrush.Layout.SaveLoad.RoundTrip", CC_TEST_FLAGS)
bool FCrowdCrushLayoutRoundTrip::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	const FString Name = Files.Reserve(TEXT("CrowdCrushTest_RoundTrip"));

	const int32 Wall = Layout->FindObjectType(TEXT("Wall"));
	const int32 Pillar = Layout->FindObjectType(TEXT("Pillar"));
	const FTransform WallTransform(FRotator(0, 45, 0), FVector(1000, -500, 150), FVector(6, 0.3, 2));
	const FTransform PillarTransform(FRotator::ZeroRotator, FVector(-300, 40, 150), FVector(0.6, 0.6, 3));
	Layout->SpawnObjectAt(Wall, WallTransform);
	Layout->SpawnObjectAt(Pillar, PillarTransform);

	// A gizmo move after placing must be saved (the current actor transform, not the spawn transform)
	AActor* Moved = Layout->GetObjects()[1].Actor;
	Moved->SetActorLocation(FVector(-300, 999, 150));

	FString Message;
	if (!TestTrue(TEXT("Save"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;
	TestTrue(TEXT("Save message mentions the object count"), Message.Contains(TEXT("2")));
	TestTrue(TEXT("Layout appears in the saved list"), FLayoutSaveLoad::FindSavedLayouts().Contains(Name));

	Layout->DeleteAllObjects();
	TestEqual(TEXT("Cleared"), Layout->GetObjects().Num(), 0);

	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, Name, Message))) return false;
	if (!TestEqual(TEXT("Both objects back"), Layout->GetObjects().Num(), 2)) return false;

	AActor* LoadedWall = Layout->GetObjects()[0].Actor;
	AActor* LoadedPillar = Layout->GetObjects()[1].Actor;
	TestEqual(TEXT("Wall type"), Layout->GetObjects()[0].TypeIndex, Wall);
	TestEqual(TEXT("Pillar type"), Layout->GetObjects()[1].TypeIndex, Pillar);
	TestTrue(TEXT("Wall location"), LoadedWall->GetActorLocation().Equals(WallTransform.GetLocation(), 0.1));
	TestTrue(TEXT("Wall rotation"), LoadedWall->GetActorRotation().Equals(WallTransform.Rotator(), 0.1));
	TestTrue(TEXT("Wall scale"), LoadedWall->GetActorScale3D().Equals(WallTransform.GetScale3D(), 0.01));
	TestTrue(TEXT("Moved pillar location saved"), LoadedPillar->GetActorLocation().Equals(FVector(-300, 999, 150), 0.1));

	// Loading twice replaces the layout instead of stacking a copy on top
	FLayoutSaveLoad::Load(*Layout, Name, Message);
	TestEqual(TEXT("Loading again doesn't duplicate"), Layout->GetObjects().Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutVersions, "CrowdCrush.Layout.SaveLoad.VersionsAndUnknownTypes", CC_TEST_FLAGS)
bool FCrowdCrushLayoutVersions::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	const int32 Waypoint = Layout->FindObjectType(TEXT("Waypoint"));
	FString Message;

	const FString WallOnly = CrowdCrushTests::ObjectJson(TEXT("Wall"), 0, 0, 100);
	Files.Write(TEXT("CrowdCrushTest_V1"), CrowdCrushTests::LayoutJson(1, WallOnly));
	Files.Write(TEXT("CrowdCrushTest_V2"), CrowdCrushTests::LayoutJson(2, WallOnly));

	// Version 1 files predate waypoints: the level's current waypoints must be kept
	if (!TestNotNull(TEXT("Waypoint spawned"), Layout->SpawnObject(Waypoint, FVector::ZeroVector))) return false;
	TestTrue(TEXT("Load v1"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_V1"), Message));
	TestEqual(TEXT("v1 keeps the waypoint"), Layout->GetWaypointCount(), 1);
	TestEqual(TEXT("v1 adds the wall"), Layout->GetObjects().Num(), 2);

	// Version 2 files include waypoints: a file with none removes the current ones
	TestTrue(TEXT("Load v2"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_V2"), Message));
	TestEqual(TEXT("v2 replaces the waypoints"), Layout->GetWaypointCount(), 0);
	TestEqual(TEXT("v2 has just the wall"), Layout->GetObjects().Num(), 1);

	// Unknown types are skipped, known ones still load, and the user is told
	Files.Write(TEXT("CrowdCrushTest_Unknown"), CrowdCrushTests::LayoutJson(2,
		CrowdCrushTests::ObjectJson(TEXT("Spaceship"), 0, 0, 0) + TEXT(",") + CrowdCrushTests::ObjectJson(TEXT("Box"), 10, 10, 50)));
	TestTrue(TEXT("Load with unknown type still succeeds"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_Unknown"), Message));
	TestEqual(TEXT("Only the known object loaded"), Layout->GetObjects().Num(), 1);
	TestTrue(TEXT("Message reports the skip"), Message.Contains(TEXT("skipped")));

	// Empty layout is valid and clears everything
	Files.Write(TEXT("CrowdCrushTest_Empty"), CrowdCrushTests::LayoutJson(2, TEXT("")));
	TestTrue(TEXT("Load empty"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_Empty"), Message));
	TestEqual(TEXT("Empty layout clears the objects"), Layout->GetObjects().Num(), 0);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Throughput trigger (what can be checked without Mass agents; crossing logic needs the manual / PIE tests)
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushThroughputBasics, "CrowdCrush.Throughput.Basics", CC_TEST_FLAGS)
bool FCrowdCrushThroughputBasics::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	AThroughputTrigger* Trigger = TestWorld.World->SpawnActor<AThroughputTrigger>(FVector(0, 0, 100), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Trigger spawned"), Trigger)) return false;

	TestEqual(TEXT("Starts at zero"), Trigger->GetCount(), 0);
	TestEqual(TEXT("No flow without crossings"), Trigger->GetFlowRate(), 0.f);

	// Registered while it has begun play
	TArray<AThroughputTrigger*> Active;
	AThroughputTrigger::GetTriggers(TestWorld.World, Active);
	TestTrue(TEXT("Registered as active"), Active.Contains(Trigger));

	// Resizing: width is Y, height is Z, centred on the actor
	Trigger->SetPlaneSize(FVector2D(600, 300));
	FBox Bounds = Trigger->GetPlaneBounds();
	TestEqual(TEXT("Width (Y)"), Bounds.GetSize().Y, 600.0, 1.0);
	TestEqual(TEXT("Height (Z)"), Bounds.GetSize().Z, 300.0, 1.0);
	TestTrue(TEXT("Centred on the actor"), Bounds.GetCenter().Equals(FVector(0, 0, 100), 1.0));

	// Size can't collapse below 10 cm
	Trigger->SetPlaneSize(FVector2D(1, -5));
	Bounds = Trigger->GetPlaneBounds();
	TestEqual(TEXT("Min width"), Bounds.GetSize().Y, 10.0, 1.0);
	TestEqual(TEXT("Min height"), Bounds.GetSize().Z, 10.0, 1.0);

	// Display toggles don't throw and are remembered
	Trigger->SetShowPlaneInGame(true);
	TestTrue(TEXT("Plane shown flag"), Trigger->bShowPlaneInGame);
	Trigger->SetShowTint(false);
	TestFalse(TEXT("Tint flag"), Trigger->bShowTint);
	Trigger->SetShowFloorArrow(false);
	Trigger->SetTintColor(FLinearColor::Red);
	TestTrue(TEXT("Tint colour"), Trigger->TintColor.Equals(FLinearColor::Red));

	Trigger->ResetCounts();
	TestEqual(TEXT("Count after reset"), Trigger->GetCount(), 0);

	// Unregistered once destroyed
	Trigger->Destroy();
	Active.Reset();
	AThroughputTrigger::GetTriggers(TestWorld.World, Active);
	TestEqual(TEXT("Not active after destroy"), Active.Num(), 0);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Density heatmap (actor agents; Mass agents are covered by the manual / PIE tests)
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapDensity, "CrowdCrush.Heatmap.Density", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapDensity::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;

	// Default Area is 50 m x 44 m x 10 m, CellSize 100 cm: every cell is 1 m². Cell centres are at 50 cm + k * 100 cm.
	ADensityHeatmap* Heatmap = World->SpawnActor<ADensityHeatmap>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;
		Heatmap->SmoothingTime = 0.f;	//Live density jumps straight to the measured value
	Heatmap->UpdateInterval = 0.2f;

	const FVector CellCentre(50, 50, 0);

	// Before any agent: empty, and outside the area reads 0 instead of crashing
	Heatmap->Tick(0.25f);
	TestEqual(TEXT("Empty at the start"), Heatmap->GetDensityAt(CellCentre), 0.f);
	TestEqual(TEXT("Peak 0 when empty"), Heatmap->GetPeakDensity(), 0.f);
	TestEqual(TEXT("Outside the area"), Heatmap->GetDensityAt(FVector(100000, 0, 0)), 0.f);
	TestEqual(TEXT("Above the area"), Heatmap->GetDensityAt(FVector(50, 50, 5000)), 0.f);

	// One agent in one 1 m² cell = 1 person/m²
	CrowdCrushTests::SpawnAgent(World, CellCentre);
	Heatmap->Tick(0.25f);
	TestEqual(TEXT("1 agent in 1 m²"), Heatmap->GetDensityAt(CellCentre), 1.f, 0.01f);
	TestEqual(TEXT("Peak is that cell"), Heatmap->GetPeakDensity(), 1.f, 0.01f);
	TestEqual(TEXT("Neighbouring cell is empty"), Heatmap->GetDensityAt(CellCentre + FVector(100, 0, 0)), 0.f, 0.01f);

	// Four agents in the same cell = 4 people/m²
	for (int32 i = 0; i < 3; ++i) CrowdCrushTests::SpawnAgent(World, CellCentre);
	Heatmap->Tick(0.25f);
	TestEqual(TEXT("4 agents in 1 m²"), Heatmap->GetDensityAt(CellCentre), 4.f, 0.01f);
	TestEqual(TEXT("Peak follows"), Heatmap->GetPeakDensity(), 4.f, 0.01f);

	// An agent between two cells is split across them (no jumping when crossing a cell border)
	ADensityHeatmap* Second = World->SpawnActor<ADensityHeatmap>(FVector(20000, 0, 0), FRotator::ZeroRotator);
		Second->SmoothingTime = 0.f;
	CrowdCrushTests::SpawnAgent(World, FVector(20000 + 100, 50, 0));	//on the border of two cells in X
	Second->Tick(0.25f);
	TestEqual(TEXT("Split across two cells (left)"), Second->GetDensityAt(FVector(20000 + 50, 50, 0)), 0.5f, 0.01f);
	TestEqual(TEXT("Split across two cells (right)"), Second->GetDensityAt(FVector(20000 + 150, 50, 0)), 0.5f, 0.01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapCumulative, "CrowdCrush.Heatmap.Cumulative", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapCumulative::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;

	ADensityHeatmap* Heatmap = World->SpawnActor<ADensityHeatmap>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;
		Heatmap->Mode = EHeatmapMode::Cumulative;

	const FVector CellCentre(50, 50, 0);

	// 1 s empty then 1 s with one agent: time-average is 0.5 people/m²
	Heatmap->Tick(1.f);
	APawn* Agent = CrowdCrushTests::SpawnAgent(World, CellCentre);
	Heatmap->Tick(1.f);
	TestEqual(TEXT("Time-average since start"), Heatmap->GetDensityAt(CellCentre), 0.5f, 0.01f);

	Heatmap->ResetCumulative();
	TestEqual(TEXT("Reset clears it"), Heatmap->GetDensityAt(CellCentre), 0.f);

	Heatmap->Tick(1.f);
	TestEqual(TEXT("Averages from the reset"), Heatmap->GetDensityAt(CellCentre), 1.f, 0.01f);

	// Live mode ignores history
	Agent->Destroy();
	Heatmap->Mode = EHeatmapMode::Live;
	Heatmap->SmoothingTime = 0.f;
	Heatmap->Tick(1.f);
	TestEqual(TEXT("Live shows the current state"), Heatmap->GetDensityAt(CellCentre), 0.f, 0.01f);
	return true;
}

#endif	// WITH_DEV_AUTOMATION_TESTS
