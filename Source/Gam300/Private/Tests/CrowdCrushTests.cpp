// Automation tests for CrowdCrush. Run in the editor: Tools -> Session Frontend -> Automation -> filter "CrowdCrush",
// or from the command line:
//   UnrealEditor-Cmd.exe Gam300.uproject -ExecCmds="Automation RunTests CrowdCrush; Quit" -unattended -nullrhi -log

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "CrowdSettingsSubsystem.h"
#include "DensityHeatmap.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "JsonObjectConverter.h"
#include "LayoutEditorSystem.h"
#include "LayoutSaveLoad.h"
#include "Mass/EntityFragments.h"
#include "MassEntityManager.h"
#include "MassEntitySubsystem.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ModelImportSubsystem.h"
#include "Waypoint.h"
#include "ThroughputAgentProxy.h"
#include "ThroughputTrigger.h"
#include "Components/TextRenderComponent.h"

#define CC_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

/** Test-only access to AThroughputTrigger's private crossing queue (the processor does this once per frame). */
struct FThroughputTriggerTestAccess {
	static bool HasPendingCrossings(const AThroughputTrigger& Trigger) { return Trigger.HasPendingCrossings(); }
	static void FlushCrossings(AThroughputTrigger& Trigger) { Trigger.FlushCrossings(); }
	static double GetFloorArrowZ(const AThroughputTrigger& Trigger) { return Trigger.FloorArrow->GetComponentLocation().Z; }
	static double GetLabelZ(const AThroughputTrigger& Trigger) { return Trigger.Label->GetComponentLocation().Z; }
};

namespace CrowdCrushTests {

	/** A throw-away game world that has begun play, so subsystems and actors behave as in the packaged game. */
	struct FTestWorld {
		UWorld* World = nullptr;

		/** BeforeBeginPlay runs after the world is set up but before play begins, for actors that a level would already contain. */
		explicit FTestWorld(TFunctionRef<void(UWorld&)> BeforeBeginPlay = [](UWorld&) {}) {
			World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("CrowdCrushTestWorld"));
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
			Context.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
			BeforeBeginPlay(*World);
			World->BeginPlay();
			// Without a game mode nothing flags the world as begun, and actors spawned later would never get BeginPlay
			if (!World->HasBegunPlay()) World->GetWorldSettings()->NotifyBeginPlay();
		}

		~FTestWorld() {
			// Ends play on every actor (so ones left alive, e.g. throughput triggers, leave their static lists) and
			// avoids the engine's "CleanupWorld called on a world that has begun play" warning
			World->EndPlay(EEndPlayReason::Quit);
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

	/** Mass agent radius used for the proxy spheres, in cm */
	constexpr float ProxyRadius = 40.f;

	/**
	 * Moves one agent's proxy sphere in a straight line in 20 cm steps, one pool update per step, like the proxy
	 * processor does every frame. Steps are far smaller than the sphere, so no overlap can be skipped.
	 */
	void WalkProxy(AThroughputAgentProxyPool& Pool, FMassEntityHandle Entity, const FVector& From, const FVector& To) {
		const int32 Steps = FMath::Max(1, FMath::CeilToInt(FVector::Dist(From, To) / 20.0));
		for (int32 Step = 0; Step <= Steps; ++Step) {
			Pool.BeginUpdate();
			Pool.PlaceProxy(Entity, FMath::Lerp(From, To, double(Step) / Steps), ProxyRadius);
			Pool.EndUpdate();
		}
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

	for (const TCHAR* Name : { TEXT("Wall"), TEXT("Pillar"), TEXT("Barrier"), TEXT("Box"), TEXT("Waypoint"), TEXT("Throughput Gate") }) {
		TestNotEqual(FString::Printf(TEXT("Type %s registered"), Name), Layout->FindObjectType(Name), (int32)INDEX_NONE);
	}
	TestEqual(TEXT("Unknown type"), Layout->FindObjectType(TEXT("Spaceship")), (int32)INDEX_NONE);
	TestTrue(TEXT("Waypoint is a waypoint type"), Layout->IsWaypointType(Layout->FindObjectType(TEXT("Waypoint"))));
	TestFalse(TEXT("Wall is not a waypoint type"), Layout->IsWaypointType(Layout->FindObjectType(TEXT("Wall"))));
	TestTrue(TEXT("Throughput Gate is a gate type"), Layout->IsGateType(Layout->FindObjectType(TEXT("Throughput Gate"))));
	TestFalse(TEXT("Waypoint is not a gate type"), Layout->IsGateType(Layout->FindObjectType(TEXT("Waypoint"))));

	// A removed type's entry is reused, so adding and removing types doesn't grow the list
	UStaticMesh* Mesh = Layout->GetObjectTypes()[Layout->FindObjectType(TEXT("Wall"))].Mesh;
	const int32 First = Layout->AddObjectType(TEXT("TestType1"), Mesh);
	const int32 TypeCount = Layout->GetObjectTypes().Num();
	Layout->RemoveObjectType(First);
	TestEqual(TEXT("Removed type is not found"), Layout->FindObjectType(TEXT("TestType1")), (int32)INDEX_NONE);
	const int32 Second = Layout->AddObjectType(TEXT("TestType2"), Mesh);
	TestEqual(TEXT("Removed entry reused"), Second, First);
	TestEqual(TEXT("List didn't grow"), Layout->GetObjectTypes().Num(), TypeCount);
	TestEqual(TEXT("Reused entry has the new name"), Layout->FindObjectType(TEXT("TestType2")), Second);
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

	// Keeping the waypoints, then removing everything
	Layout->DeleteAllObjectsExcept([Layout](int32 TypeIndex) { return Layout->IsWaypointType(TypeIndex); });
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutGates, "CrowdCrush.Layout.ThroughputGates", CC_TEST_FLAGS)
bool FCrowdCrushLayoutGates::RunTest(const FString& Parameters) {
	// A gate already in the level is adopted at BeginPlay, like the level's waypoints
	AThroughputTrigger* LevelGate = nullptr;
	CrowdCrushTests::FTestWorld TestWorld([&LevelGate](UWorld& World) {
		LevelGate = World.SpawnActor<AThroughputTrigger>(FVector(0, 0, 125), FRotator::ZeroRotator);
	});
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Level gate spawned"), LevelGate)) return false;
	const int32 Gate = Layout->FindObjectType(TEXT("Throughput Gate"));

	const int32 LevelGateIndex = Layout->FindObject(LevelGate);
	if (!TestNotEqual(TEXT("Level gate adopted"), LevelGateIndex, (int32)INDEX_NONE)) return false;
	TestEqual(TEXT("Adopted as a gate"), Layout->GetObjects()[LevelGateIndex].TypeIndex, Gate);
	TestFalse(TEXT("Not a level object (it can be clicked and deleted)"), Layout->IsLevelObject(LevelGate));
	TestTrue(TEXT("Level gate shown in game"), LevelGate->bShowPlaneInGame);

	// A placed gate stands on the floor: its plane is centred on the actor, so it's lifted by half its height
	AThroughputTrigger* Placed = Cast<AThroughputTrigger>(Layout->SpawnObject(Gate, FVector(500, 0, 0), 90.f));
	if (!TestNotNull(TEXT("Gate placed"), Placed)) return false;
	TestEqual(TEXT("Plane bottom on the floor"), Placed->GetPlaneBounds().Min.Z, 0.0, 1.0);
	TestTrue(TEXT("Tagged Selectable"), Placed->ActorHasTag(TEXT("Selectable")));
	TestTrue(TEXT("Shown in game"), Placed->bShowPlaneInGame);
	TestEqual(TEXT("Placement rotation"), Placed->GetActorRotation().Yaw, 90.0, 0.1);

	// Clicks (Visibility traces) hit it, so it can be selected in the world
	FHitResult Hit;
	const bool bHit = TestWorld.World->LineTraceSingleByChannel(Hit, FVector(500, 0, 1000), FVector(500, 0, -100), ECC_Visibility);
	TestTrue(TEXT("Click trace hits the gate"), bHit && Hit.GetActor() == Placed);

	// Gizmo scaling resizes the plane, and the floor arrow and label follow its bottom and top edges
	// (1 cm and 40 cm are FloorArrowHeight and LabelGap in ThroughputTrigger.cpp)
	Placed->SetActorScale3D(FVector(1, 2, 2));
	const FBox Scaled = Placed->GetPlaneBounds();
	TestEqual(TEXT("Scaled plane height"), Scaled.GetSize().Z, 2.0 * Placed->PlaneSize.Y, 1.0);
	TestEqual(TEXT("Floor arrow at the scaled bottom edge"), FThroughputTriggerTestAccess::GetFloorArrowZ(*Placed), Scaled.Min.Z + 1.0, 1.0);
	TestEqual(TEXT("Label above the scaled top edge"), FThroughputTriggerTestAccess::GetLabelZ(*Placed), Scaled.Max.Z + 40.0, 1.0);

	// Keeping the gates (as loading a layout saved before gates were part of them does), then removing everything
	Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(0, 500, 0));
	Layout->DeleteAllObjectsExcept([Layout](int32 TypeIndex) { return Layout->IsGateType(TypeIndex); });
	TestEqual(TEXT("Both gates kept"), Layout->GetObjects().Num(), 2);
	Layout->DeleteAllObjects();
	TestEqual(TEXT("Gates deleted with everything else"), Layout->GetObjects().Num(), 0);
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
		TestFalse(FString::Printf(TEXT("'%c' removed"), Illegal), Cleaned.Contains(FString::Chr(Illegal)));
	}
	TestFalse(TEXT("Layout directory is the Saved/Layouts folder"), FLayoutSaveLoad::GetLayoutDirectory().IsEmpty());
	TestTrue(TEXT("Layout directory name"), FLayoutSaveLoad::GetLayoutDirectory().EndsWith(TEXT("Layouts")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutFileFormat, "CrowdCrush.Layout.SaveLoad.FileFormat", CC_TEST_FLAGS)
bool FCrowdCrushLayoutFileFormat::RunTest(const FString& Parameters) {
	// Bump this test together with FLayoutSaveFile::Version
	TestEqual(TEXT("Current file version"), FLayoutSaveFile().Version, 5);

	FLayoutSaveFile File;
	FLayoutSaveObject& Object = File.Objects.AddDefaulted_GetRef();
	Object.Type = TEXT("Wall");
	Object.Location = FVector(1.5, -2.5, 300);
	Object.Rotation = FRotator(0, 90, 0);
	Object.Scale = FVector(4, 0.2, 3);
	FLayoutSaveModel& Model = File.Models.AddDefaulted_GetRef();
	Model.Name = TEXT("Duck");
	Model.Hash = TEXT("cf6b1c5e0b67500c2719e8c47b0e0493");
	Model.File = TEXT("Duck/Duck.glb");

	FString Json;
	if (!TestTrue(TEXT("Serialises"), FJsonObjectConverter::UStructToJsonObjectString(File, Json))) return false;

	FLayoutSaveFile Read;
	if (!TestTrue(TEXT("Parses"), FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Read))) return false;
	if (!TestEqual(TEXT("Object count"), Read.Objects.Num(), 1)) return false;
	TestEqual(TEXT("Type"), Read.Objects[0].Type, FString(TEXT("Wall")));
	TestTrue(TEXT("Location"), Read.Objects[0].Location.Equals(Object.Location));
	TestTrue(TEXT("Rotation"), Read.Objects[0].Rotation.Equals(Object.Rotation));
	TestTrue(TEXT("Scale"), Read.Objects[0].Scale.Equals(Object.Scale));
	if (!TestEqual(TEXT("Model count"), Read.Models.Num(), 1)) return false;
	TestEqual(TEXT("Model name"), Read.Models[0].Name, Model.Name);
	TestEqual(TEXT("Model hash"), Read.Models[0].Hash, Model.Hash);
	TestEqual(TEXT("Model file"), Read.Models[0].File, Model.File);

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

	// Version 4 files predate throughput gates: the current ones are kept. Version 5 files replace them.
	const int32 Gate = Layout->FindObjectType(TEXT("Throughput Gate"));
	Files.Write(TEXT("CrowdCrushTest_V4"), CrowdCrushTests::LayoutJson(4, WallOnly));
	Files.Write(TEXT("CrowdCrushTest_V5"), CrowdCrushTests::LayoutJson(5, WallOnly));
	if (!TestNotNull(TEXT("Gate spawned"), Layout->SpawnObject(Gate, FVector::ZeroVector))) return false;
	TestTrue(TEXT("Load v4"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_V4"), Message));
	TestEqual(TEXT("v4 keeps the gate"), Layout->GetObjectCountOfType(Gate), 1);
	TestTrue(TEXT("Load v5"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_V5"), Message));
	TestEqual(TEXT("v5 replaces the gates"), Layout->GetObjectCountOfType(Gate), 0);

	// A gate round-trips through a file
	Files.Write(TEXT("CrowdCrushTest_Gate"), CrowdCrushTests::LayoutJson(5, CrowdCrushTests::ObjectJson(TEXT("Throughput Gate"), 100, 200, 125)));
	TestTrue(TEXT("Load gate"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_Gate"), Message));
	TestEqual(TEXT("Gate loaded"), Layout->GetObjectCountOfType(Gate), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutImportedModels, "CrowdCrush.Layout.SaveLoad.ImportedModels", CC_TEST_FLAGS)
bool FCrowdCrushLayoutImportedModels::RunTest(const FString& Parameters) {
	using EImportResult = UModelImportSubsystem::EImportResult;

	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UModelImportSubsystem* ModelImport = TestWorld.World->GetSubsystem<UModelImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Model import exists"), ModelImport)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	const FString Name = Files.Reserve(TEXT("CrowdCrushTest_Models"));
	IFileManager& FileManager = IFileManager::Get();

	// One triangle, with its buffer (3 indices, padding, 3 positions) inside the file
	const FString ModelPath = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("CrowdCrushTestTriangle.gltf"));
	FFileHelper::SaveStringToFile(TEXT(R"({
		"asset": {"version": "2.0"},
		"scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
		"meshes": [{"primitives": [{"attributes": {"POSITION": 1}, "indices": 0}]}],
		"buffers": [{"byteLength": 44, "uri": "data:application/octet-stream;base64,AAABAAIAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAACAPwAAAAA="}],
		"bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 6}, {"buffer": 0, "byteOffset": 8, "byteLength": 36}],
		"accessors": [
			{"bufferView": 0, "componentType": 5123, "count": 3, "type": "SCALAR"},
			{"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]}
		]
	})"), *ModelPath);

	// The test world loads the user's real cache: only types this test imported are removed again, whatever happens
	TArray<int32> TestTypes;
	ON_SCOPE_EXIT {
		for (const int32 TypeIndex : TestTypes) {
			ModelImport->RemoveModel(TypeIndex);
		}
		const FString ModelDir = FLayoutSaveLoad::GetModelDirectory(Name);
		for (const TCHAR* Suffix : {TEXT(""), TEXT(".tmp"), TEXT(".old")}) {
			FileManager.DeleteDirectory(*(ModelDir + Suffix), false, true);
		}
		FileManager.Delete(*ModelPath, false, true, true);
	};

	// AlreadyImported: left in the cache by a run that crashed. It's this test's triangle, so it's used and removed too.
	int32 Type = INDEX_NONE;
	const EImportResult Result = ModelImport->ImportModel(ModelPath, Type);
	if (Type != INDEX_NONE) {
		TestTypes.Add(Type);
	}
	if (!TestTrue(TEXT("Imported: ") + ModelImport->GetLastMessage(), Result == EImportResult::Imported || Result == EImportResult::AlreadyImported)) return false;
	const FMD5Hash Hash = ModelImport->GetModelHash(Type);
	TestTrue(TEXT("Model has a hash"), Hash.IsValid());

	Layout->SpawnObjectAt(Type, FTransform(FVector(0, 0, 100)));
	Layout->SpawnObjectAt(Type, FTransform(FVector(500, 0, 100)));
	if (!TestEqual(TEXT("Two models placed"), Layout->GetObjects().Num(), 2)) return false;

	FString Message;
	const bool bSaved = FLayoutSaveLoad::Save(*Layout, Name, Message);
	if (!TestTrue(TEXT("Save: ") + Message, bSaved)) return false;

	// The file lists the model once, with its hash and a copy next to the layout
	FString Json;
	FLayoutSaveFile SaveFile;
	FFileHelper::LoadFileToString(Json, *(FLayoutSaveLoad::GetLayoutDirectory() / (Name + TEXT(".json"))));
	if (!TestTrue(TEXT("Saved file parses"), FJsonObjectConverter::JsonObjectStringToUStruct(Json, &SaveFile))) return false;
	if (!TestEqual(TEXT("One model in the file"), SaveFile.Models.Num(), 1)) return false;
	TestEqual(TEXT("Model hash saved"), SaveFile.Models[0].Hash, LexToString(Hash));
	TestTrue(TEXT("Model copied next to the layout"), FPaths::FileExists(FLayoutSaveLoad::GetModelDirectory(Name) / SaveFile.Models[0].File));

	// Removed from the palette: loading brings it back from the layout's copy
	ModelImport->RemoveModel(Type);
	TestFalse(TEXT("Model removed"), ModelImport->IsImportedType(Type));
	TestEqual(TEXT("Its objects went with it"), Layout->GetObjects().Num(), 0);

	const bool bLoaded = FLayoutSaveLoad::Load(*Layout, Name, Message);
	if (!TestTrue(TEXT("Load: ") + Message, bLoaded)) return false;
	if (!TestEqual(TEXT("Both objects back"), Layout->GetObjects().Num(), 2)) return false;
	const int32 LoadedType = Layout->GetObjects()[0].TypeIndex;
	// The re-import usually takes over the removed model's palette slot, so it may have the same index as before
	if (ModelImport->IsImportedType(LoadedType)) {
		TestTypes.AddUnique(LoadedType);
	}
	TestTrue(TEXT("Objects use the re-imported model"), ModelImport->IsImportedType(LoadedType));
	TestTrue(TEXT("Same model"), ModelImport->GetModelHash(LoadedType) == Hash);
	TestTrue(TEXT("Message says the model was added: ") + Message, Message.Contains(TEXT("added to the palette from the layout")));

	// Saving again while the cache copy is fine replaces the model folder without leaving temporary folders behind
	const bool bResaved = FLayoutSaveLoad::Save(*Layout, Name, Message);
	TestTrue(TEXT("Save again: ") + Message, bResaved);
	TestTrue(TEXT("Model still next to the layout"), FPaths::FileExists(FLayoutSaveLoad::GetModelDirectory(Name) / SaveFile.Models[0].File));
	TestFalse(TEXT("No .tmp left"), FileManager.DirectoryExists(*(FLayoutSaveLoad::GetModelDirectory(Name) + TEXT(".tmp"))));
	TestFalse(TEXT("No .old left"), FileManager.DirectoryExists(*(FLayoutSaveLoad::GetModelDirectory(Name) + TEXT(".old"))));

	// The cache copy is lost (e.g. copying into the cache failed on this computer): saving again keeps the layout's
	// own copy, which is now the only one
	FileManager.DeleteDirectory(*ModelImport->GetModelFolder(LoadedType), false, true);
	const bool bSavedWithoutCache = FLayoutSaveLoad::Save(*Layout, Name, Message);
	TestTrue(TEXT("Save without a cache copy: ") + Message, bSavedWithoutCache);
	TestTrue(TEXT("Layout's copy kept"), FPaths::FileExists(FLayoutSaveLoad::GetModelDirectory(Name) / SaveFile.Models[0].File));

	// Loading again finds the model in the palette instead of importing a second copy
	const int32 TypeCount = Layout->GetObjectTypes().Num();
	FLayoutSaveLoad::Load(*Layout, Name, Message);
	TestEqual(TEXT("No new type"), Layout->GetObjectTypes().Num(), TypeCount);
	TestEqual(TEXT("Same objects"), Layout->GetObjects().Num(), 2);
	TestEqual(TEXT("Same type"), Layout->GetObjects()[0].TypeIndex, LoadedType);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Throughput trigger (crossing logic is driven with the processor's own proxy pool, so no Mass entities are needed)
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

// A plane at the origin with the arrow along +X counts a sphere that overlaps it coming from -X and leaves on +X.
// Each test below walks proxy spheres exactly as UThroughputAgentProxyProcessor does and then flushes the crossings.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushThroughputForward, "CrowdCrush.Throughput.Crossing.Forward", CC_TEST_FLAGS)
bool FCrowdCrushThroughputForward::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	AThroughputTrigger* Trigger = TestWorld.World->SpawnActor<AThroughputTrigger>(FVector::ZeroVector, FRotator::ZeroRotator);
	AThroughputAgentProxyPool* Pool = TestWorld.World->SpawnActor<AThroughputAgentProxyPool>();
	if (!TestNotNull(TEXT("Trigger spawned"), Trigger) || !TestNotNull(TEXT("Pool spawned"), Pool)) return false;

	// Walk from the arrow's side, through the plane, out the other side
	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(1, 1), FVector(-200, 0, 0), FVector(200, 0, 0));

	// The overlaps only queue the crossing; it is counted when the processor flushes after moving the spheres
	TestTrue(TEXT("Crossing queued"), FThroughputTriggerTestAccess::HasPendingCrossings(*Trigger));
	TestEqual(TEXT("Not counted before the flush"), Trigger->GetCount(), 0);
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	TestEqual(TEXT("Counted once"), Trigger->GetCount(), 1);
	TestFalse(TEXT("Queue emptied by the flush"), FThroughputTriggerTestAccess::HasPendingCrossings(*Trigger));

	// A second agent passing counts again, and a flush with nothing queued changes nothing
	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(2, 1), FVector(-200, 50, 0), FVector(200, 50, 0));
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	TestEqual(TEXT("Second agent counted, flushes don't double count"), Trigger->GetCount(), 2);

	// A sphere that passes beside the plane (outside its 4 m width) never overlaps it
	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(3, 1), FVector(-200, 600, 0), FVector(200, 600, 0));
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	TestEqual(TEXT("Walking past beside the plane isn't counted"), Trigger->GetCount(), 2);

	Trigger->ResetCounts();
	TestEqual(TEXT("Reset"), Trigger->GetCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushThroughputWrongWay, "CrowdCrush.Throughput.Crossing.WrongWayAndTurnBack", CC_TEST_FLAGS)
bool FCrowdCrushThroughputWrongWay::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	AThroughputTrigger* Trigger = TestWorld.World->SpawnActor<AThroughputTrigger>(FVector::ZeroVector, FRotator::ZeroRotator);
	AThroughputAgentProxyPool* Pool = TestWorld.World->SpawnActor<AThroughputAgentProxyPool>();
	if (!TestNotNull(TEXT("Trigger spawned"), Trigger) || !TestNotNull(TEXT("Pool spawned"), Pool)) return false;

	// Against the arrow: never counted
	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(1, 1), FVector(200, 0, 0), FVector(-200, 0, 0));
	TestFalse(TEXT("Wrong way queues nothing"), FThroughputTriggerTestAccess::HasPendingCrossings(*Trigger));
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	TestEqual(TEXT("Wrong way isn't counted"), Trigger->GetCount(), 0);

	// Walks into the plane from the arrow's side, then turns back out the same side: not a crossing
	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(2, 1), FVector(-200, 0, 0), FVector(-20, 0, 0));
	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(2, 1), FVector(-20, 0, 0), FVector(-200, 0, 0));
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	TestEqual(TEXT("Turning back isn't counted"), Trigger->GetCount(), 0);

	// The same agent then going all the way through counts exactly once, not once per touch of the plane
	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(2, 1), FVector(-200, 0, 0), FVector(200, 0, 0));
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	TestEqual(TEXT("Then crossing counts once"), Trigger->GetCount(), 1);

	// Enters from the arrow's side, goes past the middle, then retreats the way it came: still not counted
	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(3, 1), FVector(-200, 0, 0), FVector(20, 0, 0));
	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(3, 1), FVector(20, 0, 0), FVector(-200, 0, 0));
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	TestEqual(TEXT("Retreating from the far half isn't counted"), Trigger->GetCount(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushThroughputMovedGate, "CrowdCrush.Throughput.Crossing.MovedGate", CC_TEST_FLAGS)
bool FCrowdCrushThroughputMovedGate::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	AThroughputTrigger* Trigger = TestWorld.World->SpawnActor<AThroughputTrigger>(FVector(200, 0, 0), FRotator::ZeroRotator);
	AThroughputAgentProxyPool* Pool = TestWorld.World->SpawnActor<AThroughputAgentProxyPool>();
	if (!TestNotNull(TEXT("Trigger spawned"), Trigger) || !TestNotNull(TEXT("Pool spawned"), Pool)) return false;

	// A standing agent; the gate is dragged against its arrow right over it (as with the layout editor's gizmo).
	// Seen from the gate, the agent came in from the arrow's side and left on the far side, but it never walked.
	const FMassEntityHandle Standing(1, 1);
	CrowdCrushTests::WalkProxy(*Pool, Standing, FVector::ZeroVector, FVector::ZeroVector);
	for (double X = 200.0; X >= -200.0; X -= 20.0) {
		Trigger->SetActorLocation(FVector(X, 0, 0));
		CrowdCrushTests::WalkProxy(*Pool, Standing, FVector::ZeroVector, FVector::ZeroVector);
	}
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	TestEqual(TEXT("Dragging the gate over a standing agent isn't counted"), Trigger->GetCount(), 0);

	// Once the gate stops, agents walking through it count as usual
	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(2, 1), FVector(-400, 0, 0), FVector(0, 0, 0));
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	TestEqual(TEXT("Walking through the moved gate counts"), Trigger->GetCount(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushThroughputReleased, "CrowdCrush.Throughput.Crossing.ReleasedInsidePlane", CC_TEST_FLAGS)
bool FCrowdCrushThroughputReleased::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	AThroughputTrigger* Trigger = TestWorld.World->SpawnActor<AThroughputTrigger>(FVector::ZeroVector, FRotator::ZeroRotator);
	AThroughputAgentProxyPool* Pool = TestWorld.World->SpawnActor<AThroughputAgentProxyPool>();
	if (!TestNotNull(TEXT("Trigger spawned"), Trigger) || !TestNotNull(TEXT("Pool spawned"), Pool)) return false;

	// An agent that is inside the plane on the far half (it would count if it kept walking) disappears: the processor
	// stops placing its sphere, so the pool takes the sphere back. That must not count as a crossing.
	const FMassEntityHandle Entity(1, 1);
	CrowdCrushTests::WalkProxy(*Pool, Entity, FVector(-200, 0, 0), FVector(20, 0, 0));
	TestEqual(TEXT("Sphere active while the agent is near"), Pool->GetNumActive(), 1);

	Pool->BeginUpdate();
	Pool->EndUpdate();
	TestEqual(TEXT("Sphere taken back"), Pool->GetNumActive(), 0);
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	TestEqual(TEXT("A released sphere isn't counted"), Trigger->GetCount(), 0);

	// The pooled sphere is reused for the next agent and starts clean: that agent walking away on the far side
	// (never having come from the arrow's side) isn't counted either
	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(2, 1), FVector(20, 0, 0), FVector(200, 0, 0));
	FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
	TestEqual(TEXT("Reused sphere carries no history"), Trigger->GetCount(), 0);
	TestEqual(TEXT("Sphere was reused, not created again"), Pool->GetNumTotal(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushThroughputRotated, "CrowdCrush.Throughput.Crossing.RotatedPlanes", CC_TEST_FLAGS)
bool FCrowdCrushThroughputRotated::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	AThroughputAgentProxyPool* Pool = TestWorld.World->SpawnActor<AThroughputAgentProxyPool>();
	if (!TestNotNull(TEXT("Pool spawned"), Pool)) return false;

	// The counted direction follows the actor's rotation: yaw 90 counts walking along +Y, yaw 180 along -X
	struct FCase { double Yaw; FVector Along; };
	const FCase Cases[] = { { 90.0, FVector(0, 1, 0) }, { 180.0, FVector(-1, 0, 0) }, { -90.0, FVector(0, -1, 0) } };
	int32 EntityIndex = 1;
	for (const FCase& Case : Cases) {
		const FString Label = FString::Printf(TEXT("yaw %g"), Case.Yaw);
		AThroughputTrigger* Trigger = TestWorld.World->SpawnActor<AThroughputTrigger>(FVector::ZeroVector, FRotator(0.0, Case.Yaw, 0.0));
		if (!TestNotNull(*(Label + TEXT(": trigger spawned")), Trigger)) return false;

		CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(EntityIndex++, 1), -200.0 * Case.Along, 200.0 * Case.Along);
		FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
		TestEqual(*(Label + TEXT(": along the arrow counts")), Trigger->GetCount(), 1);

		CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(EntityIndex++, 1), 200.0 * Case.Along, -200.0 * Case.Along);
		FThroughputTriggerTestAccess::FlushCrossings(*Trigger);
		TestEqual(*(Label + TEXT(": against the arrow doesn't count")), Trigger->GetCount(), 1);

		Trigger->Destroy();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushThroughputOpposite, "CrowdCrush.Throughput.Crossing.OppositePlanes", CC_TEST_FLAGS)
bool FCrowdCrushThroughputOpposite::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	// Two planes on one opening with opposite arrows, as the docs suggest for counting both directions
	AThroughputTrigger* Entering = TestWorld.World->SpawnActor<AThroughputTrigger>(FVector::ZeroVector, FRotator::ZeroRotator);
	AThroughputTrigger* Leaving = TestWorld.World->SpawnActor<AThroughputTrigger>(FVector::ZeroVector, FRotator(0.0, 180.0, 0.0));
	AThroughputAgentProxyPool* Pool = TestWorld.World->SpawnActor<AThroughputAgentProxyPool>();
	if (!TestNotNull(TEXT("Planes spawned"), Entering) || !TestNotNull(TEXT("Second plane"), Leaving) || !TestNotNull(TEXT("Pool"), Pool)) return false;

	auto Flush = [&]() {
		FThroughputTriggerTestAccess::FlushCrossings(*Entering);
		FThroughputTriggerTestAccess::FlushCrossings(*Leaving);
	};

	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(1, 1), FVector(-200, 0, 0), FVector(200, 0, 0));
	Flush();
	TestEqual(TEXT("Walking in: first plane counts"), Entering->GetCount(), 1);
	TestEqual(TEXT("Walking in: opposite plane doesn't"), Leaving->GetCount(), 0);

	CrowdCrushTests::WalkProxy(*Pool, FMassEntityHandle(2, 1), FVector(200, 0, 0), FVector(-200, 0, 0));
	Flush();
	TestEqual(TEXT("Walking out: first plane unchanged"), Entering->GetCount(), 1);
	TestEqual(TEXT("Walking out: opposite plane counts"), Leaving->GetCount(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushThroughputPool, "CrowdCrush.Throughput.ProxyPool", CC_TEST_FLAGS)
bool FCrowdCrushThroughputPool::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	AThroughputAgentProxyPool* Pool = TestWorld.World->SpawnActor<AThroughputAgentProxyPool>();
	if (!TestNotNull(TEXT("Pool spawned"), Pool)) return false;

	TestEqual(TEXT("Empty at the start"), Pool->GetNumActive(), 0);

	Pool->BeginUpdate();
	Pool->PlaceProxy(FMassEntityHandle(1, 1), FVector(0, 1000, 0), CrowdCrushTests::ProxyRadius);
	Pool->PlaceProxy(FMassEntityHandle(2, 1), FVector(0, 2000, 0), CrowdCrushTests::ProxyRadius);
	Pool->EndUpdate();
	TestEqual(TEXT("Two agents, two active spheres"), Pool->GetNumActive(), 2);
	TestEqual(TEXT("Two spheres created"), Pool->GetNumTotal(), 2);

	// Placing the same agent again moves its sphere instead of taking another
	Pool->BeginUpdate();
	Pool->PlaceProxy(FMassEntityHandle(1, 1), FVector(0, 1100, 0), CrowdCrushTests::ProxyRadius);
	Pool->EndUpdate();
	TestEqual(TEXT("Agent 2 not placed this update: its sphere is taken back"), Pool->GetNumActive(), 1);
	TestEqual(TEXT("Nothing created or destroyed"), Pool->GetNumTotal(), 2);

	// A new agent reuses the free sphere
	Pool->BeginUpdate();
	Pool->PlaceProxy(FMassEntityHandle(1, 1), FVector(0, 1100, 0), CrowdCrushTests::ProxyRadius);
	Pool->PlaceProxy(FMassEntityHandle(3, 1), FVector(0, 3000, 0), CrowdCrushTests::ProxyRadius);
	Pool->EndUpdate();
	TestEqual(TEXT("Two active again"), Pool->GetNumActive(), 2);
	TestEqual(TEXT("Free sphere reused, none created"), Pool->GetNumTotal(), 2);

	// A same index with another serial number is another agent (indices get reused after despawn)
	Pool->BeginUpdate();
	Pool->PlaceProxy(FMassEntityHandle(1, 2), FVector(0, 1100, 0), CrowdCrushTests::ProxyRadius);
	Pool->EndUpdate();
	TestEqual(TEXT("Old serial released, new serial active"), Pool->GetNumActive(), 1);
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

// ---------------------------------------------------------------------------------------------------------------------
// Placed objects and waypoints (CLAUDE.md requirements the layout editor must keep)
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutPlaced, "CrowdCrush.Layout.PlacedObjectProperties", CC_TEST_FLAGS)
bool FCrowdCrushLayoutPlaced::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	// The engine's basic shapes are 100 cm across, so a shape is lifted by half its scaled height to stand on the floor
	struct FCase { const TCHAR* Type; FVector Scale; double Lift; };
	const FCase Cases[] = {
		{ TEXT("Wall"),    FVector(4.0, 0.2, 3.0), 150.0 },
		{ TEXT("Pillar"),  FVector(0.6, 0.6, 3.0), 150.0 },
		{ TEXT("Barrier"), FVector(2.0, 0.1, 1.0), 50.0 },
		{ TEXT("Box"),     FVector(1.0, 1.0, 1.0), 50.0 },
	};

	for (const FCase& Case : Cases) {
		const FString Label(Case.Type);
		AActor* Actor = Layout->SpawnObject(Layout->FindObjectType(Label), FVector(10, 20, 0));
		if (!TestNotNull(*(Label + TEXT(": spawned")), Actor)) continue;

		TestTrue(*(Label + TEXT(": scale from the type table")), Actor->GetActorScale3D().Equals(Case.Scale, 0.01));
		TestEqual(*(Label + TEXT(": bottom rests on the given Z")), Actor->GetActorLocation().Z, Case.Lift, 0.5);

		const AStaticMeshActor* MeshActor = Cast<AStaticMeshActor>(Actor);
		if (!TestNotNull(*(Label + TEXT(": is a static mesh actor")), MeshActor)) continue;
		const UStaticMeshComponent* Mesh = MeshActor->GetStaticMeshComponent();
		TestTrue(*(Label + TEXT(": has a mesh")), Mesh->GetStaticMesh() != nullptr);
		// Movable so the gizmo can move it during play
		TestTrue(*(Label + TEXT(": movable")), Mesh->Mobility == EComponentMobility::Movable);
		// Without this Recast builds walkable navmesh inside tall boxes and agents spawn trapped there
		TestTrue(*(Label + TEXT(": navmesh treats the inside as solid")), Mesh->bFillCollisionUnderneathForNavmesh);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutWaypointBlueprint, "CrowdCrush.Layout.WaypointIsBlueprint", CC_TEST_FLAGS)
bool FCrowdCrushLayoutWaypointBlueprint::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	AActor* Waypoint = Layout->SpawnObject(Layout->FindObjectType(TEXT("Waypoint")), FVector::ZeroVector);
	if (!TestNotNull(TEXT("Waypoint spawned"), Waypoint)) return false;
	TestTrue(TEXT("Is an AWaypoint, so agents can pick it"), Waypoint->IsA<AWaypoint>());
	// If /Game/CustomBlueprints/waypointbp is missing or renamed the type silently falls back to the bare C++ class,
	// which has no visible, clickable mesh
	TestTrue(TEXT("waypointbp was found (not the bare C++ class)"), Waypoint->GetClass() != AWaypoint::StaticClass());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAdoptWaypoints, "CrowdCrush.Layout.AdoptLevelWaypoints", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAdoptWaypoints::RunTest(const FString& Parameters) {
	// Two waypoints that the "level" already contains when play begins
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		World.SpawnActor<AWaypoint>(FVector(100, 0, 0), FRotator::ZeroRotator);
		World.SpawnActor<AWaypoint>(FVector(200, 0, 0), FRotator::ZeroRotator);
	});
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	if (!TestEqual(TEXT("Both level waypoints adopted"), Layout->GetWaypointCount(), 2)) return false;
	for (const FLayoutObject& Object : Layout->GetObjects()) {
		TestTrue(TEXT("Adopted waypoint can be selected by the gizmo"), Object.Actor->ActorHasTag(TEXT("Selectable")));
		TestTrue(TEXT("Adopted waypoint is a layout object"), Object.Actor->ActorHasTag(TEXT("LayoutObject")));
		TestTrue(TEXT("Adopted waypoint is named"), Object.Name.StartsWith(TEXT("Waypoint_")));
	}

	// Adopted waypoints can be deleted like placed ones
	AActor* First = Layout->GetObjects()[0].Actor;
	TestTrue(TEXT("Delete adopted waypoint"), Layout->DeleteObject(First));
	TestEqual(TEXT("One left"), Layout->GetWaypointCount(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutWaypointRoundTrip, "CrowdCrush.Layout.SaveLoad.WaypointRoundTrip", CC_TEST_FLAGS)
bool FCrowdCrushLayoutWaypointRoundTrip::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	const FString Name = Files.Reserve(TEXT("CrowdCrushTest_Waypoints"));
	const int32 Waypoint = Layout->FindObjectType(TEXT("Waypoint"));

	AActor* A = Layout->SpawnObjectAt(Waypoint, FTransform(FVector(1000, 2000, 0)));
	AActor* B = Layout->SpawnObjectAt(Waypoint, FTransform(FVector(-3000, 400, 0)));
	Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(0, 0, 0));
	if (!TestNotNull(TEXT("Waypoints spawned"), A) || !TestNotNull(TEXT("Waypoints spawned"), B)) return false;
	const FVector LocationA = A->GetActorLocation();
	const FVector LocationB = B->GetActorLocation();

	FString Message;
	if (!TestTrue(TEXT("Save"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;

	// Everything is cleared and a stray waypoint is added: a version 2 file must replace it, not merge with it
	Layout->DeleteAllObjects();
	Layout->SpawnObject(Waypoint, FVector(77, 77, 0));
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, Name, Message))) return false;

	TestEqual(TEXT("Both saved waypoints back, stray one gone"), Layout->GetWaypointCount(), 2);
	TestEqual(TEXT("Waypoints and the wall"), Layout->GetObjects().Num(), 3);

	bool bFoundA = false, bFoundB = false, bFoundStray = false;
	for (const FLayoutObject& Object : Layout->GetObjects()) {
		if (!Layout->IsWaypointType(Object.TypeIndex)) continue;
		const FVector Location = Object.Actor->GetActorLocation();
		bFoundA |= Location.Equals(LocationA, 0.1);
		bFoundB |= Location.Equals(LocationB, 0.1);
		bFoundStray |= Location.Equals(FVector(77, 77, 0), 0.1);
		TestTrue(TEXT("Loaded waypoint uses the same class as the placed one"), Object.Actor->GetClass() == A->GetClass());
	}
	TestTrue(TEXT("Waypoint A restored at its position"), bFoundA);
	TestTrue(TEXT("Waypoint B restored at its position"), bFoundB);
	TestFalse(TEXT("Stray waypoint removed"), bFoundStray);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Heatmap with Mass agents (what the product actually uses)
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushHeatmapMass, "CrowdCrush.Heatmap.MassEntities", CC_TEST_FLAGS)
bool FCrowdCrushHeatmapMass::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;

	UMassEntitySubsystem* MassSubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Mass entity subsystem exists in a game world"), MassSubsystem)) return false;
	FMassEntityManager& Entities = MassSubsystem->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{ FTransformFragment::StaticStruct() });

	auto SpawnEntity = [&](const FVector& Location) {
		const FMassEntityHandle Entity = Entities.CreateEntity(Archetype);
		Entities.GetFragmentDataChecked<FTransformFragment>(Entity).SetTransform(FTransform(Location));
		return Entity;
	};

	ADensityHeatmap* Heatmap = World->SpawnActor<ADensityHeatmap>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;
	Heatmap->SmoothingTime = 0.f;
	const FVector CellCentre(50, 50, 0);

	// One Mass entity in a 1 m² cell is 1 person/m²
	const FMassEntityHandle First = SpawnEntity(CellCentre);
	Heatmap->Tick(1.f);
	TestEqual(TEXT("1 Mass agent in 1 m²"), Heatmap->GetDensityAt(CellCentre), 1.f, 0.01f);

	// Four entities and an actor agent in one cell are summed (Mass and actor agents are both counted)
	for (int32 i = 0; i < 2; ++i) SpawnEntity(CellCentre);
	CrowdCrushTests::SpawnAgent(World, CellCentre);
	Heatmap->Tick(1.f);
	TestEqual(TEXT("3 Mass agents + 1 actor agent in 1 m²"), Heatmap->GetDensityAt(CellCentre), 4.f, 0.01f);
	TestEqual(TEXT("Peak follows"), Heatmap->GetPeakDensity(), 4.f, 0.01f);

	// Entities above the box or beside it aren't counted
	SpawnEntity(FVector(50, 50, 5000));
	SpawnEntity(FVector(100000, 0, 0));
	Heatmap->Tick(1.f);
	TestEqual(TEXT("Outside the box ignored"), Heatmap->GetDensityAt(CellCentre), 4.f, 0.01f);
	TestEqual(TEXT("Peak unchanged"), Heatmap->GetPeakDensity(), 4.f, 0.01f);

	// A destroyed entity stops being counted
	Entities.DestroyEntity(First);
	Heatmap->Tick(1.f);
	TestEqual(TEXT("Destroyed entity removed"), Heatmap->GetDensityAt(CellCentre), 3.f, 0.01f);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Runtime contracts: things the game finds by name or path and that fail silently when something is renamed or not cooked.
// Run these in a packaged Development .exe too (-ExecCmds="Automation RunTests CrowdCrush.Contracts") to catch cook gaps.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAssetsLoadable, "CrowdCrush.Contracts.AssetsLoadable", CC_TEST_FLAGS)
bool FCrowdCrushAssetsLoadable::RunTest(const FString& Parameters) {
	const TCHAR* Assets[] = {
		TEXT("/Game/Heatmap/M_DensityHeatmap.M_DensityHeatmap"),
		TEXT("/Game/CrowdCrush/M_SelectionOutline.M_SelectionOutline"),
		TEXT("/Game/CrowdCrush/M_ThroughputTint.M_ThroughputTint"),
	};
	for (const TCHAR* Path : Assets) {
		TestNotNull(FString::Printf(TEXT("%s loads"), Path), StaticLoadObject(UObject::StaticClass(), nullptr, Path));
	}
	TestNotNull(TEXT("waypointbp class loads"), StaticLoadClass(AActor::StaticClass(), nullptr, TEXT("/Game/CustomBlueprints/waypointbp.waypointbp_C")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPauseReflection, "CrowdCrush.Contracts.PauseReflection", CC_TEST_FLAGS)
bool FCrowdCrushPauseReflection::RunTest(const FString& Parameters) {
	// UCrowdSimulationSubsystem sets this protected engine property by reflection so the camera works while paused
	const FBoolProperty* FullTick = FindFProperty<FBoolProperty>(APlayerController::StaticClass(), TEXT("bShouldPerformFullTickWhenPaused"));
	TestNotNull(TEXT("APlayerController::bShouldPerformFullTickWhenPaused exists"), FullTick);
	return true;
}

#endif	// WITH_DEV_AUTOMATION_TESTS
