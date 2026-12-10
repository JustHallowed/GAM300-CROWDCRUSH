// Automation tests for CrowdCrush. Run in the editor: Tools -> Session Frontend -> Automation -> filter "CrowdCrush",
// or from the command line:
//   UnrealEditor-Cmd.exe Gam300.uproject -ExecCmds="Automation RunTests CrowdCrush; Quit" -unattended -nullrhi -log

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Count.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "ControllerEndFragment.h"
#include "ControllerFloorFragment.h"
#include "ControllerIndexFragment.h"
#include "ControllerSequenceFinishedCondition.h"
#include "CrowdAgentFragment.h"
#include "CrowdGroundFragment.h"
#include "CrowdCollisionProcessor.h"
#include "CrowdGroundProcessor.h"
#include "CrowdLaneSettings.h"
#include "BaseControllerProcessor.h"
#include "RuntimeNavigationSubsystem.h"
#include "CrowdPersonality.h"
#include "CrowdRouteChoice.h"
#include "CrowdZoneCostSnapshot.h"
#include "CrowdDensityField.h"
#include "CrowdDensitySubsystem.h"
#include "Misc/ScopeExit.h"
#include "CrowdRoutePreference.h"
#include "HAL/PlatformTime.h"
#include "CrowdEscalator.h"
#include "CrowdGantry.h"
#include "CrowdLiftActor.h"
#include "NavigationSystem.h"
#include "QueueAtGateTask.h"
#include "Algo/AllOf.h"
#include "Algo/IsSorted.h"
#include "Algo/Count.h"
#include "CrowdLaneZone.h"
#include "PersonalityRollCondition.h"
#include "CrowdPersonalityLibrary.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdZoneSubsystem.h"
#include "MassNavMeshNavigationFragments.h"
#include "NavCorridor.h"
#include "ZoneGraphSubsystem.h"
#include "ControllerStorageFragment.h"
#include "CrowdReplaySubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "LayoutReplayTrack.h"
#include "ReplayAgentTrack.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "WalkToDestinationTask.h"
#include "CrowdAudioSettings.h"
#include "CrowdAudioSpace.h"
#include "CrowdAudioVoices.h"
#include "CrowdSettingsSubsystem.h"
#include "CrowdReplaySettings.h"
#include "CrowdSimulationSubsystem.h"
#include "DensityHeatmap.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "DxfViews.h"
#include "FloorplanImage.h"
#include "FloorplanUnderlay.h"
#include "EngineUtils.h"
#include "FolderUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "ImGuiTheme.h"
#include "JsonObjectConverter.h"
#include "LayoutAgentTools.h"
#include "LayoutClipboard.h"
#include "LayoutEditorSystem.h"
#include "LayoutObjectState.h"
#include "LayoutSaveLoad.h"
#include "LayoutThumbnails.h"
#include "LayoutWaypointNames.h"
#include "LayoutUndoRedoSystem.h"
#include "Mass/EntityFragments.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassExecutionContext.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassNavigationFragments.h"
#include "MassTypeManager.h"
#include "McpServer.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ModelImportSubsystem.h"
#include "FloorAlignment.h"
#include "Matching.h"
#include "Modules/ModuleManager.h"
#include "OccupancyGrid.h"
#include "OsmMapActor.h"
#include "ProceduralMeshComponent.h"
#include "ProjectFiles.h"
#include "Sound/SoundBase.h"
#include "SectionLines.h"
#include "SiteImportSubsystem.h"
#include "SpawnerWaypoint.h"
#include "StationMapSettings.h"
#include "Waypoint.h"
#include "WaypointHandlerSubsystem.h"
#include "ThroughputAgentProxy.h"
#include "ThroughputTrigger.h"
#include "BaseWaypoint.h"
#include "Components/TextRenderComponent.h"

#include "CrowdCrushTestHelpers.h"
#include "LayoutAgentTestHelpers.h"
#include "CaptureOverlay.h"

/** Test-only access to AThroughputTrigger's private crossing queue (the processor does this once per frame). */
struct FThroughputTriggerTestAccess {
	static bool HasPendingCrossings(const AThroughputTrigger& Trigger) { return Trigger.HasPendingCrossings(); }
	static void FlushCrossings(AThroughputTrigger& Trigger) { Trigger.FlushCrossings(); }
	static double GetFloorArrowZ(const AThroughputTrigger& Trigger) { return Trigger.FloorArrow->GetComponentLocation().Z; }
	static double GetLabelZ(const AThroughputTrigger& Trigger) { return Trigger.Label->GetComponentLocation().Z; }
};

namespace CrowdCrushTests {

	/** Gate settings with every agent queuing alike: single file on the zone's line, no gaps of their own, nobody cutting in */
	FCrowdGateTuning SingleFileGates() {
		FCrowdGateTuning Tuning;
		Tuning.QueueSway = 0.f;
		Tuning.GapByPatience = FFloatInterval(0.f, 0.f);
		Tuning.GapVariation = 0.f;
		Tuning.CutChance = 0.f;
		return Tuning;
	}

	/** While it exists, the project's Crowd Lanes gate settings queue in single file (SingleFileGates), for tests of exact places */
	struct FSingleFileGates {
		FCrowdGateTuning Saved;
		FSingleFileGates() {
			UCrowdLaneSettings* Settings = GetMutableDefault<UCrowdLaneSettings>();
			Saved = Settings->Gates;
			Settings->Gates = SingleFileGates();
		}
		~FSingleFileGates() { GetMutableDefault<UCrowdLaneSettings>()->Gates = Saved; }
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

	for (const TCHAR* Name : { TEXT("Wall"), TEXT("Pillar"), TEXT("Barrier"), TEXT("Box"), TEXT("Floor"), TEXT("Waypoint"), TEXT("Throughput Gate"), TEXT("Spawner"), TEXT("Lane Zone") }) {
		TestNotEqual(FString::Printf(TEXT("Type %s registered"), Name), Layout->FindObjectType(Name), (int32)INDEX_NONE);
	}
	TestEqual(TEXT("Unknown type"), Layout->FindObjectType(TEXT("Spaceship")), (int32)INDEX_NONE);
	TestTrue(TEXT("Waypoint is a waypoint type"), Layout->IsWaypointType(Layout->FindObjectType(TEXT("Waypoint"))));
	TestFalse(TEXT("Wall is not a waypoint type"), Layout->IsWaypointType(Layout->FindObjectType(TEXT("Wall"))));
	TestTrue(TEXT("Throughput Gate is a gate type"), Layout->IsGateType(Layout->FindObjectType(TEXT("Throughput Gate"))));
	TestFalse(TEXT("Waypoint is not a gate type"), Layout->IsGateType(Layout->FindObjectType(TEXT("Waypoint"))));
	TestTrue(TEXT("Spawner is a spawner type"), Layout->IsSpawnerType(Layout->FindObjectType(TEXT("Spawner"))));
	TestEqual(TEXT("The old ACrowdSpawner type is gone, so old files skip it"), Layout->FindObjectType(TEXT("Crowd Spawner")), (int32)INDEX_NONE);
	TestFalse(TEXT("Throughput Gate is not a spawner type"), Layout->IsSpawnerType(Layout->FindObjectType(TEXT("Throughput Gate"))));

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutSpawnWithSize, "CrowdCrush.Layout.SpawnWithSize", CC_TEST_FLAGS)
bool FCrowdCrushLayoutSpawnWithSize::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	// Place / Edit's Width / Length / Height scale a block's default size
	const int32 Wall = Layout->FindObjectType(TEXT("Wall"));
	const FVector DefaultScale = Layout->GetObjectTypes()[Wall].Scale;
	AActor* Sized = Layout->SpawnObject(Wall, FVector(0, 0, 0), 0.f, FVector(2.0, 1.0, 3.0));
	if (!TestNotNull(TEXT("Sized wall spawned"), Sized)) return false;
	TestTrue(TEXT("Scaled by the multiplier"), Sized->GetActorScale3D().Equals(DefaultScale * FVector(2.0, 1.0, 3.0)));

	// Still stands on the floor when made taller (lifted by its new half-height, not the default one)
	FVector Origin;
	FVector Extent;
	Sized->GetActorBounds(false, Origin, Extent);
	TestEqual(TEXT("Bottom on the floor"), Origin.Z - Extent.Z, 0.0, 1.0);

	// Actor-class types (waypoints) keep their own size
	const int32 Waypoint = Layout->FindObjectType(TEXT("Waypoint"));
	AActor* Point = Layout->SpawnObject(Waypoint, FVector(500, 0, 0), 0.f, FVector(4.0));
	if (!TestNotNull(TEXT("Waypoint spawned"), Point)) return false;
	TestTrue(TEXT("Waypoint not resized"), Point->GetActorScale3D().Equals(Layout->GetObjectTypes()[Waypoint].Scale));
	TestTrue(TEXT("Only mesh types have a default size"), Layout->GetDefaultSize(Waypoint).IsZero() && !Layout->GetDefaultSize(Wall).IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutBlockSize, "CrowdCrush.Layout.BlockSize", CC_TEST_FLAGS)
bool FCrowdCrushLayoutBlockSize::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	auto Bottom = [](const AActor& Actor) {
		FVector Origin;
		FVector Extent;
		Actor.GetActorBounds(false, Origin, Extent);
		return Origin.Z - Extent.Z;
	};
	auto CheckResize = [&](const TCHAR* TypeName, const FVector& ScaleSign) {
		AStaticMeshActor* Block = Cast<AStaticMeshActor>(Layout->SpawnObject(Layout->FindObjectType(TypeName), FVector(0, 0, 0)));
		if (!TestNotNull(*FString::Printf(TEXT("%s spawned"), TypeName), Block)) return;
		Block->SetActorScale3D(Block->GetActorScale3D() * ScaleSign);
		const double BottomBefore = Bottom(*Block);

		// A new block starts at its type's size; resizing gives the size asked for and keeps the bottom where it was
		TestTrue(*FString::Printf(TEXT("%s: default size"), TypeName), ULayoutEditorSystem::GetBlockSize(*Block).Equals(Layout->GetDefaultSize(Layout->FindObjectType(TypeName))));
		ULayoutEditorSystem::SetBlockSize(*Block, FVector(3.0, 0.5, 2.5));
		TestTrue(*FString::Printf(TEXT("%s: new size"), TypeName), ULayoutEditorSystem::GetBlockSize(*Block).Equals(FVector(3.0, 0.5, 2.5)));
		TestEqual(*FString::Printf(TEXT("%s: bottom stays"), TypeName), Bottom(*Block), BottomBefore, 1.0);
		TestTrue(*FString::Printf(TEXT("%s: still mirrored"), TypeName), Block->GetActorScale3D().Z * ScaleSign.Z > 0.0);

		ULayoutEditorSystem::SetBlockSize(*Block, FVector(0.0));
		TestTrue(*FString::Printf(TEXT("%s: not smaller than the minimum"), TypeName), ULayoutEditorSystem::GetBlockSize(*Block).Equals(FVector(ULayoutEditorSystem::MinBlockSize)));
	};

	// Pivot in the middle (Wall), on top (Floor), and both upside down
	CheckResize(TEXT("Wall"), FVector(1.0));
	CheckResize(TEXT("Floor"), FVector(1.0));
	CheckResize(TEXT("Wall"), FVector(1.0, 1.0, -1.0));
	CheckResize(TEXT("Floor"), FVector(1.0, 1.0, -1.0));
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutLaneZones, "CrowdCrush.Layout.LaneZones", CC_TEST_FLAGS)
bool FCrowdCrushLayoutLaneZones::RunTest(const FString& Parameters) {
	// A Lane Zone placed from the layout editor stands on the floor (its lanes are at its bottom), makes its corridor and
	// can be clicked
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Zone subsystem"), Zones)) return false;

	ACrowdLaneZone* Placed = Cast<ACrowdLaneZone>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Lane Zone")), FVector(500, 0, 0), 0.f));
	if (!TestNotNull(TEXT("Lane zone placed"), Placed)) return false;
	// The box's bounds (the actor's would include its direction arrow)
	const FBoxSphereBounds Bounds{ Placed->GetRootComponent()->Bounds };
	TestEqual(TEXT("Box bottom on the floor"), Bounds.Origin.Z - Bounds.BoxExtent.Z, 0.0, 1.0);
	TestEqual(TEXT("Pivot height as placed (asked of the class default)"), GetDefault<ACrowdLaneZone>()->GetHalfHeight(), Placed->GetHalfHeight(), 0.1);

	TArray<FVector> Line;
	float Width = 0.f;
	Placed->GetCorridor(Line, Width);
	TestEqual(TEXT("10 m by 3 m"), FVector::Dist(Line[0], Line[1]), 1000.0, 1.0);
	TestEqual(TEXT("3 m wide"), double(Width), 300.0, 1.0);
	TestEqual(TEXT("Its line at the floor"), Line[0].Z, 0.0, 1.0);
	TestEqual(TEXT("Made a zone"), Zones->GetNumZones(), 1);

	// Loading a layout, undoing a delete and pasting spawn it from its own transform: the same size, not multiplied again by
	// its box's default scale (it grew 10 by 3 times on every load)
	const ACrowdLaneZone* Respawned = Cast<ACrowdLaneZone>(Layout->SpawnObjectAt(Layout->FindObjectType(TEXT("Lane Zone")), Placed->GetActorTransform()));
	if (TestNotNull(TEXT("Respawned from its transform"), Respawned)) {
		TestTrue(TEXT("Same scale"), Respawned->GetActorScale3D().Equals(Placed->GetActorScale3D(), 1e-4));
		TArray<FVector> RespawnedLine;
		float RespawnedWidth = 0.f;
		Respawned->GetCorridor(RespawnedLine, RespawnedWidth);
		TestEqual(TEXT("Same length"), FVector::Dist(RespawnedLine[0], RespawnedLine[1]), 1000.0, 1.0);
		TestEqual(TEXT("Same width"), double(RespawnedWidth), 300.0, 1.0);
		Layout->DeleteObject(const_cast<ACrowdLaneZone*>(Respawned));
	}

	// Clicks hit it while editing
	FHitResult Hit;
	TestTrue(TEXT("Click trace hits the zone"), TestWorld.World->LineTraceSingleByChannel(Hit, FVector(500, 0, 1000), FVector(500, 0, -100), ECC_Visibility)
		&& Hit.GetActor() == Placed);

	// Its settings: the zone subsystem takes the belt in cm/s
	TestTrue(TEXT("Flow mandatory by default"), Placed->GetSettings().bFlowMandatory);
	TestEqual(TEXT("No Max inside by default"), Placed->GetSettings().MaxAgentsInside, 0);
	Placed->SetMaxAgentsInside(1);
	TestEqual(TEXT("Max inside 1 (a gantry)"), Placed->GetSettings().MaxAgentsInside, 1);
	Placed->SetMaxAgentsInside(-3);
	TestEqual(TEXT("Below 0: no limit"), Placed->MaxAgentsInside, 0);
	Placed->SetSettings(ECrowdLaneFlow::Alternating, false, 0.75f, 15.f);
	const FCrowdZoneSettings Settings = Placed->GetSettings();
	TestTrue(TEXT("Alternating, not mandatory, 75 cm/s belt, 15 s hold"), Settings.Flow == ECrowdLaneFlow::Alternating && !Settings.bFlowMandatory
		&& FMath::IsNearlyEqual(Settings.BeltCmPerSecond, 75.f) && FMath::IsNearlyEqual(Settings.MaxHoldSeconds, 15.f));

	// Tilted onto an escalator's ramp: its line slopes with it, rising along its arrow
	Placed->SetActorRotation(FRotator(30., 0., 0.));
	Placed->GetCorridor(Line, Width);
	TestTrue(TEXT("Tilted 30 degrees: its line rises 5 m over 10 m"), FMath::IsNearlyEqual(Line[1].Z - Line[0].Z, 1000. * FMath::Sin(UE_PI / 6.), 1.));

	// Flipped as the layout editor does (about its own up axis): the same ramp, the other way
	const TArray<FVector> Before = Line;
	Placed->AddActorLocalRotation(FRotator(0., 180., 0.));
	Placed->GetCorridor(Line, Width);
	TestTrue(TEXT("Flipped on its ramp: its line reversed"), Line[0].Equals(Before[1], 1.) && Line[1].Equals(Before[0], 1.));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutGhostParts, "CrowdCrush.Layout.GhostParts", CC_TEST_FLAGS)
bool FCrowdCrushLayoutGhostParts::RunTest(const FString& Parameters) {
	// The placement ghost's parts of an actor type (taken in the thumbnails' preview world) cover what a click there places
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	FLayoutThumbnails Preview;
	const FVector Location(500, 200, 0);
	for (const TCHAR* TypeName : { TEXT("Escalator (2 lanes)"), TEXT("Gantry"), TEXT("Lane Zone") }) {
		const int32 TypeIndex = Layout->FindObjectType(TypeName);
		const TArray<FLayoutObjectPart> Parts = Preview.GetParts(Layout->GetObjectTypes()[TypeIndex], Layout->GetSpawnTransform(TypeIndex, Location, 0.f, FVector::OneVector));
		if (!TestFalse(FString::Printf(TEXT("%s shows parts"), TypeName), Parts.IsEmpty())) continue;
		FBox PartsBox(ForceInit);
		const FBox UnitCube(FVector(-FLayoutObjectPart::CubeSize / 2.0), FVector(FLayoutObjectPart::CubeSize / 2.0));
		for (const FLayoutObjectPart& Part : Parts) {
			PartsBox += (Part.Mesh ? Part.Mesh->GetBounds().GetBox() : UnitCube).TransformBy(Part.Transform);
		}

		// The same kinds of parts of the object placed there, in the game world
		const AActor* Placed = Layout->SpawnObject(TypeIndex, Location, 0.f);
		if (!TestNotNull(FString::Printf(TEXT("%s placed"), TypeName), Placed)) continue;
		FBox PlacedBox(ForceInit);
		Placed->ForEachComponent<UPrimitiveComponent>(false, [&PlacedBox](const UPrimitiveComponent* Primitive) {
			const UStaticMeshComponent* MeshComponent = Cast<UStaticMeshComponent>(Primitive);
			if (FLayoutThumbnails::IsShownInGame(*Primitive) && (Primitive->IsA<UBoxComponent>() || (MeshComponent && MeshComponent->GetStaticMesh()))) {
				PlacedBox += Primitive->Bounds.GetBox();
			}
		});
		TestTrue(FString::Printf(TEXT("%s's ghost is where and as big as it (ghost %s, placed %s)"), TypeName, *PartsBox.ToString(), *PlacedBox.ToString()),
			PlacedBox.IsValid && PartsBox.Min.Equals(PlacedBox.Min, 5.0) && PartsBox.Max.Equals(PlacedBox.Max, 5.0));
	}

	// A class that shows nothing has no parts (the ghost falls back to a cube)
	FLayoutObjectType Bare;
	Bare.ActorClass = AActor::StaticClass();
	TestTrue(TEXT("Nothing shown, no parts"), Preview.GetParts(Bare, FTransform::Identity).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutEscalator, "CrowdCrush.Layout.Escalator", CC_TEST_FLAGS)
bool FCrowdCrushLayoutEscalator::RunTest(const FString& Parameters) {
	// An Escalator placed from the layout editor: a ramp from its foot on the floor up its rise, with a one-way, two-lane
	// belted zone along it, that follows its size
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
	ULayoutClipboard* Clipboard = TestWorld.World->GetSubsystem<ULayoutClipboard>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Zone subsystem"), Zones) || !TestNotNull(TEXT("Clipboard"), Clipboard)) return false;
	ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Escalator (2 lanes)")), FVector(500, 0, 0), 0.f));
	if (!TestNotNull(TEXT("Escalator placed"), Escalator)) return false;
	TestTrue(TEXT("Its pivot is its foot, where it was placed"), Escalator->GetActorLocation().Equals(FVector(500, 0, 0), 1.));
	const FBoxSphereBounds Bounds{ Escalator->GetBox()->Bounds };
	TestEqual(TEXT("Its box on the floor"), Bounds.Origin.Z - Bounds.BoxExtent.Z, 0.0, 1.0);
	TestEqual(TEXT("Made a zone"), Zones->GetNumZones(), 1);

	// 8.5 m run, 4.5 m rise, 2 m wide: lanes from the foot to the top, between the side walls
	TArray<FVector> Line;
	float Width = 0.f;
	Escalator->GetCorridor(Line, Width);
	TestTrue(TEXT("From its foot..."), Line[0].Equals(FVector(500., 0., 0.), 1.));
	TestTrue(TEXT("... up to its top"), Line[1].Equals(FVector(1350., 0., 450.), 1.));
	TestEqual(TEXT("As wide as its walkway"), double(Width), 200., 1.);
	const FCrowdZoneSettings Settings = Escalator->GetSettings();
	TestTrue(TEXT("One-way, two lanes, a belt"), Settings.Flow == ECrowdLaneFlow::OneWay && Escalator->GetEffectiveLaneCount() == 2
		&& Settings.BeltCmPerSecond > 0.f);
	Escalator->SetSettings(ECrowdLaneFlow::Alternating, true, 0.5f, 10.f);
	TestTrue(TEXT("Its flow can't be changed"), Escalator->IsFlowFixed() && Escalator->Flow == ECrowdLaneFlow::OneWay);

	// The ramp is solid for agents and the navmesh: its top on the diagonal (the zone's box only takes clicks)
	const auto RampHeightAt = [&](double X) {
		FHitResult Hit;
		return TestWorld.World->LineTraceSingleByChannel(Hit, FVector(X, 0, 2000), FVector(X, 0, -100), ECC_WorldStatic) ? Hit.ImpactPoint.Z : -1.;
	};
	TestEqual(TEXT("Ramp halfway up in its middle"), RampHeightAt(925.), 225., 2.);
	FHitResult Click;
	TestTrue(TEXT("Clicks hit it"), TestWorld.World->LineTraceSingleByChannel(Click, FVector(925, 0, 2000), FVector(925, 0, -100), ECC_Visibility)
		&& Click.GetActor() == Escalator);
	// Landings to line it up with the floors: flat, level with its foot and its top, reaching a metre beyond each
	TestEqual(TEXT("Bottom landing level with its foot, behind it"), RampHeightAt(450.), 0., 2.);
	TestEqual(TEXT("Top landing level with its top, beyond it"), RampHeightAt(1400.), 450., 2.);
	// Its side walls stand just outside its walkway, left out of the navmesh (which ends the agent radius short of what's in
	// it: walls in it narrowed the walkway's navmesh below its lanes); a hidden edge NavEdgeGap out, on a hidden deck, is in
	// it, so it can't be stepped onto from the side, and the navmesh ends an agent radius inside the walls
	const auto HitAcross = [&](double Y, FHitResult& Hit) {
		return TestWorld.World->LineTraceSingleByChannel(Hit, FVector(925, Y, 2000), FVector(925, Y, -100), ECC_WorldStatic);
	};
	const double Thickness{ Escalator->SideThickness };
	const double EdgeGap{ UCrowdLaneSettings::Get().Layout.NavEdgeGap };
	FHitResult Hit;
	TestTrue(TEXT("The walkway's edge is ramp"), HitAcross(99., Hit) && FMath::IsNearlyEqual(Hit.ImpactPoint.Z, 225., 2.));
	TestTrue(TEXT("A side wall just outside it, not in the navmesh"), HitAcross(100. + Thickness * 0.5, Hit)
		&& Hit.ImpactPoint.Z > 225. + Escalator->SideHeight * 0.5 && Hit.GetComponent() && !Hit.GetComponent()->CanEverAffectNavigation());
	// The edge EdgeGap out from the walkway (its inner face), the deck between it and the wall
	const auto IsNavEdgeAt = [&](double Y) {
		FHitResult EdgeHit;
		return HitAcross(Y, EdgeHit) && EdgeHit.ImpactPoint.Z > 225. + Escalator->SideHeight * 0.5 && EdgeHit.GetComponent()
			&& EdgeHit.GetComponent()->CanEverAffectNavigation() && !EdgeHit.GetComponent()->IsVisible();
	};
	// Seen, the slab is only as wide as walkway and walls; the deck beyond, out to the edge, is the navmesh's only
	const double DeckY{ 100. + Thickness + 0.5 * (EdgeGap - Thickness) };
	TestFalse(TEXT("No slab beyond the walls"), HitAcross(DeckY, Hit));
	TestTrue(TEXT("... a deck there for the navmesh, hidden"), TestWorld.World->LineTraceSingleByChannel(Hit, FVector(925, DeckY, 2000), FVector(925, DeckY, -100), ECC_Pawn)
		&& FMath::IsNearlyEqual(Hit.ImpactPoint.Z, 225., 2.) && Hit.GetComponent() && !Hit.GetComponent()->IsVisible() && Hit.GetComponent()->CanEverAffectNavigation());
	TestTrue(TEXT("A hidden edge beyond, in the navmesh"), IsNavEdgeAt(100. + EdgeGap + Thickness * 0.5));
	TestFalse(TEXT("... clicks go through it"), TestWorld.World->LineTraceSingleByChannel(Hit, FVector(925, 100. + EdgeGap + Thickness * 0.5, 2000),
		FVector(925, 100. + EdgeGap + Thickness * 0.5, -100), ECC_Visibility));
	// Another escalator alongside, nearer than two edge gaps: the edge between them halfway, shared (each one's in the other's
	// reach would narrow its navmesh); back out once it's gone
	AActor* Neighbour = Layout->SpawnObject(Layout->FindObjectType(TEXT("Escalator (2 lanes)")), FVector(500, 232, 0), 0.f);
	if (TestNotNull(TEXT("Neighbour placed"), Neighbour)) {
		const double Halfway{ 100. + (232. - 200.) * 0.5 };
		TestTrue(TEXT("Edge halfway between the walkways"), IsNavEdgeAt(Halfway));
		TestFalse(TEXT("... none where it stood alone"), IsNavEdgeAt(100. + EdgeGap + Thickness * 0.5));
		TestTrue(TEXT("Neighbour deleted"), Layout->DeleteObject(Neighbour));
		TestTrue(TEXT("Edge back out"), IsNavEdgeAt(100. + EdgeGap + Thickness * 0.5));
	}

	// Scaled (the gizmo scales about the pivot, its foot): it grows from its foot without moving, the ramp and lanes follow
	Escalator->SetActorScale3D(FVector(10., 2.4, 5.));
	Escalator->Tick(0.f);
	TestTrue(TEXT("Not moved"), Escalator->GetActorLocation().Equals(FVector(500, 0, 0), 1.));
	Escalator->GetCorridor(Line, Width);
	TestTrue(TEXT("Its foot where it was"), Line[0].Equals(FVector(500., 0., 0.), 1.));
	TestTrue(TEXT("Its top 10 m on, 5 m up"), Line[1].Equals(FVector(1500., 0., 500.), 1.));
	TestEqual(TEXT("... as wide as it is now"), double(Width), 240., 1.);
	TestEqual(TEXT("The ramp followed: halfway up 2.5 m"), RampHeightAt(1000.), 250., 2.);
	// Mirrored (a negative scale): still a ramp with a wall each side and room for its lanes
	Escalator->SetActorScale3D(FVector(10., -2.4, 5.));
	Escalator->Tick(0.f);
	Escalator->GetCorridor(Line, Width);
	TestEqual(TEXT("Mirrored across: as wide"), double(Width), 240., 1.);
	TestEqual(TEXT("... the ramp still under its middle"), RampHeightAt(1000.), 250., 2.);
	Escalator->SetActorScale3D(FVector(10., 2.4, 5.));
	Escalator->Tick(0.f);
	// Narrowed past what two lanes need (each MinLaneWidth, WallClearance each side): put back to that, where it still gets two
	const FCrowdLaneLayoutTuning& LaneLayout = UCrowdLaneSettings::Get().Layout;
	TestEqual(TEXT("Two lanes' width"), double(Escalator->GetMinWidth()), 2. * LaneLayout.MinLaneWidth + 2. * LaneLayout.WallClearance, 2.);
	Escalator->SetActorScale3D(FVector(10., 1., 5.));
	Escalator->Tick(0.f);
	TestEqual(TEXT("Narrowed to 1 m: back to that"), Escalator->GetActorScale3D().Y * 100., double(Escalator->GetMinWidth()), 0.5);
	TestEqual(TEXT("... with its two lanes"), Escalator->GetEffectiveLaneCount(), 2);
	Escalator->SetActorScale3D(FVector(10., 2.4, 5.));
	Escalator->Tick(0.f);

	// The one-lane preset: the same escalator, one lane, narrower
	const ACrowdEscalator* Single = Cast<ACrowdEscalator>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Escalator (1 lane)")), FVector(500, 3000, 0), 0.f));
	if (TestNotNull(TEXT("One-lane escalator placed"), Single)) {
		TestTrue(TEXT("One lane, at least as wide as that needs, narrower than two lanes need"), Single->LaneCount == 1
			&& Single->GetEffectiveLaneCount() == 1 && Single->GetActorScale3D().Y * 100. >= Single->GetMinWidth() - 1.
			&& Single->GetMinWidth() < Escalator->GetMinWidth());
	}

	// Running down: its lanes are rebuilt from the top (nothing about its transform or settings changed)
	Escalator->SetRunsDown(true);
	Escalator->GetCorridor(Line, Width);
	TestTrue(TEXT("Down: from the top"), Line[0].Z > Line[1].Z);
	Escalator->Tick(ACrowdLaneZone::SettleTime + 0.1f);
	Zones->ApplyChanges();
	const FZoneGraphStorage* Storage = Zones->GetStorage(Escalator->GetZoneId());
	if (TestTrue(TEXT("Rebuilt with lanes"), Storage && Storage->Lanes.Num() == 2)) {
		const FZoneLaneData& Lane = Storage->Lanes[0];
		TestTrue(TEXT("... going down"), Storage->LanePoints[Lane.PointsBegin].Z > Storage->LanePoints[Lane.PointsEnd - 1].Z);
	}

	// Undone (the undo photo) and copied with its direction, size and lanes
	FLayoutObjectState Photo;
	Photo.Refresh(*Escalator);
	Escalator->SetRunsDown(false);
	Photo.ApplyTo(*Escalator);
	TestTrue(TEXT("Undo brings Down back"), Escalator->bRunsDown);
	TestEqual(TEXT("Copies it"), Clipboard->Copy({ Escalator }), 1);
	const TArray<AActor*> Pasted = Clipboard->Paste();
	const ACrowdEscalator* Copy = Pasted.Num() == 1 ? Cast<ACrowdEscalator>(Pasted[0]) : nullptr;
	if (TestNotNull(TEXT("Escalator pasted"), Copy)) {
		TestTrue(TEXT("Runs down, same size, two lanes"), Copy->bRunsDown && Copy->GetActorScale3D().Equals(Escalator->GetActorScale3D(), 1e-4)
			&& Copy->LaneCount == 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutObjectNavmesh, "CrowdCrush.Layout.ObjectNavmesh", CC_TEST_FLAGS)
bool FCrowdCrushLayoutObjectNavmesh::RunTest(const FString& Parameters) {
	// The real runtime navmesh (URuntimeNavigationSubsystem) round a gantry, one turned 45 degrees (another line-up with the
	// navmesh's cells) and a one-lane escalator, their narrowest: each keeps a strip of navmesh down its middle (its walls
	// and cabinets left out of the navmesh, its hidden nav edges at least MinNavPassage apart), none reaching its walls.
	// A test world has no navigation system of its own: one as a game's
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode);
	});
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout editor"), Layout)) return false;
	AActor* Floor = Layout->SpawnObject(Layout->FindObjectType(TEXT("Floor")), FVector(0, 0, 0), 0.f);
	if (!TestNotNull(TEXT("Floor placed"), Floor)) return false;
	FVector FloorOrigin, FloorExtent;
	Floor->GetActorBounds(true, FloorOrigin, FloorExtent);
	const double Top{ FloorOrigin.Z + FloorExtent.Z };
	// Four 1 m gantries, each a little further across the navmesh's 19 cm cells (their cell boundaries are multiples of 19 cm
	// from the world origin: -190 is one, the worst line-up, where edges only NavEdgeGap out left no navmesh), one turned 45
	// degrees, and the one-lane escalator
	TArray<ACrowdGantry*> Gantries;
	for (int32 i{}; i < 4; ++i) {
		Gantries.Add(Cast<ACrowdGantry>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Gantry")), FVector(-375. + 250. * i, -190. + 5. * i, Top), 0.f)));
	}
	Gantries.Add(Cast<ACrowdGantry>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Gantry")), FVector(-350, 40, Top), 45.f)));
	ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Escalator (1 lane)")), FVector(-150, 250, Top), 0.f));
	if (!TestFalse(TEXT("Gantries placed"), Gantries.Contains(nullptr)) || !TestNotNull(TEXT("Escalator placed"), Escalator)) return false;
	// Narrowest: the 1 m gantry, the 1-lane escalator at its minimum width
	Escalator->SetActorScale3D(FVector(8.5, Escalator->GetMinWidth() / 100., 4.5));
	Escalator->Tick(0.f);

	// Ticked until the navmesh has been made and built (it follows the layout every 0.5 s, on worker threads: at least 2 s of
	// ticks, then until no build is in progress)
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!TestNotNull(TEXT("Navigation system"), NavSys)) return false;
	const ANavigationData* NavData = nullptr;
	for (int32 Frame{}; Frame < 3000; ++Frame) {
		World->Tick(LEVELTICK_All, 0.05f);
		NavData = NavSys->GetDefaultNavDataInstance();
		if (Frame > 40 && NavData && !NavSys->IsNavigationBuildInProgress()) break;
		FPlatformProcess::Sleep(0.005f);
	}
	if (!TestTrue(TEXT("Navmesh built"), NavData && !NavSys->IsNavigationBuildInProgress())) return false;

	const auto OnNavmesh = [&](const FVector& Point) {
		FNavLocation Found;
		return NavData->ProjectPoint(Point, Found, FVector(5., 5., 60.));
	};
	// Down each passage's middle, at its paddles and near its ends; not at the cabinets
	for (const ACrowdGantry* Each : Gantries) {
		const FVector Middle{ Each->GetActorLocation() };
		const FVector Along{ Each->GetActorForwardVector() };
		const FVector Across{ Each->GetActorRightVector() };
		TestTrue(FString::Printf(TEXT("%s: navmesh down the middle of its passage"), *Each->GetName()),
			OnNavmesh(Middle) && OnNavmesh(Middle + Along * 50.) && OnNavmesh(Middle - Along * 50.));
		const double Cabinet{ 50. + Each->CabinetWidth * 0.25 };
		TestFalse(FString::Printf(TEXT("%s: none at its cabinets"), *Each->GetName()), OnNavmesh(Middle + Across * Cabinet) || OnNavmesh(Middle - Across * Cabinet));
	}
	// Up the escalator's middle; never at its walls
	TArray<FVector> Line;
	float Width = 0.f;
	Escalator->GetCorridor(Line, Width);
	if (TestEqual(TEXT("Escalator corridor"), Line.Num(), 2)) {
		const FVector Across{ Escalator->GetActorRightVector() };
		bool bMiddle{ true }, bWalls{ false };
		for (const double Share : { 0.25, 0.5, 0.75 }) {
			const FVector Point{ FMath::Lerp(Line[0], Line[1], Share) };
			bMiddle &= OnNavmesh(Point);
			// In its walls (just outside the walkway): the navmesh comes near them (Recast's cells and outline simplification
			// move its edge by 20 cm or so), never into them
			bWalls |= OnNavmesh(Point + Across * (Width * 0.5 + 5.)) || OnNavmesh(Point - Across * (Width * 0.5 + 5.));
		}
		TestTrue(TEXT("One-lane escalator at its narrowest: navmesh up its middle"), bMiddle);
		TestFalse(TEXT("... none in its walls"), bWalls);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutGantry, "CrowdCrush.Layout.Gantry", CC_TEST_FLAGS)
bool FCrowdCrushLayoutGantry::RunTest(const FString& Parameters) {
	// A fare gantry: a one-lane zone taking one agent at a time between two cabinets, letting the next in at its paddles
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Layout editor"), Layout) || !TestNotNull(TEXT("Zones"), Zones)) return false;
	ACrowdGantry* Gantry = Cast<ACrowdGantry>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Gantry")), FVector(0, 0, 0), 0.f));
	if (!TestNotNull(TEXT("Gantry placed"), Gantry)) return false;
	const FCrowdZoneSettings Settings = Gantry->GetSettings();
	TestTrue(TEXT("One way, one lane, one at a time"), Settings.Flow == ECrowdLaneFlow::OneWay && Settings.LaneCount == 1 && Settings.MaxAgentsInside == 1);
	TestEqual(TEXT("The next one let in at its paddles"), double(Settings.PassDepth), double(Gantry->PaddleDepth), 1e-3);
	TArray<FVector> Line;
	float Width = 0.f;
	Gantry->GetCorridor(Line, Width);
	if (!TestEqual(TEXT("A corridor"), Line.Num(), 2)) return false;
	TestEqual(TEXT("A 1 m passage"), double(Width), 100., 1.);
	TestEqual(TEXT("Made a zone"), Zones->GetNumZones(), 1);

	// The cabinets just outside the passage, seen, not in the navmesh; a hidden nav edge NavEdgeGap out, inside each
	const double Floor{ Line[0].Z };
	const auto HitAt = [&](double Y, ECollisionChannel Channel, FHitResult& Hit) {
		return TestWorld.World->LineTraceSingleByChannel(Hit, FVector(0, Y, Floor + 500.), FVector(0, Y, Floor - 50.), Channel);
	};
	FHitResult Hit;
	TestFalse(TEXT("The passage clear"), HitAt(0., ECC_WorldStatic, Hit));
	TestTrue(TEXT("A cabinet just beside it, its height, not in the navmesh"), HitAt(50. + Gantry->CabinetWidth * 0.5, ECC_Visibility, Hit)
		&& FMath::IsNearlyEqual(Hit.ImpactPoint.Z, Floor + Gantry->CabinetHeight, 1.) && Hit.GetComponent() && !Hit.GetComponent()->CanEverAffectNavigation());
	// Inside the edge (5 cm thick, from NavEdgeGapFor the 1 m passage out: further than NavEdgeGap, so it keeps a navmesh strip)
	const double EdgeGap{ UCrowdLaneSettings::Get().Layout.NavEdgeGapFor(100.) };
	TestTrue(TEXT("A narrow passage's edges at least MinNavPassage apart"), 100. + 2. * EdgeGap >= UCrowdLaneSettings::Get().Layout.MinNavPassage - 1e-3);
	const double EdgeY{ 50. + EdgeGap + 2. };
	// (Inside its cabinet, so no trace reaches it first: found among its parts)
	TArray<UStaticMeshComponent*> Parts;
	Gantry->GetComponents(Parts);
	TestTrue(TEXT("A hidden nav edge inside it"), Parts.ContainsByPredicate([&](const UStaticMeshComponent* Part) {
		return Part->CanEverAffectNavigation() && !Part->IsVisible() && Part->Bounds.GetBox().IsInsideOrOn(FVector(0, -EdgeY, Floor + 50.));
	}));

	// Scaled wider: the cabinets follow
	Gantry->SetActorScale3D(FVector(1.5, 1.2, 0.2));
	Gantry->Tick(0.f);
	TestTrue(TEXT("Wider: the cabinet moved out"), !HitAt(55., ECC_WorldStatic, Hit) && HitAt(60. + Gantry->CabinetWidth * 0.5, ECC_WorldStatic, Hit));

	// The accessible preset: wider, either way (alternating), still one at a time
	const ACrowdGantry* Accessible = Cast<ACrowdGantry>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Gantry (accessible)")), FVector(0, 1000, 0), 0.f));
	if (TestNotNull(TEXT("Accessible gantry placed"), Accessible)) {
		Accessible->GetCorridor(Line, Width);
		TestTrue(TEXT("1.5 m wide, alternating, one at a time"), FMath::IsNearlyEqual(Width, 150.f, 1.f) && Accessible->GetSettings().Flow == ECrowdLaneFlow::Alternating
			&& Accessible->GetSettings().MaxAgentsInside == 1);
	}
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
	TestEqual(TEXT("Trailing dots dropped (Windows would)"), FLayoutSaveLoad::CleanLayoutName(TEXT("station.")), FString(TEXT("station")));
	TestEqual(TEXT("Device names get a suffix"), FLayoutSaveLoad::CleanLayoutName(TEXT("CON")), FString(TEXT("CON layout")));
	TestFalse(TEXT("Layout directory is set"), FLayoutSaveLoad::GetLayoutDirectory().IsEmpty());
	TestTrue(TEXT("Layout directory name"), FLayoutSaveLoad::GetLayoutDirectory().EndsWith(TEXT("Layouts")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutFileFormat, "CrowdCrush.Layout.SaveLoad.FileFormat", CC_TEST_FLAGS)
bool FCrowdCrushLayoutFileFormat::RunTest(const FString& Parameters) {
	// Bump this test together with FLayoutSaveFile::Version
	TestEqual(TEXT("Current file version"), FLayoutSaveFile().Version, 19);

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

// A lift's floors, their spacing and its speed are kept by everything that keeps an object: the object's state (undo, copy), a replay file
// and the layout file
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutLift, "CrowdCrush.Layout.Lift", CC_TEST_FLAGS)
bool FCrowdCrushLayoutLift::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	const int32 LiftType = Layout->FindObjectType(TEXT("Lift"));
	if (!TestTrue(TEXT("There is a Lift type"), LiftType != INDEX_NONE)) return false;
	const FTransform Placed(FRotator(0, 90, 0), FVector(500, -200, 20), FVector(3, 2, 1));
	ACrowdLift* Lift = Cast<ACrowdLift>(Layout->SpawnObjectAt(LiftType, Placed));
	if (!TestNotNull(TEXT("A lift placed"), Lift)) return false;
	TestEqual(TEXT("It starts with two floors"), Lift->StopCount, 2);
	Lift->SetStops(4, 5.f);
	Lift->SetSpeed(2.f);
	Lift->SetStops(99, 4.5f);
	TestEqual(TEXT("Floors are clamped"), Lift->StopCount, ACrowdLift::MaxStops);
	Lift->SetStops(4, 5.f);

	// The object's state: read from it, put on another lift, equal
	FLayoutObjectState State;
	TestTrue(TEXT("Reading it changes the state"), State.Refresh(*Lift));
	TestTrue(TEXT("... floors, spacing and speed"), State.LiftStops == 4 && FMath::IsNearlyEqual(State.LiftSpacing, 5.f) && FMath::IsNearlyEqual(State.LiftSpeed, 2.f));
	TestFalse(TEXT("Reading again changes nothing"), State.Refresh(*Lift));
	// A door at the back of the third floor
	Lift->SetRearDoor(2, true);
	TestTrue(TEXT("A door at the back is a change the state sees"), State.Refresh(*Lift) && State.LiftRearDoors == 4);
	ACrowdLift* Other = Cast<ACrowdLift>(Layout->SpawnObjectAt(LiftType, FTransform(FVector(3000, 0, 20))));
	if (!TestNotNull(TEXT("A second lift"), Other)) return false;
	State.ApplyTo(*Other);
	TestTrue(TEXT("Put on another lift: it has them"), Other->StopCount == 4 && FMath::IsNearlyEqual(Other->StopSpacingMetres, 5.f) && FMath::IsNearlyEqual(Other->SpeedMetresPerSecond, 2.f) && Other->HasRearDoor(2) && !Other->HasRearDoor(0));
	FLayoutObjectState Different = State;
	Different.LiftSpeed = 1.f;
	TestFalse(TEXT("A different speed is a different state (undo sees the change)"), Different == State);

	// A replay file: the current format keeps them, version 6 had none (they read as the defaults)
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		State.Serialize(Writer, FLayoutReplayTrack::Version);
		FLayoutObjectState Read;
		FMemoryReader Reader(Bytes);
		Read.Serialize(Reader, FLayoutReplayTrack::Version);
		TestFalse(TEXT("Read without error"), Reader.IsError());
		TestTrue(TEXT("The current replay format keeps a lift's settings"), Read.LiftStops == 4 && FMath::IsNearlyEqual(Read.LiftSpacing, 5.f) && FMath::IsNearlyEqual(Read.LiftSpeed, 2.f) && Read.LiftRearDoors == 4);

		TArray<uint8> OldBytes;
		FMemoryWriter OldWriter(OldBytes);
		State.Serialize(OldWriter, 6);
		FLayoutObjectState OldRead;
		FMemoryReader OldReader(OldBytes);
		OldRead.Serialize(OldReader, 6);
		TestFalse(TEXT("A version 6 file reads without error"), OldReader.IsError());
		TestTrue(TEXT("... with the defaults for a lift"), OldRead.LiftStops == 2 && FMath::IsNearlyEqual(OldRead.LiftSpacing, 4.5f) && FMath::IsNearlyEqual(OldRead.LiftSpeed, 1.5f) && OldRead.LiftRearDoors == 0);
	}

	// The layout file
	const FString Name = TEXT("CrowdCrushTest_Lift");
	FString Message;
	if (!TestTrue(TEXT("Save"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;
	Layout->DeleteAllObjects();
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, Name, Message))) return false;
	ACrowdLift* Loaded = nullptr;
	int32 Lifts{};
	for (const FLayoutObject& Object : Layout->GetObjects()) {
		if (ACrowdLift* Found = Cast<ACrowdLift>(Object.Actor)) {
			++Lifts;
			if (Found->GetActorLocation().Equals(Placed.GetLocation(), 0.5)) Loaded = Found;
		}
	}
	TestEqual(TEXT("Both lifts come back"), Lifts, 2);
	if (!TestNotNull(TEXT("The first lift is back where it was"), Loaded)) return false;
	TestTrue(TEXT("... with its floors, spacing and speed"), Loaded->StopCount == 4 && FMath::IsNearlyEqual(Loaded->StopSpacingMetres, 5.f) && FMath::IsNearlyEqual(Loaded->SpeedMetresPerSecond, 2.f));
	TestTrue(TEXT("... and which floors open at the back"), Loaded->HasRearDoor(2) && !Loaded->HasRearDoor(1));
	TestTrue(TEXT("... and its size and way round"), Loaded->GetActorScale3D().Equals(Placed.GetScale3D(), 0.01) && Loaded->GetActorRotation().Equals(Placed.Rotator(), 0.1));
	TestEqual(TEXT("... so it holds what it did: 3 m by 2 m at 3 a square metre"), Loaded->GetCapacity(), 18);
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

	// Version 4 files without gates predate throughput gates: the current ones are kept. Version 5 files replace them.
	// (Two branches both used 4 and 5, see FLayoutSaveLoad::Load: a version 4 file with a gate in it has gates.)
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

	// A version 4 file with a gate in it (the ui branch's version 4) replaces the gates
	Files.Write(TEXT("CrowdCrushTest_V4Gate"), CrowdCrushTests::LayoutJson(4, CrowdCrushTests::ObjectJson(TEXT("Throughput Gate"), 300, 0, 125)));
	TestTrue(TEXT("Load v4 with a gate"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_V4Gate"), Message));
	TestEqual(TEXT("v4 with a gate has just that gate"), Layout->GetObjectCountOfType(Gate), 1);

	// Files before version 7 (whose spawners were the old ACrowdSpawner) keep the current spawners; version 7 files replace them
	const int32 Spawner = Layout->FindObjectType(TEXT("Spawner"));
	Files.Write(TEXT("CrowdCrushTest_V6"), CrowdCrushTests::LayoutJson(6, WallOnly));
	Files.Write(TEXT("CrowdCrushTest_V7"), CrowdCrushTests::LayoutJson(7, WallOnly));
	if (!TestNotNull(TEXT("Spawner spawned"), Layout->SpawnObject(Spawner, FVector::ZeroVector))) return false;
	TestTrue(TEXT("Load v6"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_V6"), Message));
	TestEqual(TEXT("v6 keeps the spawner"), Layout->GetObjectCountOfType(Spawner), 1);
	TestTrue(TEXT("Load v7"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_V7"), Message));
	TestEqual(TEXT("v7 replaces the spawners"), Layout->GetObjectCountOfType(Spawner), 0);

	// An old ACrowdSpawner saved in a version 6 file is skipped, not loaded as a spawner without steps
	Files.Write(TEXT("CrowdCrushTest_OldSpawner"), CrowdCrushTests::LayoutJson(6, CrowdCrushTests::ObjectJson(TEXT("Crowd Spawner"), 0, 0, 0)));
	TestTrue(TEXT("Load old spawner"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_OldSpawner"), Message));
	TestEqual(TEXT("Old spawner not loaded"), Layout->GetObjectCountOfType(Spawner), 0);
	TestTrue(TEXT("Message reports the skip"), Message.Contains(TEXT("skipped")));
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

	// Still no cache copy, saved to another file (a station's first user copy after loading the team's): the
	// model is copied from the file it was loaded from
	const FString OtherFile = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("CrowdCrushTest_OtherFile/Layout.json"));
	ON_SCOPE_EXIT { FileManager.DeleteDirectory(*FPaths::GetPath(OtherFile), false, true); };
	const bool bSavedElsewhere = FLayoutSaveLoad::SaveToFile(*Layout, OtherFile, Message, FLayoutSaveLoad::GetLayoutFilePath(Name));
	TestTrue(TEXT("Save to another file: ") + Message, bSavedElsewhere);
	TestTrue(TEXT("Model copied from the loaded file's copy"), FPaths::FileExists(FLayoutSaveLoad::GetModelDirectoryForFile(OtherFile) / SaveFile.Models[0].File));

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
// Undo / redo (ULayoutUndoRedoSystem)
// ---------------------------------------------------------------------------------------------------------------------

namespace CrowdCrushTests {
	using FSelection = TArray<TWeakObjectPtr<AActor>>;

	/** Frames with nothing being edited, as many as it takes the undo system to record a finished change. */
	void SettleUndo(ULayoutUndoRedoSystem& UndoRedoSystem, const FSelection& Selection = FSelection()) {
		for (int32 Frame = 0; Frame <= ULayoutUndoRedoSystem::SettleFrames; ++Frame) {
			UndoRedoSystem.Update(Selection, false);
		}
	}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushUndoPlaceAndDrag, "CrowdCrush.Layout.Undo.PlaceAndDrag", CC_TEST_FLAGS)
bool FCrowdCrushUndoPlaceAndDrag::RunTest(const FString& Parameters) {
	using CrowdCrushTests::FSelection;
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)) return false;
	const int32 Wall = Layout->FindObjectType(TEXT("Wall"));

	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestFalse(TEXT("Nothing to undo at the start"), UndoRedoSystem->CanUndo());
	TestFalse(TEXT("Undo with nothing to undo"), UndoRedoSystem->Undo().bApplied);

	AActor* Placed = Layout->SpawnObject(Wall, FVector::ZeroVector);
	if (!TestNotNull(TEXT("Wall placed"), Placed)) return false;
	UndoRedoSystem->RecordPlaced(Placed);
	const FVector PlacedAt = Placed->GetActorLocation();
	const FSelection PlacedSelected = { Placed };
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, PlacedSelected);
	TestEqual(TEXT("Placing is a step"), UndoRedoSystem->GetUndoStepCount(), 1);

	// A drag of the selected wall: nothing is recorded while it lasts, then the whole drag is one step
	for (int32 Frame = 1; Frame <= 10; ++Frame) {
		Placed->SetActorLocation(PlacedAt + FVector(50.0 * Frame, 0.0, 0.0));
		UndoRedoSystem->Update(PlacedSelected, true);
	}
	TestEqual(TEXT("Not recorded mid-drag"), UndoRedoSystem->GetUndoStepCount(), 1);
	const FVector MovedTo = Placed->GetActorLocation();
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, PlacedSelected);
	TestEqual(TEXT("The drag is a step"), UndoRedoSystem->GetUndoStepCount(), 2);

	// Undo the move, then the placing
	const FLayoutUndoResult UndoneMove = UndoRedoSystem->Undo();
	TestTrue(TEXT("Undo move"), UndoneMove.bApplied);
	TestTrue(TEXT("Back where it was placed"), Placed->GetActorLocation().Equals(PlacedAt, 0.1));
	TestTrue(TEXT("Reports the moved wall"), UndoneMove.Changed.Num() == 1 && UndoneMove.Changed[0] == Placed);
	TestTrue(TEXT("Undo place"), UndoRedoSystem->Undo().bApplied);
	TestEqual(TEXT("Wall gone"), Layout->GetPlacedObjectCount(), 0);
	TestFalse(TEXT("Nothing left to undo"), UndoRedoSystem->CanUndo());

	// Redo both: the wall comes back as a new actor, and the move finds it
	TestTrue(TEXT("Redo place"), UndoRedoSystem->Redo().bApplied);
	AActor* Again = CrowdCrushTests::FindOnlyObjectOfType(*Layout, Wall);
	if (!TestNotNull(TEXT("Wall back"), Again)) return false;
	TestTrue(TEXT("At the place it was placed"), Again->GetActorLocation().Equals(PlacedAt, 0.1));
	TestTrue(TEXT("Redo move"), UndoRedoSystem->Redo().bApplied);
	TestTrue(TEXT("Moved again"), Again->GetActorLocation().Equals(MovedTo, 0.1));
	TestFalse(TEXT("Nothing left to redo"), UndoRedoSystem->CanRedo());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushUndoDelete, "CrowdCrush.Layout.Undo.DeleteAndDeleteAll", CC_TEST_FLAGS)
bool FCrowdCrushUndoDelete::RunTest(const FString& Parameters) {
	using CrowdCrushTests::FSelection;
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)) return false;
	const int32 Wall = Layout->FindObjectType(TEXT("Wall"));

	// A resized wall, deleted: undo brings it back where it was, with its size
	AStaticMeshActor* Placed = Cast<AStaticMeshActor>(Layout->SpawnObject(Wall, FVector(0, 500, 0)));
	if (!TestNotNull(TEXT("Wall placed"), Placed)) return false;
	UndoRedoSystem->RecordPlaced(Placed);
	const FSelection PlacedSelected = { Placed };
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, PlacedSelected);
	ULayoutEditorSystem::SetBlockSize(*Placed, FVector(6.0, 0.3, 2.0));
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, PlacedSelected);
	TestEqual(TEXT("Resizing is a step"), UndoRedoSystem->GetUndoStepCount(), 2);
	const FVector DeletedAt = Placed->GetActorLocation();
	UndoRedoSystem->RecordDeleting(TArray<AActor*>{ Placed });
	Layout->DeleteObject(Placed);
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestEqual(TEXT("Deleting is a step"), UndoRedoSystem->GetUndoStepCount(), 3);
	TestTrue(TEXT("Undo delete"), UndoRedoSystem->Undo().bApplied);
	AStaticMeshActor* Restored = Cast<AStaticMeshActor>(CrowdCrushTests::FindOnlyObjectOfType(*Layout, Wall));
	if (!TestNotNull(TEXT("Deleted wall back"), Restored)) return false;
	TestTrue(TEXT("At its last place"), Restored->GetActorLocation().Equals(DeletedAt, 0.1));
	TestTrue(TEXT("With its size"), ULayoutEditorSystem::GetBlockSize(*Restored).Equals(FVector(6.0, 0.3, 2.0), 0.001));

	// Delete all (what the Delete all button records) is one step, and undo brings every object back
	UndoRedoSystem->RecordPlaced(Layout->SpawnObject(Wall, FVector(0, 2000, 0)));
	const int32 StepsBeforeDeleteAll = UndoRedoSystem->GetUndoStepCount();
	UndoRedoSystem->RecordDeleting(Layout->GetPlacedActors());
	Layout->DeleteAllObjects();
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestEqual(TEXT("Delete all is one step"), UndoRedoSystem->GetUndoStepCount(), StepsBeforeDeleteAll + 1);
	const FLayoutUndoResult UndoneDeleteAll = UndoRedoSystem->Undo();
	TestTrue(TEXT("Undo delete all"), UndoneDeleteAll.bApplied);
	TestEqual(TEXT("Both back"), Layout->GetPlacedObjectCount(), 2);
	TestEqual(TEXT("Both reported"), UndoneDeleteAll.Changed.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushUndoUnsettledChange, "CrowdCrush.Layout.Undo.UnsettledChange", CC_TEST_FLAGS)
bool FCrowdCrushUndoUnsettledChange::RunTest(const FString& Parameters) {
	using CrowdCrushTests::FSelection;
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)) return false;

	AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector::ZeroVector);
	if (!TestNotNull(TEXT("Wall placed"), Wall)) return false;
	const FVector PlacedAt = Wall->GetActorLocation();
	const FSelection Selected = { Wall };
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, Selected);
	Wall->SetActorLocation(PlacedAt + FVector(300, 0, 0));
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, Selected);
	TestTrue(TEXT("Undo the move"), UndoRedoSystem->Undo().bApplied);
	TestTrue(TEXT("Something to redo"), UndoRedoSystem->CanRedo());

	// Moved again, but not settled yet: it's what Undo takes back, and it replaces what could be redone
	const FVector UnsettledAt = PlacedAt + FVector(0, 900, 0);
	Wall->SetActorLocation(UnsettledAt);
	UndoRedoSystem->Update(Selected, false);
	TestFalse(TEXT("A change about to be recorded replaces what could be redone"), UndoRedoSystem->CanRedo());
	TestTrue(TEXT("Undo the unsettled change"), UndoRedoSystem->Undo().bApplied);
	TestTrue(TEXT("Moved back"), Wall->GetActorLocation().Equals(PlacedAt, 0.1));
	TestEqual(TEXT("Only that move can be redone now"), UndoRedoSystem->GetRedoStepCount(), 1);
	TestTrue(TEXT("Redo it"), UndoRedoSystem->Redo().bApplied);
	TestTrue(TEXT("Moved again"), Wall->GetActorLocation().Equals(UnsettledAt, 0.1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushUndoWatchesSelection, "CrowdCrush.Layout.Undo.WatchesOnlySelection", CC_TEST_FLAGS)
bool FCrowdCrushUndoWatchesSelection::RunTest(const FString& Parameters) {
	using CrowdCrushTests::FSelection;
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)) return false;
	const int32 Wall = Layout->FindObjectType(TEXT("Wall"));
	AActor* A = Layout->SpawnObject(Wall, FVector::ZeroVector);
	AActor* B = Layout->SpawnObject(Wall, FVector(0, 1000, 0));
	if (!TestNotNull(TEXT("Walls placed"), A) || !TestNotNull(TEXT("Walls placed"), B)) return false;
	const FVector AAt = A->GetActorLocation();
	const FSelection ASelected = { A };
	const FSelection BSelected = { B };
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, ASelected);
	TestEqual(TEXT("Placing without RecordPlaced isn't a step"), UndoRedoSystem->GetUndoStepCount(), 0);

	// Only the selection is compared: the user can't move anything else
	B->SetActorLocation(B->GetActorLocation() + FVector(300, 0, 0));
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, ASelected);
	TestEqual(TEXT("An unselected object isn't watched"), UndoRedoSystem->GetUndoStepCount(), 0);

	// Selecting something else records what the old selection changed, even before it has settled
	A->SetActorLocation(AAt + FVector(300, 0, 0));
	UndoRedoSystem->Update(ASelected, false);
	UndoRedoSystem->Update(BSelected, true);	// The click that selects B
	TestEqual(TEXT("Recorded when the selection changes"), UndoRedoSystem->GetUndoStepCount(), 1);
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, BSelected);
	TestEqual(TEXT("Newly selected object isn't a change"), UndoRedoSystem->GetUndoStepCount(), 1);
	TestTrue(TEXT("Undo"), UndoRedoSystem->Undo().bApplied);
	TestTrue(TEXT("A back"), A->GetActorLocation().Equals(AAt, 0.1));

	// Moved and moved back before it settled: nothing to record
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, ASelected);
	A->SetActorLocation(AAt + FVector(0, 500, 0));
	UndoRedoSystem->Update(ASelected, false);
	A->SetActorLocation(AAt);
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, ASelected);
	TestEqual(TEXT("Moved back isn't a step"), UndoRedoSystem->GetUndoStepCount(), 0);
	TestTrue(TEXT("Redo kept"), UndoRedoSystem->CanRedo());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushUndoLevelObjects, "CrowdCrush.Layout.Undo.LevelObjects", CC_TEST_FLAGS)
bool FCrowdCrushUndoLevelObjects::RunTest(const FString& Parameters) {
	using CrowdCrushTests::FSelection;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Cube mesh"), Cube)) return false;
	// A floor the "level" already contains when play begins: adopted as a Level object
	CrowdCrushTests::FTestWorld TestWorld([Cube](UWorld& World) {
		AStaticMeshActor* Floor = World.SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator);
		Floor->SetMobility(EComponentMobility::Movable);
		Floor->GetStaticMeshComponent()->SetStaticMesh(Cube);
	});
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)) return false;
	AActor* Floor = Layout->GetObjects().IsEmpty() ? nullptr : Layout->GetObjects()[0].Actor.Get();
	if (!TestTrue(TEXT("Floor adopted as a Level object"), Floor && Layout->IsLevelObject(Floor))) return false;

	// Moving a level object can be undone
	const FVector FloorAt = Floor->GetActorLocation();
	const FSelection Selected = { Floor };
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, Selected);
	Floor->SetActorLocation(FloorAt + FVector(200, 0, 0));
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, Selected);
	TestEqual(TEXT("The move is a step"), UndoRedoSystem->GetUndoStepCount(), 1);

	// Deleting it isn't a step (it can't be made again), and the move step can't be undone any more: Ctrl+Z drops it
	// rather than doing nothing
	UndoRedoSystem->RecordDeleting(TArray<AActor*>{ Floor });
	Layout->DeleteObject(Floor);
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestEqual(TEXT("Deleting a level object isn't a step"), UndoRedoSystem->GetUndoStepCount(), 1);
	TestFalse(TEXT("Nothing that can be undone"), UndoRedoSystem->Undo().bApplied);
	TestFalse(TEXT("The step was dropped"), UndoRedoSystem->CanUndo());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushUndoSpawnerAndWaypoint, "CrowdCrush.Layout.Undo.SpawnerAndWaypoint", CC_TEST_FLAGS)
bool FCrowdCrushUndoSpawnerAndWaypoint::RunTest(const FString& Parameters) {
	using CrowdCrushTests::FSelection;
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	UWaypointHandlerSubsystem* Waypoints = TestWorld.World->GetSubsystem<UWaypointHandlerSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)) return false;
	const int32 Waypoint = Layout->FindObjectType(TEXT("Waypoint"));
	const int32 Spawner = Layout->FindObjectType(TEXT("Spawner"));

	ABaseWaypoint* Target = Cast<ABaseWaypoint>(Layout->SpawnObject(Waypoint, FVector(1000, 0, 0)));
	ASpawnerWaypoint* Source = Cast<ASpawnerWaypoint>(Layout->SpawnObject(Spawner, FVector(-1000, 0, 0)));
	if (!TestNotNull(TEXT("Waypoint placed"), Target) || !TestNotNull(TEXT("Spawner placed"), Source)) return false;
	UndoRedoSystem->RecordPlaced(Target);
	UndoRedoSystem->RecordPlaced(Source);
	const FString TargetName = Target->GetWaypointName();
	const FString SourceName = Source->GetWaypointName();
	const FSelection SourceSelected = { Source };
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, SourceSelected);
	const int32 StepsBeforeEdit = UndoRedoSystem->GetUndoStepCount();

	// Panel edits of the selected spawner: settings and steps
	Source->batchCount = 7;
	Source->spawnLength = 4.f;
	Source->AddWalkStep();
	Source->controllers.Last().ActorClass = Target->GetRegisteredClass();
	Source->controllers.Last().Name = TargetName;
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, SourceSelected);
	TestEqual(TEXT("A settings change is a step"), UndoRedoSystem->GetUndoStepCount(), StepsBeforeEdit + 1);
	const TArray<FControllerEntry> Steps = Source->controllers;

	Source->batchCount = 2;
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, SourceSelected);
	TestTrue(TEXT("Undo batch change"), UndoRedoSystem->Undo().bApplied);
	TestEqual(TEXT("Batch back"), Source->batchCount, 7);

	// Picking a personality in the panel is a step too
	UCrowdPersonalityProfile* TestProfile = NewObject<UCrowdPersonalityProfile>(GetTransientPackage(), TEXT("PP_UndoTester"));
	Source->personality = TestProfile;
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, SourceSelected);
	TestTrue(TEXT("Undo personality"), UndoRedoSystem->Undo().bApplied);
	TestNull(TEXT("No personality again"), Source->personality.Get());
	TestTrue(TEXT("Redo personality"), UndoRedoSystem->Redo().bApplied);
	TestTrue(TEXT("Personality back"), Source->personality == TestProfile);

	// Typing the selected waypoint's sets is a step; undo and redo also leave and rejoin the set
	FControllerEntry SetStep = Source->controllers.Last();
	SetStep.Mode = EControllerNameMode::SET;
	SetStep.Name = TEXT("Gantry");
	const FSelection TargetSelected = { Target };
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, TargetSelected);
	Target->SetWaypointSets({ TEXT("Gantry") });
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, TargetSelected);
	TestTrue(TEXT("Undo sets"), UndoRedoSystem->Undo().bApplied);
	TestTrue(TEXT("No sets again"), Target->WaypointSets.IsEmpty());
	if (Waypoints) {
		TestNull(TEXT("Left the set"), Waypoints->ChooseRandomWaypoint(SetStep));
	}
	TestTrue(TEXT("Redo sets"), UndoRedoSystem->Redo().bApplied);
	if (Waypoints) {
		TestTrue(TEXT("In the set again"), Waypoints->ChooseRandomWaypoint(SetStep) == Target);
	}

	// Deleted spawner and waypoint come back with their names, settings, steps and sets, so the steps find their target again
	UndoRedoSystem->RecordDeleting(TArray<AActor*>{ Source, Target });
	Layout->DeleteObject(Source);
	Layout->DeleteObject(Target);
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestTrue(TEXT("Undo delete"), UndoRedoSystem->Undo().bApplied);
	ASpawnerWaypoint* NewSource = Cast<ASpawnerWaypoint>(CrowdCrushTests::FindOnlyObjectOfType(*Layout, Spawner));
	ABaseWaypoint* NewTarget = Cast<ABaseWaypoint>(CrowdCrushTests::FindOnlyObjectOfType(*Layout, Waypoint));
	if (!TestNotNull(TEXT("Spawner back"), NewSource) || !TestNotNull(TEXT("Waypoint back"), NewTarget)) return false;
	TestEqual(TEXT("Spawner keeps its name"), NewSource->GetWaypointName(), SourceName);
	TestEqual(TEXT("Waypoint keeps its name"), NewTarget->GetWaypointName(), TargetName);
	TestEqual(TEXT("Batch"), NewSource->batchCount, 7);
	TestEqual(TEXT("Spawn area"), NewSource->spawnLength, 4.f);
	TestTrue(TEXT("Personality"), NewSource->personality == TestProfile);
	if (TestEqual(TEXT("Steps"), NewSource->controllers.Num(), Steps.Num())) {
		TestEqual(TEXT("Walk target"), NewSource->controllers.Last().Name, TargetName);
	}
	if (Waypoints) {
		TestTrue(TEXT("The step finds its target"), Waypoints->ChooseRandomWaypoint(NewSource->controllers.Last()) == NewTarget);
		TestTrue(TEXT("The SET step finds it too"), Waypoints->ChooseRandomWaypoint(SetStep) == NewTarget);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushUndoRename, "CrowdCrush.Layout.Undo.Rename", CC_TEST_FLAGS)
bool FCrowdCrushUndoRename::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	UWaypointHandlerSubsystem* Waypoints = TestWorld.World->GetSubsystem<UWaypointHandlerSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)
		|| !TestNotNull(TEXT("Waypoint subsystem exists"), Waypoints)) return false;
	const int32 WaypointType = Layout->FindObjectType(TEXT("Waypoint"));
	const int32 SpawnerType = Layout->FindObjectType(TEXT("Spawner"));

	ABaseWaypoint* Target = Cast<ABaseWaypoint>(Layout->SpawnObject(WaypointType, FVector(1000, 0, 0)));
	ABaseWaypoint* Elsewhere = Cast<ABaseWaypoint>(Layout->SpawnObject(WaypointType, FVector(0, 1000, 0)));
	ASpawnerWaypoint* Going = Cast<ASpawnerWaypoint>(Layout->SpawnObject(SpawnerType, FVector(-1000, 0, 0)));
	ASpawnerWaypoint* NotGoing = Cast<ASpawnerWaypoint>(Layout->SpawnObject(SpawnerType, FVector(-1000, 500, 0)));
	if (!TestNotNull(TEXT("Waypoints placed"), Target) || !TestNotNull(TEXT("Second waypoint placed"), Elsewhere)
		|| !TestNotNull(TEXT("Spawners placed"), Going) || !TestNotNull(TEXT("Second spawner placed"), NotGoing)) return false;
	UndoRedoSystem->RecordPlaced(TArray<AActor*>{ Target, Elsewhere, Going, NotGoing });
	const FString OldName = Target->GetWaypointName();
	const UClass* Class = Target->GetRegisteredClass();

	// One spawner walks to the target by name (and to a set of the same name, which a rename leaves alone); the other elsewhere
	Going->AddWalkStep();
	Going->controllers.Last().ActorClass = Target->GetRegisteredClass();
	Going->controllers.Last().Name = OldName;
	Going->AddWalkStep();
	Going->controllers.Last().ActorClass = Target->GetRegisteredClass();
	Going->controllers.Last().Mode = EControllerNameMode::SET;
	Going->controllers.Last().Name = OldName;
	NotGoing->AddWalkStep();
	NotGoing->controllers.Last().ActorClass = Elsewhere->GetRegisteredClass();
	NotGoing->controllers.Last().Name = Elsewhere->GetWaypointName();
	const int32 NameStep = Going->controllers.Num() - 2;
	const int32 SetStep = Going->controllers.Num() - 1;
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	const int32 StepsBefore = UndoRedoSystem->GetUndoStepCount();

	// The Name box's rename (and the layout agent's): the point and the spawners going to it, as one step
	TestTrue(TEXT("Only the spawner going there"), LayoutWaypointNames::FindSpawnersTargeting(*Layout, Class, OldName) == TArray<ASpawnerWaypoint*>{ Going });
	FString Error;
	TestTrue(TEXT("Renamed"), LayoutWaypointNames::RenameWaypoint(*Target, TEXT(" Exit A "), &Error));
	TestEqual(TEXT("Trimmed"), Target->GetWaypointName(), FString(TEXT("Exit A")));
	TestEqual(TEXT("One undo step"), UndoRedoSystem->GetUndoStepCount(), StepsBefore + 1);
	TestEqual(TEXT("Step retargeted"), Going->controllers[NameStep].Name, FString(TEXT("Exit A")));
	TestEqual(TEXT("SET step left alone"), Going->controllers[SetStep].Name, OldName);
	TestEqual(TEXT("Other spawner left alone"), NotGoing->controllers.Last().Name, Elsewhere->GetWaypointName());
	TestTrue(TEXT("The step finds it"), Waypoints->ChooseRandomWaypoint(Going->controllers[NameStep]) == Target);

	// A taken or empty name changes nothing and makes no step, and says why
	TestFalse(TEXT("Taken name refused"), LayoutWaypointNames::RenameWaypoint(*Target, Elsewhere->GetWaypointName(), &Error));
	TestEqual(TEXT("Taken: the reason"), Error, FString(TEXT("Name in use")));
	TestFalse(TEXT("Empty name refused"), LayoutWaypointNames::RenameWaypoint(*Target, TEXT("  "), &Error));
	TestEqual(TEXT("Empty: the reason"), Error, FString(TEXT("A point needs a name")));
	TestTrue(TEXT("The same name: nothing to do"), LayoutWaypointNames::RenameWaypoint(*Target, TEXT("Exit A")));
	TestEqual(TEXT("Name kept"), Target->GetWaypointName(), FString(TEXT("Exit A")));
	TestEqual(TEXT("No step for a refused rename"), UndoRedoSystem->GetUndoStepCount(), StepsBefore + 1);

	// Undo puts back the name and the step; redo both again
	TestTrue(TEXT("Undo rename"), UndoRedoSystem->Undo().bApplied);
	TestEqual(TEXT("Old name back"), Target->GetWaypointName(), OldName);
	TestEqual(TEXT("Step back"), Going->controllers[NameStep].Name, OldName);
	TestTrue(TEXT("Found by the old name"), Waypoints->GetWaypointByName(Class, OldName) == Target);
	TestTrue(TEXT("Redo rename"), UndoRedoSystem->Redo().bApplied);
	TestEqual(TEXT("New name again"), Target->GetWaypointName(), FString(TEXT("Exit A")));
	TestEqual(TEXT("Step follows again"), Going->controllers[NameStep].Name, FString(TEXT("Exit A")));

	// Paste shares the retargeting: (class, old name) -> new name for NAME steps only
	TMap<TPair<const UClass*, FString>, FString> NewNames;
	NewNames.Add({ Class, TEXT("Exit A") }, TEXT("Exit B"));
	TestEqual(TEXT("One NAME step changed"), LayoutWaypointNames::RetargetSteps(TArray<ASpawnerWaypoint*>{ Going, NotGoing }, NewNames), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushWaypointNamesApply, "CrowdCrush.Layout.WaypointNames.Swap", CC_TEST_FLAGS)
bool FCrowdCrushWaypointNamesApply::RunTest(const FString& Parameters) {
	// LayoutWaypointNames::ApplyWaypointNames, which a layout load (level waypoints) and a replay seek give names with
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UWaypointHandlerSubsystem* Waypoints = World->GetSubsystem<UWaypointHandlerSubsystem>();
	if (!TestNotNull(TEXT("Waypoint subsystem exists"), Waypoints)) return false;
	const UClass* Class = AWaypoint::StaticClass();
	AWaypoint* First = World->SpawnActor<AWaypoint>();
	AWaypoint* Second = World->SpawnActor<AWaypoint>();
	AWaypoint* Outside = World->SpawnActor<AWaypoint>();
	if (!TestNotNull(TEXT("Waypoints spawned"), First) || !TestNotNull(TEXT("Waypoints spawned"), Second)
		|| !TestNotNull(TEXT("Waypoints spawned"), Outside)) return false;
	TestTrue(TEXT("Named"), First->SetWaypointName(TEXT("Exit A")) && Second->SetWaypointName(TEXT("Exit B")) && Outside->SetWaypointName(TEXT("Exit C")));

	// A true swap: each wants the name the other holds, in either order
	TArray<TPair<ABaseWaypoint*, FString>> Names;
	Names.Emplace(First, TEXT("Exit B"));
	Names.Emplace(Second, TEXT("Exit A"));
	LayoutWaypointNames::ApplyWaypointNames(Names);
	TestEqual(TEXT("First swapped"), First->GetWaypointName(), FString(TEXT("Exit B")));
	TestEqual(TEXT("Second swapped"), Second->GetWaypointName(), FString(TEXT("Exit A")));
	TestTrue(TEXT("Found by its new name"), Waypoints->GetWaypointByName(Class, TEXT("Exit B")) == First);
	TestTrue(TEXT("The other too"), Waypoints->GetWaypointByName(Class, TEXT("Exit A")) == Second);

	// A name a waypoint outside the list holds: refused, and it keeps the name it had, not a moved-aside one
	AddExpectedErrorPlain(TEXT("couldn't get the name"), EAutomationExpectedErrorFlags::Contains, 1);
	Names.Reset();
	Names.Emplace(First, TEXT("Exit C"));
	LayoutWaypointNames::ApplyWaypointNames(Names);
	TestEqual(TEXT("Kept its name"), First->GetWaypointName(), FString(TEXT("Exit B")));
	TestTrue(TEXT("The holder keeps it"), Waypoints->GetWaypointByName(Class, TEXT("Exit C")) == Outside);

	// Empty names and names already held are skipped
	Names.Reset();
	Names.Emplace(First, FString());
	Names.Emplace(Second, TEXT("Exit A"));
	LayoutWaypointNames::ApplyWaypointNames(Names);
	TestEqual(TEXT("Empty skipped"), First->GetWaypointName(), FString(TEXT("Exit B")));
	TestEqual(TEXT("Same kept"), Second->GetWaypointName(), FString(TEXT("Exit A")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushUndoLaneZone, "CrowdCrush.Layout.Undo.LaneZone", CC_TEST_FLAGS)
bool FCrowdCrushUndoLaneZone::RunTest(const FString& Parameters) {
	using CrowdCrushTests::FSelection;
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	ULayoutClipboard* Clipboard = TestWorld.World->GetSubsystem<ULayoutClipboard>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)
		|| !TestNotNull(TEXT("Clipboard exists"), Clipboard)
		|| !TestNotNull(TEXT("Zone subsystem exists (zones build their lanes in BeginPlay)"), TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>())) return false;
	const int32 ZoneType = Layout->FindObjectType(TEXT("Lane Zone"));
	ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(Layout->SpawnObject(ZoneType, FVector(0, 0, 0)));
	if (!TestNotNull(TEXT("Lane zone placed"), Zone)) return false;
	UndoRedoSystem->RecordPlaced(Zone);
	const FSelection Selected = { Zone };
	const FVector ZoneScale = Zone->GetActorScale3D();
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, Selected);
	const int32 StepsBefore = UndoRedoSystem->GetUndoStepCount();

	// Panel edits of the selected zone (as the Lane Zone panel makes them)
	Zone->SetLaneCount(3);
	Zone->SetMaxAgentsInside(1);
	Zone->SetSettings(ECrowdLaneFlow::Alternating, false, 0.5f, 20.f);
	CrowdCrushTests::SettleUndo(*UndoRedoSystem, Selected);
	TestEqual(TEXT("A settings change is a step"), UndoRedoSystem->GetUndoStepCount(), StepsBefore + 1);
	TestTrue(TEXT("Undo the settings"), UndoRedoSystem->Undo().bApplied);
	TestTrue(TEXT("Settings back"), Zone->Flow == ECrowdLaneFlow::TwoWay && Zone->bFlowMandatory && Zone->LaneCount == 0
		&& Zone->BeltSpeed == 0.f && Zone->MaxHoldSeconds == GetDefault<ACrowdLaneZone>()->MaxHoldSeconds && Zone->MaxAgentsInside == 0);
	TestTrue(TEXT("Redo the settings"), UndoRedoSystem->Redo().bApplied);
	auto HasEdits = [](const ACrowdLaneZone& Edited) {
		return Edited.Flow == ECrowdLaneFlow::Alternating && !Edited.bFlowMandatory && Edited.LaneCount == 3
			&& Edited.BeltSpeed == 0.5f && Edited.MaxHoldSeconds == 20.f && Edited.MaxAgentsInside == 1;
	};
	TestTrue(TEXT("Edited settings again"), HasEdits(*Zone));

	// A copy has the same settings
	TestEqual(TEXT("Copies the zone"), Clipboard->Copy({ Zone }), 1);
	const TArray<AActor*> Pasted = Clipboard->Paste();
	const ACrowdLaneZone* Copy = Pasted.Num() == 1 ? Cast<ACrowdLaneZone>(Pasted[0]) : nullptr;
	if (TestNotNull(TEXT("Zone pasted"), Copy)) {
		TestTrue(TEXT("Copy has the settings"), HasEdits(*Copy));
		TestTrue(TEXT("... and the same size"), Copy->GetActorScale3D().Equals(Zone->GetActorScale3D(), 1e-4));
		TestTrue(TEXT("... and its lanes were first built with them (set before BeginPlay)"), Copy->GetBuiltSettings() == Copy->GetSettings());
	}

	// A deleted zone comes back with them
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	UndoRedoSystem->RecordDeleting(TArray<AActor*>{ Zone });
	Layout->DeleteObject(Zone);
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestTrue(TEXT("Undo delete"), UndoRedoSystem->Undo().bApplied);
	bool bFoundRestored = false;
	for (const FLayoutObject& Object : Layout->GetObjects()) {
		const ACrowdLaneZone* Restored = Object.TypeIndex == ZoneType ? Cast<ACrowdLaneZone>(Object.Actor) : nullptr;
		bFoundRestored |= Restored && Restored != Copy && HasEdits(*Restored) && Restored->GetBuiltSettings() == Restored->GetSettings()
			&& Restored->GetActorScale3D().Equals(ZoneScale, 1e-4);
	}
	TestTrue(TEXT("Deleted zone back with its size and settings, its lanes first built with them"), bFoundRestored);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushUndoClearedByLoad, "CrowdCrush.Layout.Undo.ClearedByLoad", CC_TEST_FLAGS)
bool FCrowdCrushUndoClearedByLoad::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	const FString Name = Files.Reserve(TEXT("CrowdCrushTest_Undo"));
	const int32 Box = Layout->FindObjectType(TEXT("Box"));
	FString Message;

	UndoRedoSystem->RecordPlaced(Layout->SpawnObject(Box, FVector::ZeroVector));
	if (!TestTrue(TEXT("Save"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;
	UndoRedoSystem->RecordPlaced(Layout->SpawnObject(Box, FVector(500, 0, 0)));
	TestTrue(TEXT("Placing can be undone"), UndoRedoSystem->CanUndo());

	// Loading replaces the layout: what came before isn't undone into it, and the load itself isn't a step
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, Name, Message))) return false;
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestFalse(TEXT("Nothing to undo after loading"), UndoRedoSystem->CanUndo());
	TestEqual(TEXT("The loaded box"), Layout->GetPlacedObjectCount(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushUndoClearedByTypeRemoval, "CrowdCrush.Layout.Undo.ClearedByTypeRemoval", CC_TEST_FLAGS)
bool FCrowdCrushUndoClearedByTypeRemoval::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)
		|| !TestNotNull(TEXT("Cube mesh"), Cube)) return false;

	// Like an imported model: its objects are destroyed with it, and its slot can be reused by the next one
	const int32 Model = Layout->AddObjectType(TEXT("CrowdCrushTest_Model"), Cube, FVector::OneVector, false);
	UndoRedoSystem->RecordPlaced(Layout->SpawnObject(Model, FVector::ZeroVector));
	UndoRedoSystem->RecordPlaced(Layout->SpawnObject(Layout->FindObjectType(TEXT("Box")), FVector(500, 0, 0)));
	TestTrue(TEXT("Placing can be undone"), UndoRedoSystem->CanUndo());

	Layout->RemoveObjectType(Model);
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestFalse(TEXT("Nothing to undo after removing a type"), UndoRedoSystem->CanUndo());
	TestFalse(TEXT("The removal isn't a step either"), UndoRedoSystem->Undo().bApplied);
	TestEqual(TEXT("The box stays"), Layout->GetPlacedObjectCount(), 1);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Waypoint names and spawners (ASpawnerWaypoint and its steps)
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushWaypointNames, "CrowdCrush.Waypoints.UniqueNames", CC_TEST_FLAGS)
bool FCrowdCrushWaypointNames::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UWaypointHandlerSubsystem* Waypoints = World->GetSubsystem<UWaypointHandlerSubsystem>();
	if (!TestNotNull(TEXT("Waypoint subsystem exists"), Waypoints)) return false;

	AWaypoint* A = World->SpawnActor<AWaypoint>();
	AWaypoint* B = World->SpawnActor<AWaypoint>();
	AWaypoint* C = World->SpawnActor<AWaypoint>();
	TestEqual(TEXT("Numbered in BeginPlay order"), A->GetWaypointName(), FString(TEXT("Waypoint_0")));
	TestEqual(TEXT("Numbered in BeginPlay order"), C->GetWaypointName(), FString(TEXT("Waypoint_2")));

	// Deleting one used to give the next waypoint the name of one still in use (it counted), overwriting it
	A->Destroy();
	AWaypoint* D = World->SpawnActor<AWaypoint>();
	TestEqual(TEXT("A freed name is reused"), D->GetWaypointName(), FString(TEXT("Waypoint_0")));
	TestTrue(TEXT("C still found by its name"), Waypoints->GetWaypointByName(AWaypoint::StaticClass(), TEXT("Waypoint_2")) == C);

	// A name given before BeginPlay is kept; a taken one falls back to a free number
	AWaypoint* Named = World->SpawnActorDeferred<AWaypoint>(AWaypoint::StaticClass(), FTransform::Identity);
	Named->WaypointName = TEXT("Platform A");
	Named->FinishSpawning(FTransform::Identity);
	TestEqual(TEXT("Given name kept"), Named->GetWaypointName(), FString(TEXT("Platform A")));
	AWaypoint* Duplicate = World->SpawnActorDeferred<AWaypoint>(AWaypoint::StaticClass(), FTransform::Identity);
	Duplicate->WaypointName = TEXT("Platform A");
	Duplicate->FinishSpawning(FTransform::Identity);
	TestEqual(TEXT("Taken name replaced"), Duplicate->GetWaypointName(), FString(TEXT("Waypoint_3")));
	TestTrue(TEXT("The first keeps the name"), Waypoints->GetWaypointByName(AWaypoint::StaticClass(), TEXT("Platform A")) == Named);

	// Missing names and classes find nothing instead of asserting
	TestNull(TEXT("Missing name"), Waypoints->GetWaypointByName(AWaypoint::StaticClass(), TEXT("Nowhere")));
	TestNull(TEXT("No class"), Waypoints->GetWaypointByName(nullptr, TEXT("Waypoint_2")));
	FControllerEntry Step;
	Step.ActorClass = AWaypoint::StaticClass();
	Step.Mode = EControllerNameMode::SET;
	Step.Name = TEXT("NoSuchSet");
	TestNull(TEXT("Missing set"), Waypoints->ChooseRandomWaypoint(Step));

	// Spawners register under their own class
	ASpawnerWaypoint* Spawner = World->SpawnActor<ASpawnerWaypoint>();
	TestEqual(TEXT("Spawner name"), Spawner->GetWaypointName(), FString(TEXT("SpawnerWaypoint_0")));
	B->Destroy();
	TestNull(TEXT("Destroyed waypoint deregistered"), Waypoints->GetWaypointByName(AWaypoint::StaticClass(), TEXT("Waypoint_1")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushWaypointRename, "CrowdCrush.Waypoints.Rename", CC_TEST_FLAGS)
bool FCrowdCrushWaypointRename::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UWaypointHandlerSubsystem* Waypoints = World->GetSubsystem<UWaypointHandlerSubsystem>();
	if (!TestNotNull(TEXT("Waypoint subsystem exists"), Waypoints)) return false;
	const UClass* Class = AWaypoint::StaticClass();

	// Before BeginPlay a rename only sets the name it registers under
	AWaypoint* Early = World->SpawnActorDeferred<AWaypoint>(AWaypoint::StaticClass(), FTransform::Identity);
	TestTrue(TEXT("Before BeginPlay: stored"), Early->SetWaypointName(TEXT("  Early  ")));
	TestEqual(TEXT("Trimmed"), Early->WaypointName, FString(TEXT("Early")));
	Early->FinishSpawning(FTransform::Identity);
	TestEqual(TEXT("Registered under it"), Early->GetWaypointName(), FString(TEXT("Early")));

	AWaypoint* Exit = World->SpawnActorDeferred<AWaypoint>(AWaypoint::StaticClass(), FTransform::Identity);
	Exit->WaypointSets = { TEXT("Exits") };
	Exit->FinishSpawning(FTransform::Identity);
	AWaypoint* Other = World->SpawnActor<AWaypoint>();
	const FString OldName = Exit->GetWaypointName();

	// A rename re-keys it: found under the new name, its old name no longer registered
	TestTrue(TEXT("Renamed"), Exit->SetWaypointName(TEXT(" Exit A ")));
	TestEqual(TEXT("Name in use"), Exit->GetWaypointName(), FString(TEXT("Exit A")));
	TestEqual(TEXT("WaypointName follows"), Exit->WaypointName, FString(TEXT("Exit A")));
	TestTrue(TEXT("Found by the new name"), Waypoints->GetWaypointByName(Class, TEXT("Exit A")) == Exit);
	const TMap<FString, AActor*>* Registered = Waypoints->GetWaypointsOfType(Class);
	TestTrue(TEXT("Old name not registered"), Registered && !Registered->Contains(OldName));

	// Sets hold the waypoint, not its name
	FControllerEntry SetStep;
	SetStep.ActorClass = AWaypoint::StaticClass();
	SetStep.Mode = EControllerNameMode::SET;
	SetStep.Name = TEXT("Exits");
	TestTrue(TEXT("Still in its set"), Waypoints->ChooseRandomWaypoint(SetStep) == Exit);
	TestEqual(TEXT("Sets kept"), Exit->WaypointSets, TArray<FString>{ TEXT("Exits") });

	// Agents whose steps were copied at spawn still find it by the old name
	TestTrue(TEXT("Old name is an alias"), Waypoints->GetWaypointByName(Class, OldName) == Exit);

	// A new waypoint's made-up <Class>_<n> name skips it, or those agents would walk to the new one
	AWaypoint* AutoNamed = World->SpawnActor<AWaypoint>();
	TestNotEqual(TEXT("Auto name skips the alias"), AutoNamed->GetWaypointName(), OldName);
	TestTrue(TEXT("Alias still finds the renamed one"), Waypoints->GetWaypointByName(Class, OldName) == Exit);
	AutoNamed->Destroy();

	// Refused, changing nothing: a name another waypoint holds, an empty one, or a waypoint that isn't registered
	TestFalse(TEXT("Taken name refused"), Exit->SetWaypointName(Other->GetWaypointName()));
	TestFalse(TEXT("Empty name refused"), Exit->SetWaypointName(TEXT("   ")));
	TestEqual(TEXT("Name unchanged"), Exit->GetWaypointName(), FString(TEXT("Exit A")));
	TestTrue(TEXT("The other keeps its name"), Waypoints->GetWaypointByName(Class, Other->GetWaypointName()) == Other);
	TestFalse(TEXT("Unregistered refused"), Waypoints->RenameWaypoint(Class, World->SpawnActor<AActor>(), TEXT("Stray")));

	// Only the case changes: still the same waypoint
	TestTrue(TEXT("Case change"), Exit->SetWaypointName(TEXT("exit a")));
	TestTrue(TEXT("Case kept"), Exit->GetWaypointName().Equals(TEXT("exit a"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("Found either way"), Waypoints->GetWaypointByName(Class, TEXT("Exit A")) == Exit);

	// A waypoint that takes the old name gets it: the alias goes
	AWaypoint* Reuser = World->SpawnActorDeferred<AWaypoint>(AWaypoint::StaticClass(), FTransform::Identity);
	Reuser->WaypointName = OldName;
	Reuser->FinishSpawning(FTransform::Identity);
	TestEqual(TEXT("Old name free to take"), Reuser->GetWaypointName(), OldName);
	TestTrue(TEXT("Steps naming it go to the new holder"), Waypoints->GetWaypointByName(Class, OldName) == Reuser);
	Reuser->Destroy();
	TestNull(TEXT("No alias left behind"), Waypoints->GetWaypointByName(Class, OldName));

	// Deregistering drops its aliases too
	TestTrue(TEXT("Renamed again"), Exit->SetWaypointName(TEXT("Exit B")));
	TestTrue(TEXT("Earlier name an alias"), Waypoints->GetWaypointByName(Class, TEXT("exit a")) == Exit);
	Exit->Destroy();
	TestNull(TEXT("Alias gone with it"), Waypoints->GetWaypointByName(Class, TEXT("exit a")));
	TestNull(TEXT("Name gone with it"), Waypoints->GetWaypointByName(Class, TEXT("Exit B")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushWaypointSets, "CrowdCrush.Waypoints.Sets", CC_TEST_FLAGS)
bool FCrowdCrushWaypointSets::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UWaypointHandlerSubsystem* Waypoints = World->GetSubsystem<UWaypointHandlerSubsystem>();
	if (!TestNotNull(TEXT("Waypoint subsystem exists"), Waypoints)) return false;

	// Four gantries in the set "Gantry" (given before BeginPlay, as a layout load does; names cleaned), one waypoint not in it
	TArray<AWaypoint*> Gantries;
	for (int32 Index = 0; Index < 4; ++Index) {
		AWaypoint* Gantry = World->SpawnActorDeferred<AWaypoint>(AWaypoint::StaticClass(), FTransform::Identity);
		Gantry->WaypointSets = { TEXT(" Gantry "), TEXT(""), TEXT("Gantry") };
		Gantry->FinishSpawning(FTransform::Identity);
		Gantries.Add(Gantry);
	}
	AWaypoint* Exit = World->SpawnActor<AWaypoint>();
	TestEqual(TEXT("Set names trimmed, empty and repeated ones dropped"), Gantries[0]->WaypointSets, TArray<FString>{ TEXT("Gantry") });
	// A spawner in a set of the same name: sets are per class, like names, so a waypoint step never picks it
	ASpawnerWaypoint* Spawner = World->SpawnActorDeferred<ASpawnerWaypoint>(ASpawnerWaypoint::StaticClass(), FTransform::Identity);
	Spawner->WaypointSets = { TEXT("Gantry") };
	Spawner->FinishSpawning(FTransform::Identity);

	FControllerEntry Step;
	Step.Fragment.InitializeAs<FControllerFloorFragment>();
	Step.ActorClass = AWaypoint::StaticClass();
	Step.Mode = EControllerNameMode::SET;
	Step.Name = TEXT("Gantry");

	// Each pick is one of the gantries, and over many picks every gantry is picked
	auto PickMany = [&]() {
		TSet<AActor*> Picked;
		for (int32 Pick = 0; Pick < 400; ++Pick) {
			Picked.Add(Waypoints->ChooseRandomWaypoint(Step));
		}
		return Picked;
	};
	TSet<AActor*> Picked = PickMany();
	TestEqual(TEXT("Every gantry picked, nothing else"), Picked.Num(), 4);
	TestFalse(TEXT("The exit isn't in the set"), Picked.Contains(Exit));
	TestFalse(TEXT("The spawner's set is another set"), Picked.Contains(Spawner));

	// Leaving the set, joining it at runtime, and being destroyed all change what's picked
	Gantries[0]->SetWaypointSets({});
	Exit->SetWaypointSets({ TEXT("Gantry") });
	Gantries[1]->Destroy();
	Picked = PickMany();
	TestFalse(TEXT("A waypoint that left the set isn't picked"), Picked.Contains(Gantries[0]));
	TestFalse(TEXT("A destroyed waypoint isn't picked"), Picked.Contains(Gantries[1]));
	TestTrue(TEXT("A waypoint that joined at runtime is picked"), Picked.Contains(Exit));
	TestEqual(TEXT("The others are still picked"), Picked.Num(), 3);

	// An empty set finds nothing (the agent waits) instead of asserting
	Gantries[2]->SetWaypointSets({});
	Gantries[3]->SetWaypointSets({});
	Exit->SetWaypointSets({});
	TestNull(TEXT("Empty set"), Waypoints->ChooseRandomWaypoint(Step));

	// The layout editor's Sets box with several points selected (ABaseWaypoint::SetSharedSets): grouping points already in other sets
	// keeps those. 1 and 2 in grp1, 2 and 3 in grp2, then all three in grp3
	AWaypoint* One = Gantries[2];
	AWaypoint* Two = Gantries[3];
	AWaypoint* Three = Exit;
	const TArray<ABaseWaypoint*> OneTwo{ One, Two };
	const TArray<ABaseWaypoint*> TwoThree{ Two, Three };
	const TArray<ABaseWaypoint*> All{ One, Two, Three };
	ABaseWaypoint::SetSharedSets(OneTwo, { TEXT("grp1") });
	TestEqual(TEXT("2 and 3 share nothing yet"), ABaseWaypoint::FindSharedSets(TwoThree), TArray<FString>{});
	ABaseWaypoint::SetSharedSets(TwoThree, { TEXT("grp2") });
	TestEqual(TEXT("1, 2 and 3 share nothing yet"), ABaseWaypoint::FindSharedSets(All), TArray<FString>{});
	ABaseWaypoint::SetSharedSets(All, { TEXT(" grp3") });
	TestEqual(TEXT("1 keeps grp1"), One->WaypointSets, TArray<FString>{ TEXT("grp1"), TEXT("grp3") });
	TestEqual(TEXT("2 keeps grp1 and grp2"), Two->WaypointSets, TArray<FString>{ TEXT("grp1"), TEXT("grp2"), TEXT("grp3") });
	TestEqual(TEXT("3 keeps grp2"), Three->WaypointSets, TArray<FString>{ TEXT("grp2"), TEXT("grp3") });
	Step.Name = TEXT("grp1");
	const TSet<AActor*> PickedGrp1 = PickMany();
	TestTrue(TEXT("grp1 still picks exactly 1 and 2"), PickedGrp1.Num() == 2 && PickedGrp1.Contains(One) && PickedGrp1.Contains(Two));

	// Deleting a shared name from the box takes it off all of them and nothing else; a name typed twice is listed once
	TestEqual(TEXT("All three share grp3"), ABaseWaypoint::FindSharedSets(All), TArray<FString>{ TEXT("grp3") });
	ABaseWaypoint::SetSharedSets(All, {});
	TestEqual(TEXT("1 left grp3 only"), One->WaypointSets, TArray<FString>{ TEXT("grp1") });
	TestEqual(TEXT("2 left grp3 only"), Two->WaypointSets, TArray<FString>{ TEXT("grp1"), TEXT("grp2") });
	ABaseWaypoint::SetSharedSets(OneTwo, { TEXT("grp1"), TEXT("grp1") });
	TestEqual(TEXT("grp1 not doubled"), One->WaypointSets, TArray<FString>{ TEXT("grp1") });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushWaypointMoved, "CrowdCrush.Waypoints.MovedWaypointUpdatesAgents", CC_TEST_FLAGS)
bool FCrowdCrushWaypointMoved::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	UWaypointHandlerSubsystem* Waypoints = World->GetSubsystem<UWaypointHandlerSubsystem>();
	UMassEntitySubsystem* MassSubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Waypoint subsystem exists"), Waypoints)
		|| !TestNotNull(TEXT("Mass entity subsystem exists"), MassSubsystem)) return false;

	// The layout editor's waypoint is the Blueprint child (waypointbp): it must tick to notice moves too
	ABaseWaypoint* Target = Cast<ABaseWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Waypoint")), FVector::ZeroVector));
	ABaseWaypoint* Other = Cast<ABaseWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Waypoint")), FVector(1000, 0, 0)));
	if (!TestNotNull(TEXT("Target placed"), Target) || !TestNotNull(TEXT("Other placed"), Other)) return false;
	TestTrue(TEXT("Waypoints tick"), Target->PrimaryActorTick.bCanEverTick);
	const FVector Start = Target->GetActorLocation();
	TestTrue(TEXT("Settled where it was placed"), Target->GetSettledLocation().Equals(Start));

	// One agent walking to each waypoint
	FMassEntityManager& Entities = MassSubsystem->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{
		FTransformFragment::StaticStruct(), FMassMoveTargetFragment::StaticStruct(), FCrowdAgentFragment::StaticStruct() });
	auto SpawnAgentTo = [&](ABaseWaypoint* Waypoint) {
		const FMassEntityHandle Agent = Entities.CreateEntity(Archetype);
		FCrowdAgentFragment& Crowd = Entities.GetFragmentDataChecked<FCrowdAgentFragment>(Agent);
		Crowd.TargetWaypoint = Waypoint;
		Crowd.Destination = Waypoint->GetSettledLocation();
		Entities.GetFragmentDataChecked<FMassMoveTargetFragment>(Agent).CreateNewAction(EMassMovementAction::Move, *World);
		Waypoints->AddAgentToWaypoint(Waypoint, Agent);
		return Agent;
	};
	const FMassEntityHandle ToTarget = SpawnAgentTo(Target);
	const FMassEntityHandle ToOther = SpawnAgentTo(Other);
	auto CrowdOf = [&](FMassEntityHandle Agent) -> const FCrowdAgentFragment& { return Entities.GetFragmentDataChecked<FCrowdAgentFragment>(Agent); };

	// The first tick after a move only notes it; it settles after standing still for SettleTime
	const float Settle = ABaseWaypoint::SettleTime;
	auto MoveAndSettle = [Settle](ABaseWaypoint* Waypoint, const FVector& Location) {
		Waypoint->SetActorLocation(Location);
		Waypoint->Tick(Settle * 0.5f);
		Waypoint->Tick(Settle);
	};

	// Agents get a random point in the waypoint's despawn area (GetRandomDespawnLocation). No area for now, so destinations
	// are exact and small moves can be told apart; the area is tested at the end
	Target->despawnWidth = 0.f;
	Target->despawnLength = 0.f;

	// Dragged 2 m: nothing changes while it is still moving
	Target->SetActorLocation(Start + FVector(100, 0, 0));
	Target->Tick(Settle * 0.5f);
	Target->SetActorLocation(Start + FVector(200, 0, 0));
	Target->Tick(Settle * 0.5f);
	Target->Tick(Settle * 0.5f);
	Waypoints->UpdateAgentsOfMovedWaypoints(Entities);
	TestTrue(TEXT("Agents keep the old position while it moves"), CrowdOf(ToTarget).Destination.Equals(Start));

	// Let go: once it has stood still for a moment its agents head to the new position
	Target->Tick(Settle);
	TestTrue(TEXT("Settled at the new position"), Target->GetSettledLocation().Equals(Start + FVector(200, 0, 0)));
	Waypoints->UpdateAgentsOfMovedWaypoints(Entities);
	// (No navmesh in the test world, so the destination is the settled location itself.) FWalkToDestinationTask finds the new
	// path when the signal ticks the agent's StateTree; until then it keeps walking
	TestTrue(TEXT("Agent sent to the new position"), CrowdOf(ToTarget).Destination.Equals(Start + FVector(200, 0, 0)));
	TestTrue(TEXT("Keeps its target (doesn't pick another)"), CrowdOf(ToTarget).TargetWaypoint.Get() == Target);
	TestTrue(TEXT("Agents of other waypoints untouched"), CrowdOf(ToOther).Destination.Equals(Other->GetSettledLocation()));

	// An agent that was destroyed without releasing the waypoint is dropped from it, not updated
	const FMassEntityHandle Destroyed = SpawnAgentTo(Target);
	Entities.DestroyEntity(Destroyed);
	TestEqual(TEXT("Destroyed agent still listed until the next refresh"), Waypoints->GetNumAgentsOf(Target), 2);
	MoveAndSettle(Target, Start + FVector(210, 0, 0));
	Waypoints->UpdateAgentsOfMovedWaypoints(Entities);
	TestTrue(TEXT("Live agent still updated"), CrowdOf(ToTarget).Destination.Equals(Start + FVector(210, 0, 0)));
	TestEqual(TEXT("Destroyed agent dropped"), Waypoints->GetNumAgentsOf(Target), 1);

	// A small move counts too, or agents would end up 25 cm off
	MoveAndSettle(Target, Start + FVector(225, 0, 0));
	Waypoints->UpdateAgentsOfMovedWaypoints(Entities);
	TestTrue(TEXT("25 cm move followed"), CrowdOf(ToTarget).Destination.Equals(Start + FVector(225, 0, 0)));

	// An agent that finished its step (no longer listed at the waypoint) isn't sent anywhere
	Waypoints->RemoveAgentFromWaypoint(Target, ToTarget);
	MoveAndSettle(Target, Start + FVector(500, 0, 0));
	Waypoints->UpdateAgentsOfMovedWaypoints(Entities);
	TestTrue(TEXT("Finished agent left alone"), CrowdOf(ToTarget).Destination.Equals(Start + FVector(225, 0, 0)));

	// With a despawn area (m), a moved waypoint's agents get a point inside it, around the new position
	Target->despawnLength = 2.f;
	Target->despawnWidth = 1.f;
	Waypoints->AddAgentToWaypoint(Target, ToTarget);
	bool bAllInArea = true;
	for (int32 i = 1; i <= 10; ++i) {
		const FVector Moved = Start + FVector(500 + 100 * i, 0, 0);
		MoveAndSettle(Target, Moved);
		Waypoints->UpdateAgentsOfMovedWaypoints(Entities);
		const FVector Offset = CrowdOf(ToTarget).Destination - Moved;
		bAllInArea &= FMath::Abs(Offset.X) <= 100. + KINDA_SMALL_NUMBER && FMath::Abs(Offset.Y) <= 50. + KINDA_SMALL_NUMBER
			&& FMath::IsNearlyZero(Offset.Z);
	}
	TestTrue(TEXT("Moved with a despawn area: destination inside the area around the new position"), bAllInArea);

	// Spawners are waypoints too
	ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Spawner")), FVector(0, 500, 0)));
	if (!TestNotNull(TEXT("Spawner placed"), Spawner)) return false;
	const FVector SpawnerMoved = Spawner->GetActorLocation() + FVector(0, 300, 0);
	MoveAndSettle(Spawner, SpawnerMoved);
	TestTrue(TEXT("Spawner settles at its new position"), Spawner->GetSettledLocation().Equals(SpawnerMoved));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAgentAtDestination, "CrowdCrush.Waypoints.AtDestination", CC_TEST_FLAGS)
bool FCrowdCrushAgentAtDestination::RunTest(const FString& Parameters) {
	auto IsAtDestination = [](const FCrowdAgentFragment& Crowd, const FVector& Location) -> bool {
		if (!Crowd.TargetWaypoint.IsValid()) return false;
		ABaseWaypoint* TargetWaypoint{ Cast<ABaseWaypoint>(Crowd.TargetWaypoint.Get()) };
		return Crowd.bArrivedInCrowd || TargetWaypoint->IsWithin(Location, Crowd.Destination);
	};

	CrowdCrushTests::FTestWorld TestWorld;
	AWaypoint* Waypoint = TestWorld.World->SpawnActor<AWaypoint>();
	if (!TestNotNull(TEXT("Waypoint spawned"), Waypoint)) return false;

	FCrowdAgentFragment Crowd;
	Crowd.Destination = FVector(1000, 0, 0);
	TestFalse(TEXT("No claimed waypoint: never there (Destination is the last step's)"), IsAtDestination(Crowd, FVector(1000, 0, 0)));

	Crowd.TargetWaypoint = Waypoint;
	// arrivalTolerance and sameFloorHeight are in m, positions in cm
	const float Radius = Waypoint->arrivalTolerance * 100.f;
	const float FloorHeight = Waypoint->sameFloorHeight * 100.f;
	TestTrue(TEXT("On the spot"), IsAtDestination(Crowd, FVector(1000, 0, 0)));

	// The tolerance is around the agent's own point: a group spreads over the waypoint's despawn area, one point each,
	// instead of a wide radius around one spot
	TestTrue(TEXT("On the edge"), IsAtDestination(Crowd, FVector(1000 + Radius, 0, 0)));
	TestFalse(TEXT("Outside the radius"), IsAtDestination(Crowd, FVector(1000 + Radius + 10, 0, 0)));
	TestFalse(TEXT("A metre from its point: not there yet"), IsAtDestination(Crowd, FVector(1000, 100, 0)));
	TestTrue(TEXT("Step up within the floor height"), IsAtDestination(Crowd, FVector(1000, 0, FloorHeight - 10)));
	TestFalse(TEXT("Floor above"), IsAtDestination(Crowd, FVector(1000, 0, 400)));

	// Stuck near its spot (the crowd there in the way): arrived within crowdArrivalRadius. Not further out, where an
	// oncoming flow is in the way: that agent would be despawned there (it was 20 m, and agents vanished mid-walk)
	const float CrowdRadius = Waypoint->crowdArrivalRadius * 100.f;
	TestTrue(TEXT("Stuck just short of its spot: arrived"), Waypoint->IsWithinCrowdArrival(FVector(1000 + CrowdRadius - 50, 0, 0), Crowd.Destination));
	TestFalse(TEXT("Stuck 5 m short: not arrived"), Waypoint->IsWithinCrowdArrival(FVector(1500, 0, 0), Crowd.Destination));
	TestFalse(TEXT("Stuck 15 m short: not arrived"), Waypoint->IsWithinCrowdArrival(FVector(2500, 0, 0), Crowd.Destination));

	// Walk To Destination calls an agent stuck near a crowded waypoint arrived: At Destination must agree
	Crowd.bArrivedInCrowd = true;
	TestTrue(TEXT("Arrived in the crowd, 3 m off"), IsAtDestination(Crowd, FVector(1300, 0, 0)));
	Crowd.TargetWaypoint.Reset();
	TestFalse(TEXT("Not once the waypoint is released"), IsAtDestination(Crowd, FVector(1000, 0, 0)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushWaypointArrivalArea, "CrowdCrush.Waypoints.ArrivalArea", CC_TEST_FLAGS)
bool FCrowdCrushWaypointArrivalArea::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	// Placed as the layout editor does (the bare C++ class has no root component to hold a transform). Turned 90 degrees:
	// its length (X) runs along world Y
	ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Waypoint")), FVector(1000, 0, 0), 90.f));
	if (!TestNotNull(TEXT("Waypoint placed"), Waypoint)) return false;
	const FVector Centre = Waypoint->GetSettledLocation();
	TestEqual(TEXT("Turned 90 degrees"), Waypoint->GetActorRotation().Yaw, 90.);

	// Clamped to the limits (layout files and the layout agent pass any number)
	Waypoint->SetArrivalArea(-1.f, 1000.f);
	Waypoint->SetArrivalTolerance(0.f);
	TestTrue(TEXT("Area clamped"), Waypoint->despawnLength == 0.f && Waypoint->despawnWidth == ABaseWaypoint::MaxArrivalAreaSize);
	TestEqual(TEXT("Tolerance clamped"), Waypoint->arrivalTolerance, ABaseWaypoint::MinArrivalTolerance);

	// 4 m long, 0 wide: every spot is on its forward line, which is world Y
	Waypoint->SetArrivalArea(4.f, 0.f);
	const FRandomStream Random(42);
	bool bAlongForward = true;
	bool bSpread = false;
	for (int32 i = 0; i < 50; ++i) {
		const FVector Offset = Waypoint->GetRandomDespawnLocation(Random) - Centre;
		bAlongForward &= FMath::Abs(Offset.X) < 1. && FMath::Abs(Offset.Y) <= 200. + 1. && FMath::IsNearlyZero(Offset.Z);
		bSpread |= FMath::Abs(Offset.Y) > 50.;
	}
	TestTrue(TEXT("Spots turn with the waypoint's yaw"), bAlongForward);
	TestTrue(TEXT("... and spread over its length"), bSpread);

	// The tolerance is how close to its spot counts as arrived
	Waypoint->SetArrivalTolerance(0.4f);
	TestTrue(TEXT("Within the tolerance: arrived"), Waypoint->IsWithin(Centre + FVector(30, 0, 0), Centre));
	TestFalse(TEXT("Outside it: not yet"), Waypoint->IsWithin(Centre + FVector(50, 0, 0), Centre));
	Waypoint->SetArrivalTolerance(ABaseWaypoint::DefaultArrivalTolerance);

	// An agent's spot follows the waypoint: the same place in its area after a move and a turn, pulled into a smaller area
	const FTransform Before = Waypoint->GetSettledPose();
	Waypoint->SetArrivalArea(4.f, 2.f);
	const FVector Spot = Before.TransformPosition(FVector(150, -50, 0));	// 1.5 m forward, 0.5 m to its left
	Waypoint->SetActorLocationAndRotation(Centre + FVector(500, 0, 0), FRotator(0, 180, 0));
	Waypoint->Tick(ABaseWaypoint::SettleTime * 0.5f);
	Waypoint->Tick(ABaseWaypoint::SettleTime);
	TestTrue(TEXT("Settled at the new yaw"), FMath::IsNearlyEqual(FMath::Abs(Waypoint->GetSettledPose().Rotator().Yaw), 180., 1e-3));
	TestTrue(TEXT("Spot keeps its place in the area"), Waypoint->FollowSpot(Spot, Before)
		.Equals(Waypoint->GetSettledPose().TransformPosition(FVector(150, -50, 0)), 0.1));
	Waypoint->SetArrivalArea(1.f, 0.f);
	TestTrue(TEXT("Pulled into a smaller area"), Waypoint->FollowSpot(Spot, Before)
		.Equals(Waypoint->GetSettledPose().TransformPosition(FVector(50, 0, 0)), 0.1));
	Waypoint->SetActorLocationAndRotation(Centre, FRotator(0, 90, 0));

	// Undo / copy / replay photo: read, put back, and through a replay file (older files keep the defaults)
	Waypoint->SetArrivalArea(3.f, 2.f);
	Waypoint->SetArrivalTolerance(0.7f);
	FLayoutObjectState Photo;
	Photo.Refresh(*Waypoint);
	TestTrue(TEXT("Photo has them"), Photo.ArrivalArea == FVector2D(3., 2.) && Photo.ArrivalTolerance == 0.7f);
	Waypoint->SetArrivalArea(1.f, 1.f);
	Waypoint->SetArrivalTolerance(0.2f);
	TestTrue(TEXT("A change shows in the photo"), Photo.Refresh(*Waypoint));
	Photo.ArrivalArea = FVector2D(3., 2.);
	Photo.ArrivalTolerance = 0.7f;
	Photo.ApplyTo(*Waypoint);
	TestTrue(TEXT("Undo puts them back"), Waypoint->despawnLength == 3.f && Waypoint->despawnWidth == 2.f && Waypoint->arrivalTolerance == 0.7f);

	auto RoundTrip = [&Photo](int32 FileVersion) {
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		FLayoutObjectState Saved = Photo;
		Saved.Serialize(Writer, FileVersion);
		FMemoryReader Reader(Bytes);
		FLayoutObjectState Read;
		Read.Serialize(Reader, FileVersion);
		return Read;
	};
	const FLayoutObjectState Current = RoundTrip(FLayoutReplayTrack::Version);
	TestTrue(TEXT("Replay file keeps them"), Current.ArrivalArea == FVector2D(3., 2.) && Current.ArrivalTolerance == 0.7f);
	const FLayoutObjectState Old = RoundTrip(2);
	TestTrue(TEXT("Format 2 file: defaults"), Old.ArrivalArea == FVector2D(1., 1.) && Old.ArrivalTolerance == 0.2f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushWalkProgress, "CrowdCrush.Waypoints.WalkProgress", CC_TEST_FLAGS)
bool FCrowdCrushWalkProgress::RunTest(const FString& Parameters) {
	const float Barely = FWalkToDestinationTask::MinProgress - 1.f;
	const float Walking = FWalkToDestinationTask::MinProgress + 1.f;
	int32 Stuck = 0;

	TestTrue(TEXT("Moving: keep walking"), FWalkToDestinationTask::DecideProgress(Walking, false, Stuck) == EWalkProgress::KeepWalking);
	TestEqual(TEXT("No stuck checks while moving"), Stuck, 0);

	// Slow dense flow far from the waypoint: one or two slow seconds aren't stuck
	for (int32 i = 1; i < FWalkToDestinationTask::StuckChecksNeeded; ++i) {
		TestTrue(TEXT("Barely moving, not for long yet"), FWalkToDestinationTask::DecideProgress(Barely, false, Stuck) == EWalkProgress::KeepWalking);
	}
	TestTrue(TEXT("Barely moving for several checks: stuck"), FWalkToDestinationTask::DecideProgress(Barely, false, Stuck) == EWalkProgress::Stuck);

	// Progress in between starts the count again
	Stuck = 0;
	FWalkToDestinationTask::DecideProgress(Barely, false, Stuck);
	FWalkToDestinationTask::DecideProgress(Walking, false, Stuck);
	TestEqual(TEXT("Moving resets the count"), Stuck, 0);

	// Near the waypoint, blocked by the crowd there: arrived straight away
	Stuck = 0;
	TestTrue(TEXT("Blocked near the waypoint: arrived"), FWalkToDestinationTask::DecideProgress(Barely, true, Stuck) == EWalkProgress::ArrivedInCrowd);
	TestTrue(TEXT("Moving near the waypoint: keep walking"), FWalkToDestinationTask::DecideProgress(Walking, true, Stuck) == EWalkProgress::KeepWalking);
	// Waiting to get on an escalator: given more checks, but stuck in the end
	Stuck = 0;
	for (int32 i = 0; i < 14; ++i) FWalkToDestinationTask::DecideProgress(Barely, false, Stuck, 15);
	TestTrue(TEXT("Waiting for a belt: not stuck after 14 checks"), Stuck == 14);
	TestTrue(TEXT("... but after 15"), FWalkToDestinationTask::DecideProgress(Barely, false, Stuck, 15) == EWalkProgress::Stuck);
	return true;
}

// A navmesh at Z = 0 with a hole for an obstacle between X = 0 and HoleEnd (a 10 cm barrier with the 40 cm agent radius
// cut out on both sides is 90 cm). Project and Raycast behave like the engine's: 2D-nearest point within the extent, and a
// straight walk that stops where it leaves the navmesh (at its start, when it starts off it)
namespace CrowdGroundTest {
	struct FFakeNavmesh {
		double HoleEnd{ 90. };

		bool IsOn(const FVector& Point) const { return Point.X <= 0. || Point.X >= HoleEnd; }

		bool Project(const FVector& Point, const FVector& Extent, FVector& Out) const {
			if (FMath::Abs(Point.Z) > Extent.Z) return false;
			FVector Nearest{ Point.X, Point.Y, 0. };
			if (!IsOn(Point)) Nearest.X = Point.X < HoleEnd - Point.X ? 0. : HoleEnd;
			if (FMath::Abs(Nearest.X - Point.X) > Extent.X) return false;
			Out = Nearest;
			return true;
		}

		bool Raycast(const FVector& From, const FVector& To, FVector& Hit) const {
			if (!IsOn(From)) { Hit = From; return true; }
			const double Edge{ From.X <= 0. ? 0. : HoleEnd };
			const bool bCrosses{ From.X <= 0. ? To.X > 0. : To.X < HoleEnd };
			if (!bCrosses) { Hit = To; return false; }
			const double T{ (Edge - From.X) / (To.X - From.X) };
			Hit = From + (To - From) * T;
			return true;
		}
	};

	FCrowdGroundStep Step(const FFakeNavmesh& Navmesh, FCrowdGroundFragment& Ground, const FVector& Location, float DeltaTime = 0.02f) {
		const auto Project = [&Navmesh](const FVector& P, const FVector& E, FVector& O) { return Navmesh.Project(P, E, O); };
		const auto Raycast = [&Navmesh](const FVector& F, const FVector& T, FVector& H) { return Navmesh.Raycast(F, T, H); };
		return StepCrowdGround(Ground, Location, DeltaTime, FCrowdGroundLimits{}, FCrowdGroundQueries{ Project, Raycast });
	}

	FCrowdGroundFragment GroundAt(const FVector& Location) {
		FCrowdGroundFragment Ground;
		Ground.LastGround = Location;
		Ground.bHasGround = true;
		return Ground;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushGroundStaysOnNavmesh, "CrowdCrush.Agents.GroundStaysOnNavmesh", CC_TEST_FLAGS)
bool FCrowdCrushGroundStaysOnNavmesh::RunTest(const FString& Parameters) {
	using namespace CrowdGroundTest;
	const FFakeNavmesh Barrier;

	// First contact: found around the engine's height, within GroundSearchHeight
	FCrowdGroundFragment Fresh;
	FCrowdGroundStep Result{ Step(Barrier, Fresh, FVector(-100., 0., 200.)) };
	TestTrue(TEXT("First contact: put on the navmesh"), Result.bMove && Result.Location.Equals(FVector(-100., 0., 0.)));
	TestTrue(TEXT("First contact: ground known"), Fresh.bHasGround);
	FCrowdGroundFragment NoGround;
	TestFalse(TEXT("No navmesh in reach: left alone"), Step(Barrier, NoGround, FVector(-100., 0., 1000.)).bMove);

	// On the navmesh: only the height changes, nothing heads out
	FCrowdGroundFragment Walking{ GroundAt(FVector(-100., 0., 0.)) };
	Result = Step(Barrier, Walking, FVector(-90., 5., 30.));
	TestTrue(TEXT("On the navmesh: height set, X and Y kept"), Result.Location.Equals(FVector(-90., 5., 0.)));
	TestTrue(TEXT("On the navmesh: no outward direction"), Result.Out.IsZero());

	// Pushed a few cm into the barrier: back to its edge, heading out along +X
	FCrowdGroundFragment Pushed{ GroundAt(FVector(-5., 0., 0.)) };
	Result = Step(Barrier, Pushed, FVector(10., 20., 0.));
	TestTrue(TEXT("Into a wall: back to the nearest edge, sliding along it"), Result.Location.Equals(FVector(0., 20., 0.), 0.2) && Result.Location.X < 0.);
	TestTrue(TEXT("Into a wall: out along +X"), Result.Out.Equals(FVector(1., 0., 0.)));

	// Pushed past the middle of the barrier's hole: the nearest edge is the far side, so it goes back where it left
	FCrowdGroundFragment ThroughBarrier{ GroundAt(FVector(-5., 0., 0.)) };
	Result = Step(Barrier, ThroughBarrier, FVector(50., 0., 0.));
	TestTrue(TEXT("Past the middle of a thin barrier: stays on its own side"), Result.Location.X <= 0. && Result.Location.X > -6.);

	// A wall placed on a standing agent: its last ground is off the navmesh now, so the nearest edge is the way out
	const FFakeNavmesh WideWall{ 200. };
	FCrowdGroundFragment Buried{ GroundAt(FVector(60., 0., 0.)) };
	Result = Step(WideWall, Buried, FVector(60., 0., 0.));
	TestTrue(TEXT("Wall placed on the agent: out to the nearest edge, just inside it"), Result.Location.Equals(FVector(0., 0., 0.), 0.2) && Result.Location.X < 0.);

	// Deeper in than MaxPullBack: held where it is until LostGroundTimeout, then its ground is looked for from scratch
	const FFakeNavmesh HugeBox{ 400. };
	FCrowdGroundFragment Lost{ GroundAt(FVector(200., 0., 0.)) };
	Result = Step(HugeBox, Lost, FVector(200., 0., 0.), 0.3f);
	TestTrue(TEXT("Too far in: held"), Result.bMove && Result.Location.Equals(FVector(200., 0., 0.)));
	TestTrue(TEXT("Too far in, briefly: ground still known"), Lost.bHasGround);
	Step(HugeBox, Lost, FVector(200., 0., 0.), 0.3f);
	TestFalse(TEXT("Too far in for long: ground looked for again"), Lost.bHasGround);

	// The floor moved down more than StepSearchHeight: not found from last frame's height (nor a wall top above it)
	FCrowdGroundFragment Lowered{ GroundAt(FVector(-100., 0., 100.)) };
	Result = Step(Barrier, Lowered, FVector(-100., 0., 100.));
	TestTrue(TEXT("Floor moved down: held at its old height for now"), Result.Location.Equals(FVector(-100., 0., 100.)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushGroundOutwardVelocity, "CrowdCrush.Agents.GroundOutwardVelocity", CC_TEST_FLAGS)
bool FCrowdCrushGroundOutwardVelocity::RunTest(const FString& Parameters) {
	FVector IntoWall{ 100., 50., 0. };
	RemoveOutwardVelocity(IntoWall, FVector(1., 0., 0.));
	TestTrue(TEXT("Heading into the wall: that part removed, sliding kept"), IntoWall.Equals(FVector(0., 50., 0.)));

	FVector AwayFromWall{ -100., 50., 0. };
	RemoveOutwardVelocity(AwayFromWall, FVector(1., 0., 0.));
	TestTrue(TEXT("Heading back in: kept"), AwayFromWall.Equals(FVector(-100., 50., 0.)));

	FVector NotPulledBack{ 100., 50., 0. };
	RemoveOutwardVelocity(NotPulledBack, FVector::ZeroVector);
	TestTrue(TEXT("Not pulled back: unchanged"), NotPulledBack.Equals(FVector(100., 50., 0.)));
	return true;
}

// An agent standing where its ground was found keeps it without a navmesh query; anything else asks again
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushGroundKeptStanding, "CrowdCrush.Agents.GroundKeptStanding", CC_TEST_FLAGS)
bool FCrowdCrushGroundKeptStanding::RunTest(const FString& Parameters) {
	FCrowdGroundFragment Ground;
	Ground.LastGround = FVector(100., 200., 50.);
	Ground.bHasGround = true;
	Ground.GroundNavGeneration = 3;
	TestTrue(TEXT("Still there, same navmesh: kept"), CanKeepCrowdGround(Ground, FVector(100., 200., 50.), 3));
	TestTrue(TEXT("Only its height pulled off (height smoothing): kept"), CanKeepCrowdGround(Ground, FVector(100., 200., 80.), 3));
	TestFalse(TEXT("Moved (walked, pushed, carried): asks"), CanKeepCrowdGround(Ground, FVector(101., 200., 50.), 3));
	TestFalse(TEXT("The navmesh was rebuilt: asks"), CanKeepCrowdGround(Ground, FVector(100., 200., 50.), 4));
	Ground.LostTime = 0.5f;
	TestFalse(TEXT("Held off the navmesh (lost): asks"), CanKeepCrowdGround(Ground, FVector(100., 200., 50.), 3));
	RecordCrowdGroundGeneration(Ground, 3);
	TestEqual(TEXT("Held off the navmesh: no navmesh recorded"), Ground.GroundNavGeneration, int32(INDEX_NONE));
	Ground.LostTime = 0.f;
	RecordCrowdGroundGeneration(Ground, 3);
	TestEqual(TEXT("Found on it: that navmesh recorded"), Ground.GroundNavGeneration, 3);
	TestFalse(TEXT("Navmesh unknown (no waypoint subsystem): asks"), CanKeepCrowdGround(Ground, FVector(100., 200., 50.), INDEX_NONE));
	Ground.GroundNavGeneration = INDEX_NONE;
	TestFalse(TEXT("... even with none recorded"), CanKeepCrowdGround(Ground, FVector(100., 200., 50.), INDEX_NONE));
	Ground.GroundNavGeneration = 3;
	Ground.bHasGround = false;
	TestFalse(TEXT("No ground yet: asks"), CanKeepCrowdGround(Ground, FVector(100., 200., 50.), 3));
	return true;
}

// The per-agent zone lookups skip zones an agent can't be in on their box: never one it is in
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushZoneBounds, "CrowdCrush.Zones.Bounds", CC_TEST_FLAGS)
bool FCrowdCrushZoneBounds::RunTest(const FString& Parameters) {
	FCrowdZone Zone;
	TestFalse(TEXT("Not built: nothing in it"), Zone.MayContain(FVector::ZeroVector, 0., 100.));
	// A ramp from (0,0,0) to (1000,0,500), 200 cm wide
	Zone.BuiltCentreLine = { FVector(0., 0., 0.), FVector(1000., 0., 500.) };
	Zone.BuiltWidth = 200.f;
	Zone.BuiltBounds = FCrowdZone::BoundsOf(Zone.BuiltCentreLine, Zone.BuiltWidth);
	const double Floor{ 100. };
	// Every point the precise test counts as in it is in its box
	int32 Missed{};
	for (double X{ 10. }; X < 1000.; X += 37.) {
		for (double Y{ -99. }; Y <= 99.; Y += 33.) {
			for (double DZ{ -99. }; DZ <= 99.; DZ += 49.5) {
				const FVector Point{ X, Y, X * 0.5 + DZ };
				if (CrowdLaneRouting::IsInZone(Zone.BuiltCentreLine, Zone.BuiltWidth, Point, Floor) && !Zone.MayContain(Point, 0., Floor)) ++Missed;
			}
		}
	}
	TestEqual(TEXT("No point in the zone outside its box"), Missed, 0);
	TestFalse(TEXT("Beside it, past its width: out"), Zone.MayContain(FVector(500., 150., 250.), 0., Floor));
	TestTrue(TEXT("... in with the reach asked for"), Zone.MayContain(FVector(500., 150., 250.), 60., Floor));
	TestFalse(TEXT("A floor below: out"), Zone.MayContain(FVector(500., 0., -400.), 0., Floor));
	return true;
}

// The collision solve with walls given directly (the processor fetches them from the navmesh)
namespace CrowdCollisionTest {
	FCrowdWall WallFrom(double X0, double Y0, double X1, double Y1) {
		FCrowdWall Wall;
		Wall.Start = FVector2D(X0, Y0);
		Wall.End = FVector2D(X1, Y1);
		return Wall;
	}

	// The navmesh edge at X = 0 (floor at X < 0), and a corridor's edges at Y = +-60 (120 cm of navmesh: a 2 m corridor
	// less the 40 cm agent radius each side)
	const TArray<FCrowdWall> WallAtZero{ WallFrom(0., -100000., 0., 100000.) };
	const TArray<FCrowdWall> Corridor{ WallFrom(-100000., 60., 100000., 60.), WallFrom(-100000., -60., 100000., -60.) };

	FCrowdBody BodyAt(double X, double Y, TConstArrayView<FCrowdWall> Walls = {}, float Radius = 25.f) {
		FCrowdBody Body;
		Body.Location = FVector(X, Y, 0.);
		Body.Radius = Radius;
		Body.Walls = Walls;
		Body.Previous = Body.Location;
		return Body;
	}

	TArray<TPair<int32, int32>> AllPairs(int32 Num) {
		TArray<TPair<int32, int32>> Pairs;
		for (int32 i = 0; i < Num; ++i) for (int32 j = i + 1; j < Num; ++j) Pairs.Emplace(i, j);
		return Pairs;
	}

	double Solve(TArray<FCrowdBody>& Bodies, int32 Frames = 1) {
		const TArray<TPair<int32, int32>> Pairs = AllPairs(Bodies.Num());
		double Deepest = 0.;
		for (int32 Frame = 0; Frame < Frames; ++Frame) {
			// Last frame's end is this frame's start (nothing walks here)
			for (FCrowdBody& Body : Bodies) Body.Previous = Body.Location;
			Deepest = SolveCrowdCollisions(Bodies, Pairs, MakeCrowdNeighbours(Bodies.Num(), Pairs), FCrowdCollisionLimits{});
		}
		return Deepest;
	}

	double WorstOverlap(const TArray<FCrowdBody>& Bodies) {
		double Worst = 0.;
		for (int32 i = 0; i < Bodies.Num(); ++i) for (int32 j = i + 1; j < Bodies.Num(); ++j) {
			const double Gap = FVector::Dist2D(Bodies[i].Location, Bodies[j].Location) - (Bodies[i].Radius + Bodies[j].Radius);
			Worst = FMath::Max(Worst, -Gap);
		}
		return Worst;
	}

	bool AllOnFloor(const TArray<FCrowdBody>& Bodies) {
		for (const FCrowdBody& Body : Bodies) if (Body.Location.X > 0.) return false;
		return true;
	}

	bool AllInCorridor(const TArray<FCrowdBody>& Bodies) {
		for (const FCrowdBody& Body : Bodies) if (FMath::Abs(Body.Location.Y) > 60.) return false;
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushMoveInsideWalls, "CrowdCrush.Agents.MoveInsideWalls", CC_TEST_FLAGS)
bool FCrowdCrushMoveInsideWalls::RunTest(const FString& Parameters) {
	using namespace CrowdCollisionTest;
	bool bHit = false;

	FVector End = MoveInsideCrowdWalls(FVector(-50., 0., 7.), FVector(-20., 10., 7.), WallAtZero, bHit);
	TestTrue(TEXT("Clear of the wall: moved all the way, height kept"), !bHit && End.Equals(FVector(-20., 10., 7.)));

	End = MoveInsideCrowdWalls(FVector(-10., 0., 0.), FVector(20., 30., 0.), WallAtZero, bHit);
	TestTrue(TEXT("Into the wall: stopped at it"), bHit && End.X <= 0. && End.X > -0.1);
	TestTrue(TEXT("Into the wall: slid along it for the rest"), FMath::IsNearlyEqual(End.Y, 30., 0.1));

	End = MoveInsideCrowdWalls(FVector(-0.05, 0., 0.), FVector(-30., 0., 0.), WallAtZero, bHit);
	TestTrue(TEXT("Away from the wall it stands at: free"), !bHit && End.Equals(FVector(-30., 0., 0.)));

	End = MoveInsideCrowdWalls(FVector(0., 0., 0.), FVector(-30., 5., 0.), WallAtZero, bHit);
	TestTrue(TEXT("Exactly on the wall's line (put there by the navmesh), moving in: free"), !bHit && End.Equals(FVector(-30., 5., 0.)));

	// A corner (walls at X = 0 and Y = 0, floor at X < 0, Y < 0): stopped in it, never through either wall
	const TArray<FCrowdWall> Corner{ WallFrom(0., -1000., 0., 0.), WallFrom(-1000., 0., 0., 0.) };
	End = MoveInsideCrowdWalls(FVector(-10., -10., 0.), FVector(30., 40., 0.), Corner, bHit);
	TestTrue(TEXT("Into a corner: stays in it"), bHit && End.X <= 0. && End.Y <= 0.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCollisionSolve, "CrowdCrush.Agents.CollisionWallsAndBodies", CC_TEST_FLAGS)
bool FCrowdCrushCollisionSolve::RunTest(const FString& Parameters) {
	using namespace CrowdCollisionTest;

	// Open floor: an overlapping pair ends touching, pushed half each
	TArray<FCrowdBody> Open{ BodyAt(-300., 0.), BodyAt(-280., 0.) };
	Solve(Open);
	TestTrue(TEXT("Open floor: apart"), WorstOverlap(Open) <= 0.5);
	TestTrue(TEXT("Open floor: both moved"), Open[0].Location.X < -300. && Open[1].Location.X > -280.);

	// Against the wall: the agent at the wall stays on the floor, the one pushing it takes the push
	TArray<FCrowdBody> AtWall{ BodyAt(-5., 0., WallAtZero), BodyAt(-30., 0., WallAtZero) };
	Solve(AtWall);
	TestTrue(TEXT("At the wall: nobody pushed into it"), AllOnFloor(AtWall));
	TestTrue(TEXT("At the wall: apart"), WorstOverlap(AtWall) <= 0.5);
	TestTrue(TEXT("At the wall: the agent against it is pinned"), AtWall[0].bPinned && !AtWall[1].bPinned);

	// A queue pressed against the wall (5 cm into each other, so the last one has to move back 35 cm, within a frame's
	// MaxTravelPerFrame): resolved within a few frames (the front one has room to move, so the pushes spread both ways)
	TArray<FCrowdBody> Queue;
	for (int32 i = 0; i < 8; ++i) Queue.Add(BodyAt(-5. - i * 45., 0., WallAtZero));
	Solve(Queue, 3);
	TestTrue(TEXT("Queue at the wall: nobody pushed into it"), AllOnFloor(Queue));
	TestTrue(FString::Printf(TEXT("Queue at the wall: apart (worst %.2f cm)"), WorstOverlap(Queue)), WorstOverlap(Queue) <= 0.5);

	// A packed cluster at the wall (room to spread away from it): the wall holds every frame, overlaps go
	TArray<FCrowdBody> Cluster;
	for (int32 i = 0; i < 20; ++i) Cluster.Add(BodyAt(-5. - (i % 4) * 20., (i / 4) * 20. - 40., WallAtZero));
	bool bWallHeld = true;
	for (int32 Frame = 0; Frame < 30; ++Frame) {
		Solve(Cluster);
		bWallHeld &= AllOnFloor(Cluster);
	}
	TestTrue(TEXT("Cluster at the wall: nobody pushed into it, every frame"), bWallHeld);
	TestTrue(FString::Printf(TEXT("Cluster at the wall: apart (worst %.2f cm)"), WorstOverlap(Cluster)), WorstOverlap(Cluster) <= 0.5);

	// Not moved: started outside its walls, or its walls aren't known yet. The other one takes the whole push
	TArray<FCrowdBody> Stuck{ BodyAt(-100., 0.), BodyAt(-120., 0.) };
	Stuck[0].bImmovable = true;
	Solve(Stuck, 3);
	TestTrue(TEXT("Immovable agent: not moved"), Stuck[0].Location.Equals(FVector(-100., 0., 0.)));
	TestTrue(TEXT("Immovable agent: the other one moved away"), WorstOverlap(Stuck) <= 0.5);

	// One frame never moves an agent more than MaxTravelPerFrame
	TArray<FCrowdBody> OnTop{ BodyAt(-500., 0., {}, 200.f), BodyAt(-500.5, 0., {}, 200.f) };
	Solve(OnTop);
	const double Limit = FCrowdCollisionLimits{}.MaxTravelPerFrame + 0.01;
	TestTrue(TEXT("Deep overlap: no agent moved more than MaxTravelPerFrame"),
		FVector::Dist2D(OnTop[0].Location, FVector(-500., 0., 0.)) <= Limit && FVector::Dist2D(OnTop[1].Location, FVector(-500.5, 0., 0.)) <= Limit);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCollisionCorridor, "CrowdCrush.Agents.CollisionCorridorStream", CC_TEST_FLAGS)
bool FCrowdCrushCollisionCorridor::RunTest(const FString& Parameters) {
	using namespace CrowdCollisionTest;

	// A stream walking down a 2 m corridor into a closed exit (a wall across it at X = 25), two abreast. As in the game,
	// each agent walks with its own velocity, speeding up towards 4 cm a frame (2.4 m/s at 60 fps), and the processor
	// takes away the part of its velocity heading into a push back
	TArray<FCrowdWall> ClosedCorridor = Corridor;
	ClosedCorridor.Add(WallFrom(25., -60., 25., 60.));
	TArray<FCrowdBody> Stream;
	TArray<FVector> Velocities;
	for (int32 i = 0; i < 40; ++i) {
		Stream.Add(BodyAt(-i * 30., (i % 2) ? 25. : -25., ClosedCorridor));
		Velocities.Add(FVector(4., 0., 0.));
	}

	const TArray<TPair<int32, int32>> Pairs = AllPairs(Stream.Num());
	bool bInCorridor = true;
	double WorstOnceQueued = 0.;
	for (int32 Frame = 0; Frame < 300; ++Frame) {
		for (int32 i = 0; i < Stream.Num(); ++i) {
			Stream[i].Previous = Stream[i].Location;
			Velocities[i].X = FMath::Min(Velocities[i].X + 0.5, 4.);
			Stream[i].Location += Velocities[i];
			// The engine's movement doesn't stop at walls: the exit stops it (UCrowdGroundProcessor's job in the game)
			Stream[i].Location.X = FMath::Min(Stream[i].Location.X, 24.9);
		}
		SolveCrowdCollisions(Stream, Pairs, MakeCrowdNeighbours(Stream.Num(), Pairs), FCrowdCollisionLimits{});
		for (int32 i = 0; i < Stream.Num(); ++i) {
			RespondToCrowdPush(Velocities[i], Stream[i].Pushed);
		}
		bInCorridor &= AllInCorridor(Stream);
		for (const FCrowdBody& Body : Stream) bInCorridor &= Body.Location.X < 25.;
		WorstOnceQueued = FMath::Max(WorstOnceQueued, WorstOverlap(Stream));
	}
	TestTrue(TEXT("Stream: nobody pushed through the corridor walls or the closed exit, every frame"), bInCorridor);
	TestTrue(FString::Printf(TEXT("Stream: nobody inside anyone, ever (worst %.3f cm)"), WorstOnceQueued), WorstOnceQueued <= 0.001);
	int32 AtExit = 0;
	for (const FCrowdBody& Body : Stream) if (Body.Location.X > -100.) ++AtExit;
	TestTrue(FString::Printf(TEXT("Stream: still walks up to the exit (%d near it)"), AtExit), AtExit >= 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCollisionHeadOn, "CrowdCrush.Agents.CollisionHeadOn", CC_TEST_FLAGS)
bool FCrowdCrushCollisionHeadOn::RunTest(const FString& Parameters) {
	using namespace CrowdCollisionTest;

	// Two groups walking straight at each other on one line (the hardest case: nothing to lean on): they have to step
	// round each other and get through, not stop dead. Each walks towards its goal, speeding up to 3 cm a frame, and its
	// velocity answers pushes as in the processor (RespondToCrowdPush)
	TArray<FCrowdBody> Walkers;
	TArray<FVector> Goals, Velocities;
	for (int32 i = 0; i < 6; ++i) {
		Walkers.Add(BodyAt(-300. - i * 60., 0.));
		Goals.Add(FVector(1500., 0., 0.));
		Walkers.Add(BodyAt(300. + i * 60., 0.));
		Goals.Add(FVector(-1500., 0., 0.));
	}
	Velocities.Init(FVector::ZeroVector, Walkers.Num());

	const TArray<TPair<int32, int32>> Pairs = AllPairs(Walkers.Num());
	double Worst = 0.;
	for (int32 Frame = 0; Frame < 600; ++Frame) {
		for (int32 i = 0; i < Walkers.Num(); ++i) {
			Walkers[i].Previous = Walkers[i].Location;
			Velocities[i] = (Velocities[i] + (Goals[i] - Walkers[i].Location).GetSafeNormal2D() * 0.5).GetClampedToMaxSize2D(3.);
			Walkers[i].Location += Velocities[i];
		}
		SolveCrowdCollisions(Walkers, Pairs, MakeCrowdNeighbours(Walkers.Num(), Pairs), FCrowdCollisionLimits{});
		for (int32 i = 0; i < Walkers.Num(); ++i) RespondToCrowdPush(Velocities[i], Walkers[i].Pushed);
		Worst = FMath::Max(Worst, WorstOverlap(Walkers));
	}

	// Through: every walker past where the other group started
	int32 Through = 0;
	for (int32 i = 0; i < Walkers.Num(); ++i) {
		if (Goals[i].X > 0. ? Walkers[i].Location.X > 700. : Walkers[i].Location.X < -700.) ++Through;
	}
	TestTrue(FString::Printf(TEXT("Head on: everyone got through (%d of %d)"), Through, Walkers.Num()), Through == Walkers.Num());
	TestTrue(FString::Printf(TEXT("Head on: nobody inside anyone, ever (worst %.3f cm)"), Worst), Worst <= 0.001);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCollisionGantry, "CrowdCrush.Agents.CollisionGantry", CC_TEST_FLAGS)
bool FCrowdCrushCollisionGantry::RunTest(const FString& Parameters) {
	using namespace CrowdCollisionTest;

	// A crowd walking through a gantry: a wall across a 6 m hall at X = 0 with one gap (centres can pass within 45 cm of
	// its middle: a 1.7 m opening less the 40 cm agent radius each side). Each agent heads for the gap, then on to a goal
	// beyond it, speeding up to 3 cm a frame, its velocity answering pushes as in the processor. They must stream
	// through, not clog with nobody going
	const TArray<FCrowdWall> Gantry{
		WallFrom(-2000., 300., 0., 300.), WallFrom(-2000., -300., 0., -300.),
		WallFrom(0., 300., 0., 45.), WallFrom(0., -45., 0., -300.),
		WallFrom(0., 45., 2000., 45.), WallFrom(0., -45., 2000., -45.) };
	TArray<FCrowdBody> Crowd;
	TArray<FVector> Velocities;
	for (int32 Row = 0; Row < 6; ++Row) for (int32 Column = 0; Column < 8; ++Column) {
		Crowd.Add(BodyAt(-150. - Row * 60., -210. + Column * 60., Gantry));
		Velocities.Add(FVector::ZeroVector);
	}
	const FVector Gap(0., 0., 0.), Goal(1500., 0., 0.);

	const TArray<TPair<int32, int32>> Pairs = AllPairs(Crowd.Num());
	double Worst = 0.;
	int32 FirstThroughFrame = INDEX_NONE;
	constexpr int32 Frames = 1200;
	for (int32 Frame = 0; Frame < Frames; ++Frame) {
		for (int32 i = 0; i < Crowd.Num(); ++i) {
			Crowd[i].Previous = Crowd[i].Location;
			const FVector Aim = Crowd[i].Location.X < -20. ? Gap : Goal;
			Velocities[i] = (Velocities[i] + (Aim - Crowd[i].Location).GetSafeNormal2D() * 0.5).GetClampedToMaxSize2D(3.);
			// The engine's movement doesn't know the walls (UCrowdGroundProcessor's job in the game): keep it inside them
			bool bHitWall = false;
			Crowd[i].Location = MoveInsideCrowdWalls(Crowd[i].Location, Crowd[i].Location + Velocities[i], Gantry, bHitWall);
		}
		SolveCrowdCollisions(Crowd, Pairs, MakeCrowdNeighbours(Crowd.Num(), Pairs), FCrowdCollisionLimits{});
		for (int32 i = 0; i < Crowd.Num(); ++i) RespondToCrowdPush(Velocities[i], Crowd[i].Pushed);
		Worst = FMath::Max(Worst, WorstOverlap(Crowd));
		if (FirstThroughFrame == INDEX_NONE) {
			for (const FCrowdBody& Body : Crowd) if (Body.Location.X > 50.) FirstThroughFrame = Frame;
		}
	}

	int32 Through = 0;
	for (const FCrowdBody& Body : Crowd) if (Body.Location.X > 50.) ++Through;
	AddInfo(FString::Printf(TEXT("Gantry: %d of %d through in %d frames, the first after %d"), Through, Crowd.Num(), Frames, FirstThroughFrame));
	TestTrue(FString::Printf(TEXT("Gantry: the crowd streams through (%d of %d in 20 s)"), Through, Crowd.Num()), Through >= Crowd.Num() / 2);
	TestTrue(FString::Printf(TEXT("Gantry: nobody inside anyone, ever (worst %.3f cm)"), Worst), Worst <= 0.001);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushWallsState, "CrowdCrush.Agents.WallsState", CC_TEST_FLAGS)
bool FCrowdCrushWallsState::RunTest(const FString& Parameters) {
	const FCrowdCollisionLimits Limits;
	const float StepHeight = 45.f;
	auto StateAt = [&](const FCrowdGroundFragment& Ground, const FVector& Location, int32 Generation, bool bBuilding) {
		return GetCrowdWallsState(Ground, Location, Generation, bBuilding, Limits, StepHeight);
	};
	FCrowdGroundFragment Ground;
	TestTrue(TEXT("Never fetched: missing"), StateAt(Ground, FVector::ZeroVector, 3, false) == ECrowdWallsState::Missing);

	Ground.WallsNavGeneration = 3;
	Ground.WallsOrigin = FVector::ZeroVector;
	Ground.WallsRadius = 250.f;
	TestTrue(TEXT("Near where they were fetched: current"), StateAt(Ground, FVector(100., 0., 0.), 3, false) == ECrowdWallsState::Current);
	TestTrue(TEXT("Walked near the edge of the circle: missing"), StateAt(Ground, FVector(240., 0., 0.), 3, false) == ECrowdWallsState::Missing);
	TestTrue(TEXT("Navmesh rebuilt since: out of date, still usable"), StateAt(Ground, FVector(100., 0., 0.), 4, false) == ECrowdWallsState::OutOfDate);
	TestTrue(TEXT("Navmesh still rebuilding: current for now"), StateAt(Ground, FVector(100., 0., 0.), 4, true) == ECrowdWallsState::Current);
	TestTrue(TEXT("Another floor: missing"), StateAt(Ground, FVector(0., 0., 300.), 3, false) == ECrowdWallsState::Missing);
	Ground.WallsRadius = 125.f;
	TestTrue(TEXT("A smaller fetch (a busy navmesh) runs out sooner"), StateAt(Ground, FVector(110., 0., 0.), 3, false) == ECrowdWallsState::Missing);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCollisionCost, "CrowdCrush.Agents.CollisionCost", CC_TEST_FLAGS)
bool FCrowdCrushCollisionCost::RunTest(const FString& Parameters) {
	using namespace CrowdCollisionTest;

	// A crush forming: 2025 agents (bodies 50 cm across, 55 cm apart to start with) in a walled hall all walk to its
	// middle, as in play (speeding up to 4 cm a frame, losing the velocity heading into a push back). Neighbours as the
	// processor finds them: every pair that can meet this frame, from a fresh search each frame
	constexpr int32 Side = 45;
	constexpr double Low = -300., High = Side * 55. + 300.;
	const TArray<FCrowdWall> Hall{ WallFrom(Low, Low, High, Low), WallFrom(High, Low, High, High),
		WallFrom(High, High, Low, High), WallFrom(Low, High, Low, Low) };
	TArray<FCrowdBody> Crowd;
	TArray<FVector> Velocities;
	for (int32 Row = 0; Row < Side; ++Row) for (int32 Column = 0; Column < Side; ++Column) {
		Crowd.Add(BodyAt(Row * 55., Column * 55., Hall));
		Velocities.Add(FVector::ZeroVector);
	}
	const FVector Middle((Low + High) * 0.5, (Low + High) * 0.5, 0.);

	// Pairs in a coarse grid of cells (what the obstacle grid does in the processor)
	const FCrowdCollisionLimits Limits;
	const double Touch = 50. + Limits.NeighbourMargin, Meet = 50. + Limits.MeetMargin();
	auto FindPairs = [&](TArray<TPair<int32, int32>>& Pairs, TArray<TPair<int32, int32>>& MeetPairs) {
		Pairs.Reset();
		MeetPairs.Reset();
		TMap<FIntPoint, TArray<int32>> Cells;
		for (int32 i = 0; i < Crowd.Num(); ++i) Cells.FindOrAdd(FIntPoint(FMath::FloorToInt32(Crowd[i].Location.X / Meet), FMath::FloorToInt32(Crowd[i].Location.Y / Meet))).Add(i);
		for (int32 i = 0; i < Crowd.Num(); ++i) {
			const FIntPoint Cell(FMath::FloorToInt32(Crowd[i].Location.X / Meet), FMath::FloorToInt32(Crowd[i].Location.Y / Meet));
			for (int32 X = Cell.X - 1; X <= Cell.X + 1; ++X) for (int32 Y = Cell.Y - 1; Y <= Cell.Y + 1; ++Y) {
				if (const TArray<int32>* Others = Cells.Find(FIntPoint(X, Y))) for (const int32 j : *Others) {
					if (j <= i) continue;
					const double DistanceSquared = FVector::DistSquared2D(Crowd[i].Location, Crowd[j].Location);
					if (DistanceSquared > Meet * Meet) continue;
					MeetPairs.Emplace(i, j);
					if (DistanceSquared <= Touch * Touch) Pairs.Emplace(i, j);
				}
			}
		}
	};

	TArray<TPair<int32, int32>> Pairs, MeetPairs;
	bool bInHall = true;
	double Worst = 0., WorstFrameMs = 0., TotalMs = 0.;
	constexpr int32 Frames = 240;
	for (int32 Frame = 0; Frame < Frames; ++Frame) {
		for (int32 i = 0; i < Crowd.Num(); ++i) {
			Crowd[i].Previous = Crowd[i].Location;
			Velocities[i] = (Velocities[i] + (Middle - Crowd[i].Location).GetSafeNormal2D() * 0.5).GetClampedToMaxSize2D(4.);
			Crowd[i].Location += Velocities[i];
		}
		FindPairs(Pairs, MeetPairs);
		const double StartTime = FPlatformTime::Seconds();
		SolveCrowdCollisions(Crowd, Pairs, MakeCrowdNeighbours(Crowd.Num(), MeetPairs), FCrowdCollisionLimits{});
		const double FrameMs = (FPlatformTime::Seconds() - StartTime) * 1000.;
		WorstFrameMs = FMath::Max(WorstFrameMs, FrameMs);
		TotalMs += FrameMs;
		for (int32 i = 0; i < Crowd.Num(); ++i) RespondToCrowdPush(Velocities[i], Crowd[i].Pushed);

		for (const FCrowdBody& Body : Crowd) bInHall &= Body.Location.X > Low && Body.Location.X < High && Body.Location.Y > Low && Body.Location.Y < High;
		for (const TPair<int32, int32>& Pair : MeetPairs) {
			const double Gap = FVector::Dist2D(Crowd[Pair.Key].Location, Crowd[Pair.Value].Location) - 50.;
			Worst = FMath::Max(Worst, -Gap);
		}
	}
	TestTrue(TEXT("Crush: nobody through the walls, every frame"), bInHall);
	TestTrue(FString::Printf(TEXT("Crush: nobody inside anyone, every frame (worst %.3f cm)"), Worst), Worst <= 0.001);
	AddInfo(FString::Printf(TEXT("Solve of %d agents forming a crush: %.2f ms a frame on average, %.2f ms the worst frame (no navmesh queries)"),
		Crowd.Num(), TotalMs / Frames, WorstFrameMs));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushZonesRuntimeCorridor, "CrowdCrush.Zones.RuntimeCorridor", CC_TEST_FLAGS)
bool FCrowdCrushZonesRuntimeCorridor::RunTest(const FString& Parameters) {
	// Hybrid navigation: ZoneGraph lanes built, rebuilt and removed while the game runs, and a lane followed the way a
	// navmesh path is (UCrowdZoneSubsystem). Note: runs in the editor binary, so it can't show the .exe builds lanes too
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
	UZoneGraphSubsystem* ZoneGraph = TestWorld.World->GetSubsystem<UZoneGraphSubsystem>();
	if (!TestNotNull(TEXT("Zone subsystem"), Zones) || !TestNotNull(TEXT("ZoneGraph subsystem"), ZoneGraph)) return false;

	// A 3.8 m corridor (3 m of lanes inside the wall clearance), 10 m long with a bend: lanes about 75 cm wide, half each way
	const TArray<FVector> Line{ FVector(0., 0., 0.), FVector(1000., 0., 0.), FVector(1000., 1000., 0.) };
	const int32 Corridor = Zones->AddCorridor(Line, 380.f);
	TestTrue(TEXT("Corridor made"), Corridor != INDEX_NONE);
	TestTrue(TEXT("Too short a line: no corridor"), Zones->AddCorridor({ FVector::ZeroVector, FVector(0.5, 0., 0.) }, 300.f) == INDEX_NONE);
	Zones->ApplyChanges();
	const FZoneGraphStorage* Storage = Zones->GetStorage(Corridor);
	if (!TestNotNull(TEXT("Corridor has lanes"), Storage)) return false;

	int32 Forward = 0, Backward = 0;
	UCrowdZoneSubsystem::LaneCounts(380.f, Forward, Backward);
	TestEqual(TEXT("3.8 m: 2 lanes forward"), Forward, 2);
	TestEqual(TEXT("3.8 m: 2 lanes backward"), Backward, 2);
	UCrowdZoneSubsystem::LaneCounts(300.f, Forward, Backward);
	TestEqual(TEXT("3 m: lanes keep off the walls, so one each way"), Forward + Backward, 2);
	UCrowdZoneSubsystem::LaneCounts(380.f, Forward, Backward);
	TestEqual(TEXT("Built at runtime: one lane per lane of the profile"), Storage->Lanes.Num(), Forward + Backward);
	TestTrue(TEXT("Registered with ZoneGraph (queries and Mass see it)"), ZoneGraph->GetZoneGraphStorage(Storage->DataHandle) != nullptr);
	TestTrue(TEXT("The bend gives lanes more than their ends"), Storage->Lanes[0].GetNumPoints() >= 3);

	// Lanes run along the corridor, inside its width less the wall clearance; the first profile lane goes backward, on the
	// right of the line
	bool bAlongCorridor = Storage->LanePoints.Num() > 0;
	for (const FVector& Point : Storage->LanePoints) {
		bAlongCorridor &= FMath::Min(FMath::Abs(Point.Y), FMath::Abs(Point.X - 1000.)) <= 150. + 1.;
	}
	TestTrue(TEXT("Lane points within the corridor"), bAlongCorridor);
	const FZoneLaneData& FirstLane = Storage->Lanes[0];
	TestTrue(TEXT("Backward lane runs against the line (starts on the second leg)"), Storage->LanePoints[FirstLane.PointsBegin].Y > 500.);

	// A lane is followed like a navmesh path: as a corridor, cut into the short path the navmesh path follower steers along
	FCrowdLaneCrossing WholeLane;
	WholeLane.LaneIndex = 0;
	WholeLane.Entry = Storage->LanePoints[FirstLane.PointsBegin];
	WholeLane.ExitSegment = FirstLane.GetNumPoints() - 2;
	WholeLane.Exit = Storage->LanePoints[FirstLane.PointsEnd - 1];
	TSharedPtr<FNavCorridor> LaneCorridor = MakeShared<FNavCorridor>();
	CrowdLaneRouting::AppendLaneStretch(CrowdLaneRouting::StretchPortals(*Storage, WholeLane), *LaneCorridor);
	TestEqual(TEXT("Corridor has a portal per lane point"), LaneCorridor->Portals.Num(), FirstLane.GetNumPoints());
	const FNavCorridorPortal& Portal = LaneCorridor->Portals[0];
	TestTrue(TEXT("Portal sides a lane width apart"), FMath::IsNearlyEqual(FVector::Dist(Portal.Left, Portal.Right), double(UCrowdLaneSettings::Get().Layout.LaneWidth), 1.));
	FMassNavMeshShortPathFragment ShortPath;
	TestTrue(TEXT("The path follower's short path takes it"), ShortPath.RequestShortPath(LaneCorridor, 0, 0, 10.f) && ShortPath.NumPoints >= 2);

	// Moved 5 m sideways: rebuilt there, only this corridor (a rebuild re-registers its data, which changes its handle)
	const int32 Other = Zones->AddCorridor({ FVector(0., 5000., 0.), FVector(1000., 5000., 0.) }, 150.f);
	Zones->ApplyChanges();
	if (!TestNotNull(TEXT("Other corridor has lanes"), Zones->GetStorage(Other))) return false;
	const FZoneGraphDataHandle OtherHandle = Zones->GetStorage(Other)->DataHandle;
	const FZoneGraphDataHandle CorridorHandle = Storage->DataHandle;
	TArray<FVector> Moved = Line;
	for (FVector& Point : Moved) Point.Y += 500.;
	TestTrue(TEXT("Corridor moved"), Zones->UpdateCorridor(Corridor, Moved, 380.f));
	Zones->ApplyChanges();
	Storage = Zones->GetStorage(Corridor);
	if (!TestNotNull(TEXT("Moved corridor has lanes"), Storage)) return false;
	TestTrue(TEXT("Rebuilt (re-registered)"), Storage->DataHandle != CorridorHandle);
	TestTrue(TEXT("Still registered after the rebuild"), ZoneGraph->GetZoneGraphStorage(Storage->DataHandle) != nullptr);
	bool bMovedAlong = Storage->LanePoints.Num() > 0;
	for (const FVector& Point : Storage->LanePoints) bMovedAlong &= Point.Y >= 500. - 151.;
	TestTrue(TEXT("Lanes rebuilt where it moved to"), bMovedAlong);
	TestTrue(TEXT("The other corridor wasn't rebuilt"), Zones->GetStorage(Other)->DataHandle == OtherHandle);

	// Narrower: fewer lanes
	Zones->UpdateCorridor(Corridor, Moved, 150.f);
	Zones->ApplyChanges();
	if (!TestNotNull(TEXT("Narrowed corridor has lanes"), Zones->GetStorage(Corridor))) return false;
	TestEqual(TEXT("1.5 m corridor: one lane each way"), Zones->GetStorage(Corridor)->Lanes.Num(), 2);

	// Removed: gone from ZoneGraph once applied
	const FZoneGraphDataHandle Handle = Zones->GetStorage(Corridor)->DataHandle;
	Zones->RemoveZone(Corridor);
	TestNull(TEXT("Removed: no lanes"), Zones->GetStorage(Corridor));
	Zones->ApplyChanges();
	TestNull(TEXT("Removed: unregistered from ZoneGraph"), ZoneGraph->GetZoneGraphStorage(Handle));
	TestEqual(TEXT("The other corridor stays"), Zones->GetNumZones(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushZonesLaneCrossing, "CrowdCrush.Zones.LaneCrossing", CC_TEST_FLAGS)
bool FCrowdCrushZonesLaneCrossing::RunTest(const FString& Parameters) {
	// Hybrid routes: where a navmesh path runs along a corridor, it takes a lane going its way there (FindZoneHit,
	// CrowdLaneRouting::FindZoneRun + LanesForRun), joined and left at the points nearest the path, and the route's corridor
	// goes along that stretch of lane. BuildRoute (the navmesh around it) needs a navmesh: checked in PIE only
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
	// The lanes a path takes in the first zone it runs along (none if it runs along none, or none goes its way there)
	const auto FindLaneCrossings = [Zones](TConstArrayView<FVector> Path, TConstArrayView<int32> SkipZones, TArray<FCrowdLaneCrossing>& OutBestFirst) {
		FCrowdZoneHit Hit;
		OutBestFirst.Reset();
		if (Zones->FindZoneHit(Path, SkipZones, Hit)) OutBestFirst = MoveTemp(Hit.Lanes);
		return !OutBestFirst.IsEmpty();
	};
	// A straight 3.8 m corridor (two lanes each way) from X = 0 to X = 1000
	const TArray<FVector> Line{ FVector(0., 0., 0.), FVector(1000., 0., 0.) };
	const int32 Corridor = Zones->AddCorridor(Line, 380.f);
	Zones->ApplyChanges();
	const FZoneGraphStorage* StoragePtr = Zones->GetStorage(Corridor);
	if (!TestNotNull(TEXT("Corridor has lanes"), StoragePtr)) return false;
	const FZoneGraphStorage& Storage = *StoragePtr;

	// Walking through it along +X (from before it to beyond it)
	TArray<FCrowdLaneCrossing> Crossings;
	if (!TestTrue(TEXT("Along the corridor: takes a lane"), FindLaneCrossings({ FVector(-500., 20., 0.), FVector(1500., 20., 0.) }, {}, Crossings))) return false;
	const FCrowdLaneCrossing Crossing = Crossings[0];
	TestEqual(TEXT("In that corridor"), Crossing.ZoneId, Corridor);
	TestEqual(TEXT("Both lanes going its way are candidates"), Crossings.Num(), 2);
	const FZoneLaneData& Lane = Storage.Lanes[Crossing.LaneIndex];
	const FVector LaneWay = Storage.LanePoints[Lane.PointsEnd - 1] - Storage.LanePoints[Lane.PointsBegin];
	TestTrue(TEXT("A lane going its way"), LaneWay.X > 0.);
	// Right of +X is +Y (left-handed, Z up): walkers keep left, so +X lanes are at Y < 0, the nearest of them first
	TestTrue(TEXT("Keeps left"), Storage.LanePoints[Lane.PointsBegin].Y < 0.);
	TestTrue(TEXT("Nearest lane first"), FMath::Abs(Storage.LanePoints[Lane.PointsBegin].Y) < FMath::Abs(Storage.LanePoints[Storage.Lanes[Crossings[1].LaneIndex].PointsBegin].Y));
	TestTrue(TEXT("Joined where the path comes in, left where it goes out"), Crossing.Entry.X < 50. && Crossing.Exit.X > 950.);

	// The pure geometry gives the same, from the sampled path and the zone's line
	const TArray<FVector> Samples = CrowdLaneRouting::SamplePath({ FVector(-500., 20., 0.), FVector(1500., 20., 0.) });
	const FCrowdLaneLayoutTuning Layout;
	const FCrowdRouteTuning Routes;
	FCrowdZoneRun Run;
	TestTrue(TEXT("FindZoneRun and LanesForRun find the same lane"),
		CrowdLaneRouting::FindZoneRun(Samples, Line, 380.f, Routes.MinLaneStretch, Layout.FloorTolerance, Run)
		&& CrowdLaneRouting::LanesForRun(Run, Storage, Routes.MinLaneStretch)[0].LaneIndex == Crossing.LaneIndex);

	// Cutting across the corner of a narrow zone's mouth (a gantry beside the one it's going into) isn't running along it:
	// it goes 175 cm within the zone's width of its end, but under 20 cm along its line. Going through it is, from its mouth
	const TArray<FVector> Gantry{ FVector(0., 0., 0.), FVector(600., 0., 0.) };
	FCrowdZoneRun Clip;
	TestFalse(TEXT("Across a gantry's mouth corner: not along it"), CrowdLaneRouting::FindZoneRun(
		CrowdLaneRouting::SamplePath({ FVector(850., -200., 0.), FVector(400., 250., 0.) }), Gantry, 200.f, Routes.MinLaneStretch, Layout.FloorTolerance, Clip));
	TestTrue(TEXT("Through the gantry: along it, from its mouth"), CrowdLaneRouting::FindZoneRun(
		CrowdLaneRouting::SamplePath({ FVector(900., 20., 0.), FVector(-300., 20., 0.) }), Gantry, 200.f, Routes.MinLaneStretch, Layout.FloorTolerance, Clip)
		&& Clip.Direction == -1 && Clip.PathIn.X <= 600. && Clip.PathIn.X > 550.);

	// The route along it: the lane's stretch, in order, inside the corridor
	FNavCorridor Route;
	CrowdLaneRouting::AppendLaneStretch(CrowdLaneRouting::StretchPortals(Storage, Crossing), Route);
	bool bInOrder = Route.Portals.Num() >= 2;
	for (int32 i = 1; i < Route.Portals.Num(); ++i) bInOrder &= Route.Portals[i].Location.X > Route.Portals[i - 1].Location.X;
	TestTrue(TEXT("Route along the lane, in order"), bInOrder);
	TestTrue(TEXT("Route starts and ends where it joins and leaves the lane"),
		Route.Portals[0].Location.Equals(Crossing.Entry, 1.) && Route.Portals.Last().Location.Equals(Crossing.Exit, 1.));

	// The room a zone gives across a lane at its mouth: its half (two-way), or all of it (one-way); in cm along the lane's
	// right from the lane
	const double Usable = 190. - UCrowdLaneSettings::Get().Layout.WallClearance;
	const FVector LaneRight = CrowdLaneRouting::StretchRight(Storage, Crossing, false);
	const double LaneY = Crossing.Entry.Y;
	double RoomLeft = 0., RoomRight = 0.;
	CrowdLaneRouting::ZoneRoom(Line, Usable, true, Crossing.Entry, LaneRight, RoomLeft, RoomRight);
	TestTrue(TEXT("Two-way: its own half, up to the line"), LaneRight.Y > 0.99 && FMath::IsNearlyEqual(RoomLeft, -Usable - LaneY, 1.)
		&& FMath::IsNearlyEqual(RoomRight, -LaneY, 1.));
	double FullLeft = 0., FullRight = 0.;
	CrowdLaneRouting::ZoneRoom(Line, Usable, false, Crossing.Entry, LaneRight, FullLeft, FullRight);
	TestTrue(TEXT("One-way: all of it"), FMath::IsNearlyEqual(FullRight - FullLeft, 2. * Usable, 1.));

	// A plain lane (the default funnel): lane-wide portals on the lane
	const auto Width = [](const FNavCorridorPortal& Portal) { return FVector::Dist2D(Portal.Left, Portal.Right); };
	const TArray<FNavCorridorPortal> Plain = CrowdLaneRouting::StretchPortals(Storage, Crossing);
	TestTrue(TEXT("Plain: on the lane, lane-wide"), Plain[0].Location.Equals(Crossing.Entry, 1.) && FMath::IsNearlyEqual(Width(Plain[0]), double(UCrowdLaneSettings::Get().Layout.LaneWidth), 1.));

	// One agent's funnel: walked in across the mouth where it comes in, merging into the lane, out again where it goes; the
	// portals open round it, and the navmesh path's last point is widened to match
	FCrowdLaneFunnel Funnel;
	Funnel.MergeLength = 300.;
	Funnel.Entry = { RoomLeft, RoomRight, -60. };
	Funnel.Exit = { RoomLeft, RoomRight, 20. };
	const TArray<FNavCorridorPortal> Walk = CrowdLaneRouting::StretchPortals(Storage, Crossing, Funnel);
	TestTrue(TEXT("Walked in where it comes, across the mouth"), Walk[0].Location.Equals(Crossing.Entry + LaneRight * -60., 1.));
	TestEqual(TEXT("... with all the room there"), Width(Walk[0]), RoomRight - RoomLeft, 1.);
	const FNavCorridorPortal* Merged = Walk.FindByPredicate([&](const FNavCorridorPortal& Portal) {
		return FMath::IsNearlyEqual(Portal.Location.X - Crossing.Entry.X, Funnel.MergeLength, 1.); });
	// The path on the lane; its sides still the zone's room (only walls for avoidance: the lane's own edges, closer than an
	// agent's radius, had it brake every agent in a lane)
	TestTrue(TEXT("Merged into the lane after MergeLength, its sides still the zone's room"), Merged && FMath::IsNearlyEqual(Merged->Location.Y, LaneY, 1.)
		&& FMath::IsNearlyEqual(Width(*Merged), RoomRight - RoomLeft, 1.));
	TestTrue(TEXT("Walked out where it goes"), Walk.Last().Location.Equals(Crossing.Exit + LaneRight * 20., 1.));
	bool bInside = true;
	for (const FNavCorridorPortal& Portal : Walk) {
		bInside &= FVector::DotProduct(Portal.Location - Portal.Left, LaneRight) >= -0.1 && FVector::DotProduct(Portal.Right - Portal.Location, LaneRight) >= -0.1;
	}
	TestTrue(TEXT("Every portal round where it's walked"), bInside);
	FNavCorridor Funnelled;
	FNavCorridorPortal Arrival;
	Arrival.Location = Arrival.Left = Arrival.Right = Walk[0].Location + FVector(0., 0., 5.);
	Funnelled.Portals.Add(Arrival);
	CrowdLaneRouting::AppendLaneStretch(Walk, Funnelled);
	TestTrue(TEXT("The walk to it ends there, as wide"), Funnelled.Portals.Num() == Walk.Num() && FMath::IsNearlyEqual(Width(Funnelled.Portals[0]), Width(Walk[0]), 1.));

	// A short stretch: it opens to both ends, merging at its middle
	FCrowdLaneCrossing ShortCrossing = Crossing;
	ShortCrossing.Exit = Crossing.Entry + FVector(200., 0., 0.);
	ShortCrossing.ExitSegment = ShortCrossing.EntrySegment;
	const TArray<FNavCorridorPortal> ShortWalk = CrowdLaneRouting::StretchPortals(Storage, ShortCrossing, Funnel);
	TestTrue(TEXT("Short: on the lane only at its middle, the zone's room all along"), ShortWalk.Num() == 3
		&& FMath::IsNearlyEqual(ShortWalk[1].Location.Y, LaneY, 1.) && FMath::IsNearlyEqual(Width(ShortWalk[1]), RoomRight - RoomLeft, 1.)
		&& FMath::IsNearlyEqual(ShortWalk[1].Location.X - Crossing.Entry.X, 100., 1.));

	// Where agents got stuck: zones and lanes avoided for a while, forgotten after, a rebuilt zone's lanes dropped
	FCrowdStuckMemory Stuck;
	const FMassEntityHandle StuckAgent(7, 1);
	const FCrowdStuckTuning StuckTuning;
	Stuck.Remember(StuckAgent, { 4 }, { FCrowdLaneKey{ 4, 1 } }, 0., StuckTuning.StuckMemorySeconds);
	TestTrue(TEXT("Stuck: remembered"), Stuck.Find(StuckAgent, 10.) && Stuck.Find(StuckAgent, 10.)->Lanes.Num() == 1);
	TestNull(TEXT("... and forgotten after StuckMemorySeconds"), Stuck.Find(StuckAgent, StuckTuning.StuckMemorySeconds + 1.));
	Stuck.DropZone(4, false);
	TestTrue(TEXT("Zone rebuilt: its lanes forgotten, the zone still avoided"), Stuck.Find(StuckAgent, 10.) && Stuck.Find(StuckAgent, 10.)->Lanes.IsEmpty());
	Stuck.DropZone(4, true);
	TestNull(TEXT("Zone removed: nothing left to avoid"), Stuck.Find(StuckAgent, 10.));

	// The other way: a lane going the other way
	TArray<FCrowdLaneCrossing> Backs;
	if (!TestTrue(TEXT("Along it the other way: takes a lane"), FindLaneCrossings({ FVector(1500., 0., 0.), FVector(-500., 0., 0.) }, {}, Backs))) return false;
	const FZoneLaneData& BackLane = Storage.Lanes[Backs[0].LaneIndex];
	TestTrue(TEXT("A lane going the other way"), (Storage.LanePoints[BackLane.PointsEnd - 1] - Storage.LanePoints[BackLane.PointsBegin]).X < 0.);
	TestTrue(TEXT("Going -X keeps left too (Y > 0)"), Storage.LanePoints[BackLane.PointsBegin].Y > 0.);
	TestTrue(TEXT("Each way has its own lane"), Backs[0].LaneIndex != Crossing.LaneIndex);

	// Only crossing it (across, not along), or skipped: stays on the navmesh
	TestFalse(TEXT("Across the corridor: no lane"), FindLaneCrossings({ FVector(500., -500., 0.), FVector(500., 500., 0.) }, {}, Crossings));
	TestFalse(TEXT("On another floor: no lane"), FindLaneCrossings({ FVector(-500., 0., 400.), FVector(1500., 0., 400.) }, {}, Crossings));
	TestFalse(TEXT("A zone already used on this route: no lane"), FindLaneCrossings({ FVector(-500., 0., 0.), FVector(1500., 0., 0.) }, { Corridor }, Crossings));

	// Moved, routes keep the old line until the lanes are rebuilt with it (line and lanes change together)
	Zones->UpdateCorridor(Corridor, { FVector(0., 2000., 0.), FVector(1000., 2000., 0.) }, 380.f);
	TestTrue(TEXT("Before the rebuild: the old line and lanes"), FindLaneCrossings({ FVector(-500., 20., 0.), FVector(1500., 20., 0.) }, {}, Crossings));
	Zones->ApplyChanges();
	TestFalse(TEXT("After it: not there any more"), FindLaneCrossings({ FVector(-500., 20., 0.), FVector(1500., 20., 0.) }, {}, Crossings));
	TestTrue(TEXT("After it: at the new line"), FindLaneCrossings({ FVector(-500., 2000., 0.), FVector(1500., 2000., 0.) }, {}, Crossings));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushZonesLaneSpreading, "CrowdCrush.Zones.LaneSpreading", CC_TEST_FLAGS)
bool FCrowdCrushZonesLaneSpreading::RunTest(const FString& Parameters) {
	// Agents spread over the lanes going their way: a lane further from the path is taken once enough other agents are
	// heading into the nearer one (CrowdLaneRouting::LaneCost, weighed by the agent's FCrowdLanePreference)
	const FCrowdLaneChoiceTuning Choice;
	const FCrowdLanePreference Default = FCrowdLanePreference::Default();
	TestTrue(TEXT("Default: the settings' detour per agent"), Default.DetourOr(Choice.DetourPerAgent) == Choice.DetourPerAgent);
	const double LaneStep = 2. * Choice.DetourPerAgent;	// the next lane out: a lane width further at each end, for the default
	FCrowdLaneCrossing Inner, Outer;
	Inner.LaneIndex = 1;
	Inner.PathDistance = 75.;
	Outer.LaneIndex = 0;
	Outer.PathDistance = Inner.PathDistance + LaneStep;
	TMap<int32, int32> Loads;
	const auto LoadOf = [&Loads](const FCrowdLaneCrossing& Crossing) { return Loads.FindRef(Crossing.LaneIndex); };
	const auto First = [&](const FCrowdLanePreference& Preference) {
		TArray<FCrowdLaneCrossing> Crossings{ Inner, Outer };
		CrowdLaneRouting::SortByCost(Crossings, LoadOf, Preference, Choice);
		return Crossings[0].LaneIndex;
	};
	TestEqual(TEXT("Empty lanes: the nearest"), First(Default), Inner.LaneIndex);
	Loads.Add(Inner.LaneIndex, 2);
	TestEqual(TEXT("Two more in the nearest: a tie, the nearest kept"), First(Default), Inner.LaneIndex);
	Loads.Add(Inner.LaneIndex, 3);
	TestEqual(TEXT("Three more: the next lane out"), First(Default), Outer.LaneIndex);
	FCrowdLanePreference KeepsToItsLane;
	KeepsToItsLane.DetourPerAgent = 0.f;
	TestEqual(TEXT("An agent that doesn't mind crowds keeps to the nearest"), First(KeepsToItsLane), Inner.LaneIndex);
	// A lane it got stuck on a moment ago counts StuckLaneLoad agents more crowded for it (as PlanAlong adds it)
	Loads.Add(Inner.LaneIndex, FCrowdStuckTuning().StuckLaneLoad);
	TestEqual(TEXT("Stuck on the nearest a moment ago: the next lane out"), First(Default), Outer.LaneIndex);
	Loads.Remove(Inner.LaneIndex);

	// Going against a zone's flow, from Defiance: never at 0 (and by default); the more defiant, the shorter a way round
	// it takes instead
	const FCrowdFlowTuning Flow;
	FCrowdPersonality Personality;
	TestFalse(TEXT("Default: never against a flow"), Default.MayGoAgainstFlow() || FCrowdLanePreference::FromPersonality(Personality, Flow, FCrowdBeltTuning()).MayGoAgainstFlow());
	Personality.Defiance = 0.25f;
	const FCrowdLanePreference Bit = FCrowdLanePreference::FromPersonality(Personality, Flow, FCrowdBeltTuning());
	Personality.Defiance = 1.f;
	const FCrowdLanePreference Very = FCrowdLanePreference::FromPersonality(Personality, Flow, FCrowdBeltTuning());
	TestTrue(TEXT("Defiant: goes against a flow rather than a long way round"), Bit.MayGoAgainstFlow()
		&& FMath::IsNearlyEqual(Bit.AgainstFlowDetour, 0.75f * Flow.MaxAgainstFlowDetour));
	TestTrue(TEXT("Fully defiant: rather than any way round"), Very.MayGoAgainstFlow() && Very.AgainstFlowDetour == 0.f);

	// Lane claims (planning load): one route's claims per agent, replaced by its next route, released when its walk ends,
	// ended by time, dropped with their zone
	FCrowdLaneClaims Claims;
	const FCrowdLaneKey LaneA{ 0, 1 }, LaneB{ 0, 2 }, OtherZone{ 1, 0 };
	const FMassEntityHandle Agent1(1, 1), Agent2(2, 1), Agent3(3, 1);
	const double Now = 100.;
	Claims.Claim(Agent1, { { LaneA, Now + 10. } }, Now);
	Claims.Claim(Agent2, { { LaneA, Now + 10. }, { OtherZone, Now + 20. } }, Now);
	Claims.Claim(Agent3, { { LaneA, Now } }, Now);
	TestEqual(TEXT("Two claims on the lane (one already ended)"), Claims.Load(LaneA, Now), 2);
	TestEqual(TEXT("An agent doesn't count itself"), Claims.Load(LaneA, Now, Agent1), 1);
	Claims.Claim(Agent1, { { LaneB, Now + 10. } }, Now);
	TestEqual(TEXT("Its next route replaces its claims: off the old lane"), Claims.Load(LaneA, Now), 1);
	TestEqual(TEXT("... and on the new one"), Claims.Load(LaneB, Now), 1);
	Claims.Claim(Agent1, { { LaneB, Now + 10. } }, Now);
	TestEqual(TEXT("Planned again: still counted once"), Claims.Load(LaneB, Now), 1);
	Claims.Release(Agent1);
	TestEqual(TEXT("Released: no longer counted"), Claims.Load(LaneB, Now), 0);
	TestEqual(TEXT("Ended by time"), Claims.Load(LaneA, Now + 10.), 0);
	Claims.Claim(FMassEntityHandle(), { { LaneB, Now + 5. } }, Now);
	Claims.Claim(FMassEntityHandle(), { { LaneB, Now + 5. } }, Now);
	TestEqual(TEXT("No agent: claims that nothing replaces"), Claims.Load(LaneB, Now), 2);
	Claims.DropZone(0);
	TestEqual(TEXT("Zone rebuilt: its claims dropped"), Claims.Load(LaneA, Now) + Claims.Load(LaneB, Now), 0);
	TestEqual(TEXT("... other zones' kept"), Claims.Load(OtherZone, Now), 1);

	// Routed through a zone even once its claims have ended (slower than planned: still on its way), until it has gone
	// through the zone (ReleaseZone) or its walk ends
	const FCrowdLaneKey GateLane{ 2, 0 }, AfterGate{ 3, 0 };
	Claims.Claim(Agent2, { { GateLane, Now + 5. }, { AfterGate, Now + 9. } }, Now);
	TestTrue(TEXT("Ended claim: still routed through the zone"), Claims.Load(GateLane, Now + 6.) == 0 && Claims.AgentsRoutedThrough(2).Contains(Agent2));
	Claims.ReleaseZone(Agent2, 2);
	TestFalse(TEXT("Through the zone: no longer routed through it"), Claims.AgentsRoutedThrough(2).Contains(Agent2));
	TestTrue(TEXT("... its claims further on kept"), Claims.Load(AfterGate, Now) == 1 && Claims.AgentsRoutedThrough(3).Contains(Agent2));

	// A claim lasts until the agent should be through the lane, counting the route before it (a second zone's lane is
	// reached after the first one), and at least as slow as MinClaimSpeed
	TestEqual(TEXT("First zone: to the lane and along it"), CrowdLaneRouting::ClaimSeconds(0., 1000., 3000., 100.f, 50.f), 40., 1e-6);
	TestEqual(TEXT("Second zone: after the first"), CrowdLaneRouting::ClaimSeconds(4000., 500., 2000., 100.f, 50.f), 65., 1e-6);
	TestEqual(TEXT("A standing agent's claim still ends"), CrowdLaneRouting::ClaimSeconds(0., 0., 1000., 0.f, 50.f),
		1000. / 50., 1e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushZonesGate, "CrowdCrush.Zones.Gate", CC_TEST_FLAGS)
bool FCrowdCrushZonesGate::RunTest(const FString& Parameters) {
	// A zone that takes one agent at a time (a gantry): the first at its mouth goes in, the others queue in single file in
	// the order they came, spaced by their personal spaces, and the front one goes in next
	const CrowdCrushTests::FSingleFileGates SingleFile;
	const FCrowdGateTuning Tuning{ CrowdCrushTests::SingleFileGates() };
	const double Hold = Tuning.HoldDistance;
	const float R = 30.f, Speed = 100.f;
	const auto At = [&](double Along) { return FCrowdGateAsk{ Along, 1, R, Speed }; };
	const FMassEntityHandle A(1, 1), B(2, 1), C(3, 1), D(4, 1);
	double Place = 0.;
	FCrowdZoneGate Gate;
	TestTrue(TEXT("No limit: always in"), Gate.AskToEnter(A, 0, 0., At(-50.), Tuning, Place) && Gate.AskToEnter(B, 0, 0., At(-50.), Tuning, Place));
	Gate.Reset();
	TestTrue(TEXT("Empty: the first goes in at once"), Gate.AskToEnter(A, 1, 0., At(-250.), Tuning, Place));
	TestTrue(TEXT("... and is full with it"), Gate.IsFull(1) && Gate.IsAdmitted(A));
	TestFalse(TEXT("The next waits"), Gate.AskToEnter(B, 1, 0.1, At(-250.), Tuning, Place));
	TestTrue(TEXT("... at the front of the queue, HoldDistance before the mouth, the way it goes in"), FMath::IsNearlyEqual(Place, -Hold)
		&& Gate.GetQueuedDirection(B).Get(0) == 1);
	TestTrue(TEXT("Come from the side, nearer the mouth: still behind B (it came later), by both personal spaces"),
		!Gate.AskToEnter(C, 1, 0.2, At(-50.), Tuning, Place) && FMath::IsNearlyEqual(Place, -Hold - 2. * R));
	TestTrue(TEXT("... the queue reaching to the back of C"), FMath::IsNearlyEqual(Gate.GetQueueDepth(), Hold + 3. * R));
	TestTrue(TEXT("B pushed into the zone: keeps its place"), !Gate.AskToEnter(B, 1, 0.2, At(20.), Tuning, Place) && FMath::IsNearlyEqual(Place, -Hold));
	Gate.Update({ A }, 1, 0.3, Tuning);
	TestTrue(TEXT("A inside: B still waits"), !Gate.AskToEnter(B, 1, 0.3, At(-150.), Tuning, Place) && Gate.IsQueued(B));
	Gate.AskToEnter(C, 1, 0.3, At(-50.), Tuning, Place);
	Gate.Update({}, 1, 0.4, Tuning);
	TestTrue(TEXT("A through: the front of the queue (B) goes in, C moves up"), Gate.IsAdmitted(B) && !Gate.IsAdmitted(C)
		&& Gate.AskToEnter(B, 1, 0.4, At(-150.), Tuning, Place) && !Gate.AskToEnter(C, 1, 0.4, At(-50.), Tuning, Place)
		&& FMath::IsNearlyEqual(Place, -Hold));
	// Let in, B keeps its place for its walk to the mouth at its speed plus AdmitSeconds; not in by then (it went another way),
	// it's given back (to C, still asking)
	const double GaveBack = 0.4 + 150. / Speed + Tuning.AdmitSeconds;
	Gate.AskToEnter(C, 1, GaveBack - 0.1, At(-50.), Tuning, Place);
	Gate.AskToEnter(D, 1, GaveBack - 0.1, At(-200.), Tuning, Place);
	Gate.Update({}, 1, GaveBack - 0.1, Tuning);
	TestTrue(TEXT("B walking there: keeps its place"), Gate.IsAdmitted(B) && !Gate.IsAdmitted(C));
	Gate.AskToEnter(C, 1, GaveBack + 0.1, At(-50.), Tuning, Place);
	Gate.AskToEnter(D, 1, GaveBack + 0.1, At(-200.), Tuning, Place);
	Gate.Update({}, 1, GaveBack + 0.1, Tuning);
	TestTrue(TEXT("B never got in: C goes in"), !Gate.IsAdmitted(B) && Gate.IsAdmitted(C));
	TestTrue(TEXT("B asking again (someone was in its way): keeps its turn, ahead of D who joined after it"),
		!Gate.AskToEnter(B, 1, GaveBack + 0.2, At(-60.), Tuning, Place) && FMath::IsNearlyEqual(Place, -Hold));
	Gate.Leave(B);
	Gate.Leave(D);
	// An agent that stops asking leaves the queue
	Gate.Update({ C }, 1, 10., Tuning);
	TestFalse(TEXT("A asks while C is in"), Gate.AskToEnter(A, 1, 10., At(-Hold), Tuning, Place));
	Gate.Update({ C }, 1, 10. + Tuning.AskLapseSeconds + 0.1, Tuning);
	TestTrue(TEXT("A stopped asking: out of the queue"), !Gate.IsQueued(A) && FMath::IsNearlyEqual(Gate.GetQueueDepth(), 0.));
	// Two at a time
	Gate.Reset();
	TestTrue(TEXT("Max 2: two go in"), Gate.AskToEnter(A, 2, 0., At(-Hold), Tuning, Place) && Gate.AskToEnter(B, 2, 0., At(-Hold), Tuning, Place)
		&& !Gate.AskToEnter(C, 2, 0., At(-Hold), Tuning, Place));
	// Someone standing in it counts, whether or not it was let in; nobody comes out, so after a while its queue is jammed:
	// the sooner, the less patient the agent
	Gate.Reset();
	Gate.Update({ C }, 1, 100., Tuning);
	TestFalse(TEXT("Someone standing in it: full"), Gate.AskToEnter(A, 1, 100., At(-Hold), Tuning, Place));
	const double Impatient = Tuning.GiveUpAfter(0.f), Patient = Tuning.GiveUpAfter(1.f);
	TestTrue(TEXT("The patient wait longer"), Patient > Impatient);
	TestFalse(TEXT("Waiting a while: not jammed yet"), Gate.IsJammed(100. + Impatient - 1., Impatient));
	TestTrue(TEXT("Waiting longer than an impatient agent's patience: jammed for it"), Gate.IsJammed(100. + Impatient + 1., Impatient));
	TestFalse(TEXT("... not yet for a patient one"), Gate.IsJammed(100. + Impatient + 1., Patient));
	// In it near the mouth without being let in (pushed in by the crowd): not "in already", it queues
	Gate.Update({ C, D }, 1, 200., Tuning);
	TestTrue(TEXT("Pushed in without being let in: queued, its place before the mouth"), !Gate.AskToEnter(D, 1, 200., At(40.), Tuning, Place)
		&& FMath::IsNearlyEqual(Place, -Hold));
	// Alone at the mouth of an otherwise empty one, pushed in: it doesn't keep itself out
	Gate.Reset();
	Gate.Update({ D }, 1, 300., Tuning);
	TestFalse(TEXT("Pushed in, the gate thinking it full with it: queued"), Gate.AskToEnter(D, 1, 300., At(30.), Tuning, Place));
	Gate.Update({ D }, 1, 300.1, Tuning);
	TestTrue(TEXT("... then let in (a queued agent in it doesn't count)"), Gate.IsAdmitted(D));

	// Where a point is from a mouth
	const TArray<FVector> Line{ FVector(0., 0., 0.), FVector(1000., 0., 0.) };
	FCrowdMouthOffset Offset;
	TestTrue(TEXT("From the first point's mouth"), CrowdLaneRouting::OffsetFromMouth(Line, 1, FVector(-80., 30., 0.), 50., Offset)
		&& FMath::IsNearlyEqual(Offset.Along, -80.) && FMath::IsNearlyEqual(Offset.Beside, 30.) && Offset.Mouth.Equals(Line[0]));
	TestTrue(TEXT("From the last point's mouth, going against the line"), CrowdLaneRouting::OffsetFromMouth(Line, -1, FVector(1100., -40., 0.), 50., Offset)
		&& FMath::IsNearlyEqual(Offset.Along, -100.) && FMath::IsNearlyEqual(Offset.Beside, 40.) && Offset.Inward.Equals(FVector(-1., 0., 0.)));
	TestFalse(TEXT("Another floor"), CrowdLaneRouting::OffsetFromMouth(Line, 1, FVector(-80., 0., 300.), 50., Offset));

	// In the zone subsystem: agents whose route goes into a one-at-a-time zone queue at its mouth while it's taken
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
	FCrowdZoneSettings Gantry;
	Gantry.Flow = ECrowdLaneFlow::OneWay;
	Gantry.MaxAgentsInside = 1;
	const int32 Zone = Zones->AddCorridor(Line, 300.f, Gantry);
	Zones->ApplyChanges();
	TestTrue(TEXT("Has a gate"), Zones->HasGates() && Zones->WantsAgentLocations());
	const auto Route = [&](FMassEntityHandle Agent) { Zones->ClaimLanes(Agent, { FCrowdLaneClaim{ FCrowdLaneKey{ Zone, 0 }, 1e6 } }); };
	const FMassEntityHandle F(6, 1), G(7, 1);
	Route(A);
	Route(B);
	Route(F);
	Route(G);
	FVector QueuePlace, Inward;
	const FVector AtMouth(-80., 0., 0.), Inside(500., 0., 0.), PastExit(1080., 0., 0.);
	TestTrue(TEXT("A at the mouth: goes in"), Zones->AskToWalkOn(A, AtMouth, R, Speed, QueuePlace, Inward));
	const FVector OffLine(-Hold - 30., 20., 0.);
	TestFalse(TEXT("B at the mouth too: queues"), Zones->AskToWalkOn(B, OffLine, R, Speed, QueuePlace, Inward));
	TestTrue(TEXT("... its place at the front, on the zone's line before the mouth"), QueuePlace.Equals(FVector(-Hold, 0., 0.)));
	TestTrue(TEXT("... and queuing (not stuck)"), Zones->IsQueuedAtGate(B, OffLine, 0.5f));
	// (The test world's clock doesn't run: everyone joins at once, so the queue's order is who is nearer the mouth)
	TestTrue(TEXT("F come from the side, behind B: its place behind B"), !Zones->AskToWalkOn(F, FVector(-200., 120., 0.), R, Speed, QueuePlace, Inward)
		&& QueuePlace.Equals(FVector(-Hold - 2. * R, 0., 0.)));
	const double BackOfQueue = Hold + 3. * R;
	TestTrue(TEXT("Well behind the back of the queue: not queuing yet"),
		Zones->AskToWalkOn(G, FVector(-BackOfQueue - Tuning.AskDistance - 50., 0., 0.), R, Speed, QueuePlace, Inward));
	TestFalse(TEXT("Near the back of the queue: joins it"), Zones->AskToWalkOn(G, FVector(-BackOfQueue - Tuning.AskDistance + 50., 0., 0.), R, Speed, QueuePlace, Inward));
	Zones->ReleaseLanes(F);
	Zones->ReleaseLanes(G);
	TestTrue(TEXT("Pushed into the zone: its place is still before the mouth"), !Zones->AskToWalkOn(B, FVector(30., 0., 0.), R, Speed, QueuePlace, Inward)
		&& QueuePlace.Equals(FVector(-Hold, 0., 0.)));
	TestTrue(TEXT("Well off to the side of the mouth: not queuing"), Zones->AskToWalkOn(B, FVector(-50., 150. + Tuning.AskDistance + 50., 0.), R, Speed, QueuePlace, Inward));
	Zones->CountAgents({ { A, Inside, true } });
	TestFalse(TEXT("A in it: B still queued"), Zones->AskToWalkOn(B, AtMouth, R, Speed, QueuePlace, Inward));

	// The zone's lanes rebuilt (an alternating gantry turning drops the claims): B keeps its place
	Zones->UpdateCorridor(Zone, Line, 301.f, Gantry);
	Zones->ApplyChanges();
	TestTrue(TEXT("Rebuilt, claims gone: B still queued at its place"), !Zones->AskToWalkOn(B, AtMouth, R, Speed, QueuePlace, Inward)
		&& QueuePlace.Equals(FVector(-Hold, 0., 0.)));
	Route(A);
	Route(B);
	Zones->CountAgents({ { A, PastExit, true } });
	TestTrue(TEXT("A through: B goes in"), Zones->AskToWalkOn(B, AtMouth, R, Speed, QueuePlace, Inward));

	// Queued, then giving up on the zone (its walk failed, stuck; or a new route round it): no longer queued there
	Zones->ClaimLanes(C, { FCrowdLaneClaim{ FCrowdLaneKey{ Zone, 0 }, 1e6 } });
	TestFalse(TEXT("B let in: C queued"), Zones->AskToWalkOn(C, AtMouth, R, Speed, QueuePlace, Inward));
	Zones->ReleaseLanes(C);
	TestTrue(TEXT("C's walk ended: out of the queue"), Zones->AskToWalkOn(C, AtMouth, R, Speed, QueuePlace, Inward) && !Zones->IsQueuedAtGate(C, AtMouth, 0.5f));
	Zones->ClaimLanes(C, { FCrowdLaneClaim{ FCrowdLaneKey{ Zone, 0 }, 1e6 } });
	TestFalse(TEXT("C routed through it again: queued"), Zones->AskToWalkOn(C, AtMouth, R, Speed, QueuePlace, Inward));
	Zones->ClaimLanes(C, {});
	TestTrue(TEXT("C's new route goes elsewhere: not queued"), Zones->AskToWalkOn(C, AtMouth, R, Speed, QueuePlace, Inward));
	TestTrue(TEXT("Past the exit (its route came through): not queued"), Zones->AskToWalkOn(A, PastExit, R, Speed, QueuePlace, Inward));
	TestTrue(TEXT("No route through it: not queued"), Zones->AskToWalkOn(C, AtMouth, R, Speed, QueuePlace, Inward));

	// Let into the gantry before this one (end to end) and standing in it: never held (two such zones would wait on each
	// other). Pushed into it without being let in: still queued
	const TArray<FVector> NextLine{ FVector(-1000., 0., 0.), FVector(-100., 0., 0.) };
	const int32 Next = Zones->AddCorridor(NextLine, 300.f, Gantry);
	Zones->ApplyChanges();
	Zones->ClaimLanes(C, { FCrowdLaneClaim{ FCrowdLaneKey{ Next, 0 }, 1e6 }, FCrowdLaneClaim{ FCrowdLaneKey{ Zone, 0 }, 1e6 } });
	TestTrue(TEXT("C at the next gantry's mouth: goes in"), Zones->AskToWalkOn(C, FVector(-1080., 0., 0.), R, Speed, QueuePlace, Inward));
	const FVector InNextNearMouth(-150., 0., 0.);
	Zones->CountAgents({ { B, Inside, true }, { C, InNextNearMouth, true } });
	TestTrue(TEXT("Let into the next gantry, at this one's mouth: not held"), Zones->AskToWalkOn(C, InNextNearMouth, R, Speed, QueuePlace, Inward));
	Route(A);
	TestFalse(TEXT("Pushed into the next gantry without being let in: still queued"), Zones->AskToWalkOn(A, InNextNearMouth, R, Speed, QueuePlace, Inward));

	// Max inside turned off: nobody waits, and the queue is forgotten
	Zones->CountAgents({ { B, Inside, true } });
	TestFalse(TEXT("B in it: A queued"), Zones->AskToWalkOn(A, AtMouth, R, Speed, QueuePlace, Inward));
	FCrowdZoneSettings NoLimit = Gantry;
	NoLimit.MaxAgentsInside = 0;
	Zones->UpdateCorridor(Zone, Line, 301.f, NoLimit);
	Zones->UpdateCorridor(Next, NextLine, 300.f, NoLimit);
	Zones->ApplyChanges();
	TestFalse(TEXT("No limit: no gates"), Zones->HasGates());
	Zones->UpdateCorridor(Zone, Line, 301.f, Gantry);
	Zones->ApplyChanges();
	Route(A);
	Route(B);
	Zones->CountAgents({ { B, Inside, true } });
	TestTrue(TEXT("Limit back on: the queue starts afresh, A at its front"), !Zones->AskToWalkOn(A, FVector(-40., 0., 0.), R, Speed, QueuePlace, Inward)
		&& QueuePlace.Equals(FVector(-Hold, 0., 0.)));

	// Side by side (MRTStation: gantries half a metre apart, mouths staggered): an agent queued for this gantry, pushed into
	// the mouth of the one beside it, stays in this one's queue, its place behind A
	const FMassEntityHandle E(5, 1);
	const TArray<FVector> BesideLine{ FVector(15., 350., 0.), FVector(1015., 350., 0.) };
	Zones->AddCorridor(BesideLine, 300.f, Gantry);
	Zones->ApplyChanges();
	Route(E);
	TestFalse(TEXT("Side by side: E queued for this gantry"), Zones->AskToWalkOn(E, FVector(-150., 200., 0.), R, Speed, QueuePlace, Inward));
	const FVector InBesideMouth(30., 220., 0.);
	TestTrue(TEXT("... pushed into the next gantry's mouth"), CrowdLaneRouting::IsInZone(BesideLine, 300.f, InBesideMouth, 50.));
	TestTrue(TEXT("... still queued for its own, its place behind A"), !Zones->AskToWalkOn(E, InBesideMouth, R, Speed, QueuePlace, Inward)
		&& QueuePlace.Equals(FVector(-Hold - 2. * R, 0., 0.)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushZonesGateSwitch, "CrowdCrush.Zones.GateSwitch", CC_TEST_FLAGS)
bool FCrowdCrushZonesGateSwitch::RunTest(const FString& Parameters) {
	// How long a queue takes: the turns before an agent, each as long as the gate measured between letting queued agents in
	const CrowdCrushTests::FSingleFileGates SingleFile;
	const FCrowdGateTuning Tuning{ CrowdCrushTests::SingleFileGates() };
	const float R = 30.f, Speed = 100.f;
	const auto At = [&](double Along) { return FCrowdGateAsk{ Along, 1, R, Speed }; };
	const FMassEntityHandle A(1, 1), B(2, 1), C(3, 1), D(4, 1);
	double Place = 0.;
	FCrowdZoneGate Gate;
	Gate.AskToEnter(A, 1, 0., At(-100.), Tuning, Place);
	Gate.AskToEnter(B, 1, 0.1, At(-100.), Tuning, Place);
	Gate.AskToEnter(C, 1, 0.2, At(-160.), Tuning, Place);
	TestTrue(TEXT("Who is ahead"), Gate.CountAhead(B) == 0 && Gate.CountAhead(C) == 1 && Gate.CountAhead(D) == 2);
	TestEqual(TEXT("Nothing measured: each turn the fallback (A in it, B ahead: two turns)"), Gate.EstimateWait(1, 1, 10.), 20., 1e-6);
	TestEqual(TEXT("Room for two: half as long"), Gate.EstimateWait(1, 2, 10.), 5., 1e-6);
	const auto Ask = [&](double Now) {
		Gate.AskToEnter(B, 1, Now, At(-100.), Tuning, Place);
		Gate.AskToEnter(C, 1, Now, At(-160.), Tuning, Place);
	};
	Ask(0.5);
	Gate.Update({ A }, 1, 0.5, Tuning);
	Ask(1.);
	Gate.Update({}, 1, 1., Tuning);
	TestTrue(TEXT("A through: B in"), Gate.IsAdmitted(B));
	Ask(1.5);
	Gate.Update({ B }, 1, 1.5, Tuning);
	Ask(4.);
	Gate.Update({}, 1, 4., Tuning);
	TestTrue(TEXT("B through: C in"), Gate.IsAdmitted(C));
	TestEqual(TEXT("Measured: a turn took 3 s (B let in at 1 s, C at 4 s), not the fallback"), Gate.EstimateWait(0, 1, 10.), 3., 1e-6);
	// The queue emptying (one let in, the one behind it gone elsewhere), then idle a long while: not measured as a turn
	const FMassEntityHandle E(5, 1), F(6, 1), G(7, 1);
	Gate.AskToEnter(D, 1, 4.5, At(-100.), Tuning, Place);
	Gate.AskToEnter(E, 1, 4.5, At(-160.), Tuning, Place);
	Gate.Update({ C }, 1, 4.5, Tuning);
	Gate.AskToEnter(D, 1, 5., At(-100.), Tuning, Place);
	Gate.AskToEnter(E, 1, 5., At(-160.), Tuning, Place);
	Gate.Update({}, 1, 5., Tuning);
	TestTrue(TEXT("C through: D in, E waiting"), Gate.IsAdmitted(D) && Gate.IsQueued(E));
	Gate.Leave(E);
	Gate.Update({ D }, 1, 5.5, Tuning);
	Gate.Update({}, 1, 60., Tuning);
	TestTrue(TEXT("Idle: F straight in"), Gate.AskToEnter(F, 1, 60., At(-100.), Tuning, Place));
	Gate.AskToEnter(G, 1, 60., At(-160.), Tuning, Place);
	Gate.Update({ F }, 1, 60.2, Tuning);
	Gate.AskToEnter(G, 1, 60.5, At(-100.), Tuning, Place);
	Gate.Update({}, 1, 60.5, Tuning);
	TestTrue(TEXT("F through: G in"), Gate.IsAdmitted(G));
	TestEqual(TEXT("... the idle minute not taken for a turn"), Gate.EstimateWait(0, 1, 10.), 3., 1e-6);

	// Two gantries side by side: an agent queuing at the full one goes to the free one if it gets through sooner by more than
	// its patience lets it ignore
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
	FCrowdZoneSettings Gantry;
	Gantry.Flow = ECrowdLaneFlow::OneWay;
	Gantry.MaxAgentsInside = 1;
	const TArray<FVector> LineA{ FVector(0., 0., 0.), FVector(1000., 0., 0.) };
	const TArray<FVector> LineB{ FVector(0., 400., 0.), FVector(1000., 400., 0.) };
	const int32 ZoneA = Zones->AddCorridor(LineA, 300.f, Gantry);
	const int32 ZoneB = Zones->AddCorridor(LineB, 300.f, Gantry);
	Zones->ApplyChanges();
	const auto Route = [&](FMassEntityHandle Agent) { Zones->ClaimLanes(Agent, { FCrowdLaneClaim{ FCrowdLaneKey{ ZoneA, 0 }, 1e6 } }); };
	const FMassEntityHandle In(10, 1), First(11, 1), Impatient(12, 1), Patient(13, 1), Later(14, 1);
	FVector QueuePlace, Inward;
	Zones->CountAgents({ { In, FVector(500., 0., 0.), true } });
	Route(First);
	Route(Impatient);
	TestFalse(TEXT("A taken: First queues"), Zones->AskToWalkOn(First, FVector(-150., 0., 0.), R, Speed, QueuePlace, Inward));
	TestFalse(TEXT("Impatient queues behind it"), Zones->AskToWalkOn(Impatient, FVector(-200., 0., 0.), R, Speed, QueuePlace, Inward));
	// Here: two turns of a 10 s walk through (nothing measured yet) and 2 s to the mouth, 22 s; at B: 4.5 s' walk, nobody
	// there. 17.5 s sooner: more than the least patient's 3 s, less than the most patient's 20 s
	TestTrue(TEXT("Impatient: goes to the free gantry"), Zones->ChooseOtherGate(Impatient, FVector(-200., 0., 0.), 0.f, Speed));
	const TArray<int32> Avoided = Zones->GetAvoidedZones(Impatient);
	TestTrue(TEXT("... its next route goes round A, not B"), Avoided.Contains(ZoneA) && !Avoided.Contains(ZoneB));
	// Its new route goes through B: it leaves A's queue
	Zones->ClaimLanes(Impatient, { FCrowdLaneClaim{ FCrowdLaneKey{ ZoneB, 0 }, 1e6 } });
	Route(Patient);
	TestTrue(TEXT("Impatient left A's queue: Patient takes its place, behind First"),
		!Zones->AskToWalkOn(Patient, FVector(-200., 0., 0.), R, Speed, QueuePlace, Inward) && QueuePlace.Equals(FVector(-Tuning.HoldDistance - 2. * R, 0., 0.)));
	TestFalse(TEXT("Patient: stays (17.5 s isn't worth it to it)"), Zones->ChooseOtherGate(Patient, FVector(-200., 0., 0.), 1.f, Speed));
	TestTrue(TEXT("... and avoids nothing"), Zones->GetAvoidedZones(Patient).IsEmpty());
	// Impatient on its way to B counts as queued there: B is one turn (10 s) slower for the next, 7.5 s sooner than staying.
	// Not enough for one wanting 10 s (Patience 0.41), who would have gone had B still looked empty (17.5 s)
	const FMassEntityHandle Second(15, 1);
	Zones->ReleaseLanes(Patient);
	Route(Second);
	TestFalse(TEXT("Second queues"), Zones->AskToWalkOn(Second, FVector(-250., 0., 0.), R, Speed, QueuePlace, Inward));
	TestFalse(TEXT("Others heading to B count: Second stays"), Zones->ChooseOtherGate(Second, FVector(-200., 0., 0.), 0.41f, Speed));
	// Gated zones not beside this one's mouth aren't other ways in: one end to end ahead of it, one across its way
	Zones->AddCorridor({ FVector(1100., 0., 0.), FVector(2100., 0., 0.) }, 300.f, Gantry);
	Zones->AddCorridor({ FVector(-100., -300., 0.), FVector(-100., -1300., 0.) }, 300.f, Gantry);
	Zones->ApplyChanges();

	// The free gantry one-way against its way: not a way in for it
	Zones->UpdateCorridor(ZoneB, { LineB[1], LineB[0] }, 300.f, Gantry);
	Zones->ApplyChanges();
	Route(Later);
	TestFalse(TEXT("Later queues"), Zones->AskToWalkOn(Later, FVector(-250., 0., 0.), R, Speed, QueuePlace, Inward));
	TestFalse(TEXT("B one-way the other way, and the empty zones not beside this mouth (end to end ahead, across): stays"), Zones->ChooseOtherGate(Later, FVector(-250., 0., 0.), 0.f, Speed));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushZonesMassDependencies, "CrowdCrush.Zones.MassDependencies", CC_TEST_FLAGS)
bool FCrowdCrushZonesMassDependencies::RunTest(const FString& Parameters) {
	// Subsystems that Mass processors or StateTree tasks declare as dependencies (FWalkToDestinationTask::GetDependencies)
	// must be registered with Mass's type manager, as game-thread-only, or ST_Crowd fails to set up (seen in PIE)
	CrowdCrushTests::FTestWorld TestWorld;
	UMassEntitySubsystem* Entities = TestWorld.World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Mass entity subsystem"), Entities)
		|| !TestNotNull(TEXT("Waypoint subsystem"), TestWorld.World->GetSubsystem<UWaypointHandlerSubsystem>())
		|| !TestNotNull(TEXT("Zone subsystem"), TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>())) {
		return false;
	}
	const UE::Mass::FTypeManager& Types = Entities->GetEntityManager().GetTypeManager();
	for (const UClass* Subsystem : { UWaypointHandlerSubsystem::StaticClass(), UCrowdZoneSubsystem::StaticClass() }) {
		const UE::Mass::FTypeInfo* Info = Types.GetTypeInfo(TObjectKey<const UStruct>(Subsystem));
		const UE::Mass::FSubsystemTypeTraits* Traits = Info ? Info->GetAsSystemTraits() : nullptr;
		TestTrue(FString::Printf(TEXT("%s registered with Mass, game thread only"), *Subsystem->GetName()), Traits && Traits->bGameThreadOnly);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushZonesGantryClaims, "CrowdCrush.Zones.GantryClaims", CC_TEST_FLAGS)
bool FCrowdCrushZonesGantryClaims::RunTest(const FString& Parameters) {
	// An alternating zone's claims end when the agent has gone through it, not when it's jostled across its mouth; when
	// the zone turns, the agents routed through it plan again
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
	FCrowdZoneSettings Gantry;
	Gantry.Flow = ECrowdLaneFlow::Alternating;
	const int32 Zone = Zones->AddCorridor({ FVector(0., 0., 0.), FVector(1000., 0., 0.) }, 380.f, Gantry);
	Zones->ApplyChanges();
	const FMassEntityHandle Agent(1, 1);
	const double Later = TestWorld.World->GetTimeSeconds() + 100.;
	const auto Routed = [&]() { return Zones->GetLaneClaims().AgentsRoutedThrough(Zone).Contains(Agent); };

	Zones->ClaimLanes(Agent, { { { Zone, 0 }, Later } });
	Zones->CountAgents({ { Agent, FVector(100., 0., 0.), true } });
	Zones->CountAgents({});
	TestTrue(TEXT("Pushed into its mouth and out again: still routed through it"), Routed());
	Zones->CountAgents({ { Agent, FVector(500., 0., 0.), true } });
	TestTrue(TEXT("Going through it: routed through it"), Routed());
	// Walking out by the end it leads to (+X): still in it, so it doesn't turn under it; standing there, waiting, isn't
	Zones->CountAgents({ { Agent, FVector(950., 0., 0.), true, FVector(120., 0., 0.) } });
	TestTrue(TEXT("Walking out by its far end: still routed through it"), Routed());
	Zones->CountAgents({ { Agent, FVector(950., 0., 0.), true, FVector(-120., 0., 0.) } });
	TestFalse(TEXT("At its far end not walking out (one waiting there for the other way, pushed in): not counted, its claims end"), Routed());
	Zones->ClaimLanes(Agent, { { { Zone, 0 }, Later } });
	Zones->CountAgents({ { Agent, FVector(500., 0., 0.), true } });
	Zones->CountAgents({ { Agent, FVector(1100., 0., 0.), true } });
	TestFalse(TEXT("Come out of it: its claims there end"), Routed());

	// A short gantry (3 m: no point is 2 m from both ends) still has an inside past its entrances
	const int32 Short = Zones->AddCorridor({ FVector(0., 2000., 0.), FVector(300., 2000., 0.) }, 380.f, Gantry);
	Zones->ApplyChanges();
	Zones->ClaimLanes(Agent, { { { Short, 0 }, Later } });
	Zones->CountAgents({ { Agent, FVector(150., 2000., 0.), true } });
	Zones->CountAgents({ { Agent, FVector(400., 2000., 0.), true } });
	TestFalse(TEXT("Through a 3 m gantry: its claims there end"), Zones->GetLaneClaims().AgentsRoutedThrough(Short).Contains(Agent));

	// Stuck in front of a zone its route goes through: its next routes avoid it (where there's a way round); in front of one
	// it isn't going through (the escalator beside the one it queues for), or nowhere near one, nothing changes
	const FMassEntityHandle Jammed(2, 1), Passing(4, 1);
	Zones->ClaimLanes(Jammed, { { { Zone, 0 }, Later } });
	Zones->ReportStuck(Jammed, FVector(-150., 0., 0.));
	TestTrue(TEXT("Stuck in front of the gantry it's going through: avoids it for now"), Zones->GetAvoidedZones(Jammed) == TArray<int32>{ Zone });
	Zones->ReportStuck(Passing, FVector(-150., 0., 0.));
	TestTrue(TEXT("Stuck in front of one it isn't going through: avoids none"), Zones->GetAvoidedZones(Passing).IsEmpty());
	const FMassEntityHandle Elsewhere(3, 1);
	Zones->ReportStuck(Elsewhere, FVector(-5000., 0., 0.));
	TestTrue(TEXT("Stuck nowhere near a zone: avoids none"), Zones->GetAvoidedZones(Elsewhere).IsEmpty());

	// Lane-only (kept out of plain navmesh walks, closed to routes that can't take a lane): directional zones, a Max inside,
	// belts; a plain two-way corridor isn't
	FCrowdZoneSettings Plain;
	TestFalse(TEXT("Lane-only: not a plain two-way corridor"), CrowdZoneFlow::IsLaneOnly(Plain));
	TestTrue(TEXT("Lane-only: an alternating gantry"), CrowdZoneFlow::IsLaneOnly(Gantry));
	FCrowdZoneSettings OneWayZone;
	OneWayZone.Flow = ECrowdLaneFlow::OneWay;
	FCrowdZoneSettings Gated, Belted;
	Gated.MaxAgentsInside = 1;
	Belted.BeltCmPerSecond = 50.f;
	TestTrue(TEXT("Lane-only: one-way, a Max inside, a belt"), CrowdZoneFlow::IsLaneOnly(OneWayZone) && CrowdZoneFlow::IsLaneOnly(Gated)
		&& CrowdZoneFlow::IsLaneOnly(Belted));

	// The zone turns (any rebuild): those routed through it plan again, once
	Zones->ClaimLanes(Agent, { { { Zone, 0 }, Later } });
	Zones->UpdateCorridor(Zone, { FVector(0., 0., 0.), FVector(1000., 0., 0.) }, 380.f, Gantry);
	Zones->ApplyChanges();
	TestTrue(TEXT("Rebuilt: its routed agents plan again"), Zones->TakeReplan(Agent));
	TestFalse(TEXT("... once"), Zones->TakeReplan(Agent));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushZonesFlowAndBelts, "CrowdCrush.Zones.FlowAndBelts", CC_TEST_FLAGS)
bool FCrowdCrushZonesFlowAndBelts::RunTest(const FString& Parameters) {
	// Lane zones' flow (two-way, one-way, alternating like a gantry) and belts (escalators, travelators)
	int32 Forward = 0, Backward = 0;
	UCrowdZoneSubsystem::LaneCounts(380.f, Forward, Backward, ECrowdLaneFlow::OneWay);
	TestTrue(TEXT("One-way 3.8 m: four lanes, all along it"), Forward == 4 && Backward == 0);
	UCrowdZoneSubsystem::LaneCounts(150.f, Forward, Backward, ECrowdLaneFlow::Alternating);
	TestTrue(TEXT("Alternating 1.5 m: one lane"), Forward == 1 && Backward == 0);

	// A set number of lanes (lines of traffic), sharing the width between the wall clearances
	UCrowdZoneSubsystem::LaneCounts(380.f, Forward, Backward, ECrowdLaneFlow::OneWay, 2);
	TestTrue(TEXT("One-way 3.8 m set to 2 lanes"), Forward == 2 && Backward == 0);
	TestEqual(TEXT("... each 1.5 m wide"), UCrowdZoneSubsystem::LaneWidthFor(380.f, 2, 2), 150.f, 0.1f);
	UCrowdZoneSubsystem::LaneCounts(380.f, Forward, Backward, ECrowdLaneFlow::TwoWay, 1);
	TestTrue(TEXT("Two-way set to 1: still one each way"), Forward == 1 && Backward == 1);
	UCrowdZoneSubsystem::LaneCounts(380.f, Forward, Backward, ECrowdLaneFlow::TwoWay, 5);
	TestTrue(TEXT("Two-way set to 5: three one way, two the other"), Forward == 3 && Backward == 2);
	TestEqual(TEXT("Not set: the usual lane width"), UCrowdZoneSubsystem::LaneWidthFor(380.f, 4, 0), UCrowdLaneSettings::Get().Layout.LaneWidth, 0.1f);
	TestEqual(TEXT("Too many for the width: no narrower than MinLaneWidth"), UCrowdZoneSubsystem::LaneWidthFor(150.f, 6, 6), UCrowdLaneSettings::Get().Layout.MinLaneWidth, 0.1f);
	UCrowdZoneSubsystem::LaneCounts(300.f, Forward, Backward, ECrowdLaneFlow::OneWay, 12);
	TestTrue(TEXT("12 asked for in 3 m: as many as fit MinLaneWidth apart (4)"), Forward == 4 && Backward == 0);

	// The agents waiting for zones: until they stop asking, or their zone is rebuilt
	FCrowdZoneWaiters Waiting;
	const FMassEntityHandle QueuedA(11, 1), QueuedB(12, 1);
	const double Registration = FCrowdWaitTuning().WaiterRegistrationSeconds;
	Waiting.Wait(QueuedA, 3, -1, Registration);
	Waiting.Wait(QueuedB, 4, 1, 5. + Registration);
	TestEqual(TEXT("Both waiting"), Waiting.Current(10.).Num(), 2);
	TestEqual(TEXT("One stopped asking a registration ago: forgotten"), Waiting.Current(Registration + 1.).Num(), 1);
	TestTrue(TEXT("Its zone rebuilt: the other one is taken to plan again"), Waiting.TakeZone(4) == TArray<FMassEntityHandle>{ QueuedB }
		&& Waiting.Current(10.).IsEmpty());
	Waiting.Wait(QueuedA, 3, -1, 60. + Registration);
	TestEqual(TEXT("Walking a minute to its spot first: still waiting a registration later"), Waiting.Current(Registration + 30.).Num(), 1);

	// Where agents wait for a zone closed to them: beside its mouth, on their side, out of the way in front of it
	const TArray<FVector> Gate{ FVector(0., 0., 0.), FVector(400., 0., 0.) };
	TestTrue(TEXT("Waiting going +X: back from its start, beyond its right side"),
		CrowdLaneRouting::WaitingSpot(Gate, 150.f, 1, 200., 100., 1).Equals(FVector(-200., 175., 0.), 0.1));
	TestTrue(TEXT("... going -X: back from its end, beyond its left (+X's right) side"),
		CrowdLaneRouting::WaitingSpot(Gate, 150.f, -1, 200., 100., -1).Equals(FVector(600., 175., 0.), 0.1));
	TestTrue(TEXT("Coming from the right of the way in"), CrowdLaneRouting::AcrossMouth(Gate, 1, FVector(-300., 250., 0.)) > 200.);

	// Who a zone lets through (the default flow timings: requests lapse after 10 s, a turned zone stays open 5 s)
	const FCrowdFlowTuning FlowTuning;
	FCrowdZoneSettings TwoWay, OneWay, Alternating;
	OneWay.Flow = ECrowdLaneFlow::OneWay;
	Alternating.Flow = ECrowdLaneFlow::Alternating;
	Alternating.MaxHoldSeconds = 10.f;
	FCrowdAlternatingState State;
	TestTrue(TEXT("Two-way: either way"), CrowdZoneFlow::DecideAccess(TwoWay, 1, State, -1, false, 5, 0., FlowTuning) == ECrowdZoneAccess::Allowed);
	TestTrue(TEXT("One-way: along it"), CrowdZoneFlow::DecideAccess(OneWay, 1, State, 1, false, 5, 0., FlowTuning) == ECrowdZoneAccess::Allowed);
	TestTrue(TEXT("One-way: never against it"), CrowdZoneFlow::DecideAccess(OneWay, 1, State, -1, false, 0, 0., FlowTuning) == ECrowdZoneAccess::WrongWay);
	TestTrue(TEXT("Alternating: its way now"), CrowdZoneFlow::DecideAccess(Alternating, 1, State, 1, false, 3, 0., FlowTuning) == ECrowdZoneAccess::Allowed);
	TestTrue(TEXT("Alternating: the other way waits while it's in use"), CrowdZoneFlow::DecideAccess(Alternating, 1, State, -1, false, 3, 100., FlowTuning) == ECrowdZoneAccess::Wait);
	TestEqual(TEXT("... and the hold starts"), State.OppositeWaitingSince, 100.);
	TestTrue(TEXT("Within the hold, more come its way"), CrowdZoneFlow::DecideAccess(Alternating, 1, State, 1, false, 3, 105., FlowTuning) == ECrowdZoneAccess::Allowed);
	TestTrue(TEXT("The waiter retries: still waiting"), CrowdZoneFlow::DecideAccess(Alternating, 1, State, -1, false, 3, 108., FlowTuning) == ECrowdZoneAccess::Wait);
	TestTrue(TEXT("After the hold, no more its way"),CrowdZoneFlow::DecideAccess(Alternating, 1, State, 1, false, 3, 111., FlowTuning) == ECrowdZoneAccess::Wait);
	TestTrue(TEXT("... but those already in it carry on"), CrowdZoneFlow::DecideAccess(Alternating, 1, State, 1, true, 3, 111., FlowTuning) == ECrowdZoneAccess::Allowed);
	TestFalse(TEXT("Not switched while in use"), State.bSwitchRequested);
	TestTrue(TEXT("Empty: the other way asks it to switch (and waits for its lanes)"),
		CrowdZoneFlow::DecideAccess(Alternating, 1, State, -1, false, 0, 120., FlowTuning) == ECrowdZoneAccess::Wait && State.bSwitchRequested);
	TestTrue(TEXT("Switching: nobody new its old way"), CrowdZoneFlow::DecideAccess(Alternating, 1, State, 1, false, 0, 120., FlowTuning) == ECrowdZoneAccess::Wait);

	// Turned: its new way is kept a while (those who waited for it get in), then the old way can turn it back once empty
	CrowdZoneFlow::OnBuilt(State, -1, 1, 130.);
	TestTrue(TEXT("Turned: its new way"), State.Direction == -1 && !State.bSwitchRequested);
	TestTrue(TEXT("Its new way is let in"), CrowdZoneFlow::DecideAccess(Alternating, -1, State, -1, false, 0, 131., FlowTuning) == ECrowdZoneAccess::Allowed);
	TestTrue(TEXT("Just turned: the old way waits, empty or not"), CrowdZoneFlow::DecideAccess(Alternating, -1, State, 1, false, 0, 132., FlowTuning) == ECrowdZoneAccess::Wait
		&& !State.bSwitchRequested);
	TestTrue(TEXT("After a while: the old way turns it back"), CrowdZoneFlow::DecideAccess(Alternating, -1, State, 1, false, 0, 136., FlowTuning) == ECrowdZoneAccess::Wait
		&& State.bSwitchRequested);

	// Waiters who went another way stop holding the zone up
	FCrowdAlternatingState Lapsed;
	CrowdZoneFlow::DecideAccess(Alternating, 1, Lapsed, -1, false, 3, 0., FlowTuning);
	TestTrue(TEXT("Nobody asked again: the hold lapses and its way is let in"),
		CrowdZoneFlow::DecideAccess(Alternating, 1, Lapsed, 1, false, 3, 11., FlowTuning) == ECrowdZoneAccess::Allowed && Lapsed.OppositeWaitingSince < 0.);

	// Going against a zone's flow instead of round it or waiting: only where it isn't mandatory, for an agent that does,
	// not against a fast belt, and when the way round is longer than the agent walks rather than do it
	FCrowdLanePreference Defiant;
	Defiant.AgainstFlowDetour = 1000.f;
	FCrowdZoneSettings Corridor1Way = OneWay;
	Corridor1Way.bFlowMandatory = false;
	TestFalse(TEXT("Mandatory flow: never against it"), CrowdZoneFlow::ShouldGoAgainstFlow(OneWay, Defiant, 130.f, 1000., false, 0., FlowTuning));
	TestFalse(TEXT("A law-abiding agent: never"), CrowdZoneFlow::ShouldGoAgainstFlow(Corridor1Way, FCrowdLanePreference(), 130.f, 1000., false, 0., FlowTuning));
	TestTrue(TEXT("No way round: against it"), CrowdZoneFlow::ShouldGoAgainstFlow(Corridor1Way, Defiant, 130.f, 1000., false, 0., FlowTuning));
	TestFalse(TEXT("A short way round: round"), CrowdZoneFlow::ShouldGoAgainstFlow(Corridor1Way, Defiant, 130.f, 1000., true, 500., FlowTuning));
	TestTrue(TEXT("A long way round: against it"), CrowdZoneFlow::ShouldGoAgainstFlow(Corridor1Way, Defiant, 130.f, 1000., true, 1500., FlowTuning));
	FCrowdZoneSettings Escalator = Corridor1Way;
	Escalator.BeltCmPerSecond = 120.f;
	TestFalse(TEXT("A belt nearly as fast as it walks: never against it, even with no way round"),
		CrowdZoneFlow::ShouldGoAgainstFlow(Escalator, Defiant, 130.f, 1000., false, 0., FlowTuning));
	Escalator.BeltCmPerSecond = 30.f;
	TestFalse(TEXT("A slow belt: the time it loses counts against going that way"), CrowdZoneFlow::ShouldGoAgainstFlow(Escalator, Defiant, 130.f, 1000., true, 1200., FlowTuning));

	// What each flow does
	TestTrue(TEXT("Two-way: lanes both ways, no arrow"), CrowdZoneFlow::HasLanesBothWays(ECrowdLaneFlow::TwoWay) && !CrowdZoneFlow::IsDirectional(ECrowdLaneFlow::TwoWay));
	TestTrue(TEXT("One-way: one way, an arrow, never turns"), CrowdZoneFlow::IsDirectional(ECrowdLaneFlow::OneWay) && !CrowdZoneFlow::CanTurn(ECrowdLaneFlow::OneWay)
		&& !CrowdZoneFlow::CountsAgentsInside(ECrowdLaneFlow::OneWay));
	TestTrue(TEXT("Alternating: turns, counts who's inside, claims at a crowd's pace"), CrowdZoneFlow::CanTurn(ECrowdLaneFlow::Alternating)
		&& CrowdZoneFlow::CountsAgentsInside(ECrowdLaneFlow::Alternating) && CrowdZoneFlow::ClaimsAtCrowdPace(ECrowdLaneFlow::Alternating));

	// Already in a zone (its route starts or ends there): let out whichever way
	TestTrue(TEXT("In a one-way zone: let out against it"), CrowdZoneFlow::DecideAccess(OneWay, 1, State, -1, true, 0, 0., FlowTuning) == ECrowdZoneAccess::Allowed);

	// One-way lanes all go along the line; a path the other way runs along the zone but has no lane its way
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdZoneSubsystem* Zones = TestWorld.World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
	const TArray<FVector> Line{ FVector(0., 0., 0.), FVector(1000., 0., 0.) };
	FCrowdZoneSettings Travelator = OneWay;
	Travelator.BeltCmPerSecond = 60.f;
	const int32 Corridor = Zones->AddCorridor(Line, 380.f, Travelator);
	Zones->ApplyChanges();
	const FZoneGraphStorage* Storage = Zones->GetStorage(Corridor);
	if (!TestNotNull(TEXT("One-way zone has lanes"), Storage)) return false;
	TestEqual(TEXT("Four lanes"), Storage->Lanes.Num(), 4);
	bool bAllAlong = true;
	for (const FZoneLaneData& Lane : Storage->Lanes) bAllAlong &= (Storage->LanePoints[Lane.PointsEnd - 1] - Storage->LanePoints[Lane.PointsBegin]).X > 0.;
	TestTrue(TEXT("All along the line"), bAllAlong);
	FCrowdZoneHit Hit;
	TestTrue(TEXT("Along it: four lanes"), Zones->FindZoneHit({ FVector(-500., 0., 0.), FVector(1500., 0., 0.) }, {}, Hit) && Hit.Lanes.Num() == 4 && Hit.Run.Direction == 1);
	TestTrue(TEXT("Against it: runs along it, no lane"), Zones->FindZoneHit({ FVector(1500., 0., 0.), FVector(-500., 0., 0.) }, {}, Hit) && Hit.Lanes.IsEmpty() && Hit.Run.Direction == -1);

	// Belts carry agents along the lane they're on, whichever way they walk (against it, they're slowed)
	FVector Belt;
	TestTrue(TEXT("On the travelator: carried along it"), Zones->HasBelts() && Zones->GetBeltVelocity(FVector(500., 50., 0.), Belt)
		&& Belt.Equals(FVector(60., 0., 0.), 0.1));
	TestFalse(TEXT("Off its end: not carried"), Zones->GetBeltVelocity(FVector(1100., 0., 0.), Belt));
	// Escalator etiquette (as in Singapore): the left half (rounded up) of the lanes going each way is for standing, the rest
	// for walking; the brisk and impatient walk, the others stand
	UCrowdZoneSubsystem::FBeltLane BeltLane;
	TestTrue(TEXT("Left of the way it goes (-Y going +X): a standing lane"), Zones->GetBeltVelocity(FVector(500., -142., 0.), Belt, FMassEntityHandle(), &BeltLane)
		&& BeltLane.bStanding && !BeltLane.bRouteLane);
	TestTrue(TEXT("The inner left one too"), Zones->GetBeltVelocity(FVector(500., -47., 0.), Belt, FMassEntityHandle(), &BeltLane) && BeltLane.bStanding);
	TestTrue(TEXT("Right of the middle: walking lanes"), Zones->GetBeltVelocity(FVector(500., 47., 0.), Belt, FMassEntityHandle(), &BeltLane) && !BeltLane.bStanding
		&& Zones->GetBeltVelocity(FVector(500., 142., 0.), Belt, FMassEntityHandle(), &BeltLane) && !BeltLane.bStanding);
	{
		// One, two or three lanes one way: one, one, two of them standing (a one-lane escalator: everyone stands)
		const TArray<FVector> Side{ FVector(0., 3000., 0.), FVector(1000., 3000., 0.) };
		FCrowdZoneSettings Counted = Travelator;
		Counted.LaneCount = 1;
		const int32 Narrow = Zones->AddCorridor(Side, 380.f, Counted);
		for (const TPair<int32, int32>& LanesStanding : { TPair<int32, int32>(1, 1), TPair<int32, int32>(2, 1), TPair<int32, int32>(3, 2) }) {
			Counted.LaneCount = LanesStanding.Key;
			Zones->UpdateCorridor(Narrow, Side, 380.f, Counted);
			Zones->ApplyChanges();
			const FZoneGraphStorage* Counting = Zones->GetStorage(Narrow);
			const TArray<bool> Standing = Counting ? CrowdLaneRouting::StandingLanes(*Counting, Side) : TArray<bool>();
			TestTrue(FString::Printf(TEXT("%d lanes: %d standing"), LanesStanding.Key, LanesStanding.Value), Standing.Num() == LanesStanding.Key
				&& Algo::Count(Standing, true) == LanesStanding.Value);
		}
		Zones->RemoveZone(Narrow);
		Zones->ApplyChanges();
	}
	// Who walks: Pace × (1 − Patience) at least WalkerThreshold (a local tuning: the project's can be tuned)
	FCrowdBeltTuning Belts;
	Belts.WalkerThreshold = 0.77f;
	TestTrue(TEXT("In a hurry (brisk, impatient): walks"), Belts.WalksOnBelts(0.95f, 0.1f));
	TestFalse(TEXT("Patient: stands"), Belts.WalksOnBelts(0.9f, 0.9f));
	TestFalse(TEXT("Slow: stands"), Belts.WalksOnBelts(0.1f, 0.1f));
	TestFalse(TEXT("Middling (0.5, 0.5): stands, as most do"), Belts.WalksOnBelts(0.5f, 0.5f));
	// Standing: only on its route's lane, going the belt's way; then on a standing lane, or anywhere if it isn't a walker
	FCrowdPersonality Hurried;
	Hurried.Pace = 0.95f;
	Hurried.Patience = 0.1f;
	const FCrowdLanePreference BeltWalker = FCrowdLanePreference::FromPersonality(Hurried, FCrowdFlowTuning(), Belts);
	const FCrowdLanePreference Stander = FCrowdLanePreference::FromPersonality(FCrowdPersonality(), FCrowdFlowTuning(), Belts);
	TestTrue(TEXT("From its personality: walker or not"), BeltWalker.bWalksOnBelts && !Stander.bWalksOnBelts);
	TestTrue(TEXT("A walker walks on the walking side, stands on the standing side"), !BeltWalker.StandsOnBelt(true, false, true, false) && BeltWalker.StandsOnBelt(true, true, true, false));
	TestTrue(TEXT("A stander stands on either side"), Stander.StandsOnBelt(true, false, true, false) && Stander.StandsOnBelt(true, true, true, false));
	TestFalse(TEXT("Going against the belt: walks (not carried back out)"), Stander.StandsOnBelt(true, true, false, false));
	TestFalse(TEXT("No lane of its route here (crossing it, against its flow): walks"), Stander.StandsOnBelt(false, true, true, false));
	TestFalse(TEXT("At the belt's end: walks off (up to speed as it leaves)"), Stander.StandsOnBelt(true, true, true, true));
	// Keeping to its lane (a belt going +X): pulled back towards the lane's line from either side, at most Speed × DeltaTime,
	// never into the band; nothing within it; no sideways velocity left
	const FVector AlongX(100., 0., 0.);
	TestTrue(TEXT("Lane keeping: 30 cm to +Y, back 6 cm"), CrowdLaneRouting::LaneKeepStep(FVector(0., 30., 0.), AlongX, 8., 60., 0.1).Equals(FVector(0., -6., 0.), 0.01));
	TestTrue(TEXT("Lane keeping: 30 cm to -Y, back 6 cm"), CrowdLaneRouting::LaneKeepStep(FVector(0., -30., 0.), AlongX, 8., 60., 0.1).Equals(FVector(0., 6., 0.), 0.01));
	TestTrue(TEXT("Lane keeping: within the band, left alone"), CrowdLaneRouting::LaneKeepStep(FVector(0., 5., 0.), AlongX, 8., 60., 0.1).IsZero());
	TestTrue(TEXT("Lane keeping: a long step stops at the band"), CrowdLaneRouting::LaneKeepStep(FVector(0., 10., 0.), AlongX, 8., 60., 1.).Equals(FVector(0., -2., 0.), 0.01));
	TestTrue(TEXT("Lane keeping: no sideways velocity left"), CrowdLaneRouting::WithoutAcross(FVector(80., 25., 0.), AlongX).Equals(FVector(80., 0., 0.), 0.01));
	FCrowdZoneSettings TwoWayBelt = TwoWay;
	TwoWayBelt.BeltCmPerSecond = 60.f;
	Zones->UpdateCorridor(Corridor, Line, 380.f, TwoWayBelt);
	Zones->ApplyChanges();
	// Keeping left: going +X on the -Y side, -X on the +Y side
	TestTrue(TEXT("Two-way: the +Y side's lanes carry towards -X"), Zones->GetBeltVelocity(FVector(500., 60., 0.), Belt) && Belt.Equals(FVector(-60., 0., 0.), 0.1));
	TestTrue(TEXT("Two-way: the -Y side's towards +X"), Zones->GetBeltVelocity(FVector(500., -60., 0.), Belt) && Belt.Equals(FVector(60., 0., 0.), 0.1));
	TestFalse(TEXT("Two-way: right between the two ways, on neither"), Zones->GetBeltVelocity(FVector(500., 5., 0.), Belt));
	// Each way's standing lane is left of its own way: the outer lane either side
	TestTrue(TEXT("Two-way: going +X, its outer (-Y) lane stands"), Zones->GetBeltVelocity(FVector(500., -142., 0.), Belt, FMassEntityHandle(), &BeltLane) && BeltLane.bStanding);
	TestTrue(TEXT("Two-way: going -X, its outer (+Y) lane stands"), Zones->GetBeltVelocity(FVector(500., 142., 0.), Belt, FMassEntityHandle(), &BeltLane) && BeltLane.bStanding);
	TestTrue(TEXT("Two-way: the inner lanes walk"), Zones->GetBeltVelocity(FVector(500., -47., 0.), Belt, FMassEntityHandle(), &BeltLane) && !BeltLane.bStanding
		&& Zones->GetBeltVelocity(FVector(500., 47., 0.), Belt, FMassEntityHandle(), &BeltLane) && !BeltLane.bStanding);
	// An agent whose route takes a lane is carried that lane's way wherever it is across the zone: one coming down a two-way
	// escalator onto the up side (or pushed there) isn't carried back up and out
	int32 TowardsMinusX = INDEX_NONE;
	const FZoneGraphStorage* TwoWayStorage = Zones->GetStorage(Corridor);	// Rebuilt: not the one-way zone's storage
	for (int32 LaneIndex = 0; TwoWayStorage && LaneIndex < TwoWayStorage->Lanes.Num(); ++LaneIndex) {
		const FZoneLaneData& Lane = TwoWayStorage->Lanes[LaneIndex];
		if ((TwoWayStorage->LanePoints[Lane.PointsEnd - 1] - TwoWayStorage->LanePoints[Lane.PointsBegin]).X < 0.) TowardsMinusX = LaneIndex;
	}
	const FMassEntityHandle Rider(3, 1);
	if (TestTrue(TEXT("A lane towards -X"), TowardsMinusX != INDEX_NONE)) {
		Zones->ClaimLanes(Rider, { FCrowdLaneClaim{ FCrowdLaneKey{ Corridor, TowardsMinusX }, 1e6 } });
		TestTrue(TEXT("Its route's lane: on the +X side, still carried towards -X"), Zones->GetBeltVelocity(FVector(500., -60., 0.), Belt, Rider)
			&& Belt.Equals(FVector(-60., 0., 0.), 0.1));
		TestTrue(TEXT("... and between the two ways too"), Zones->GetBeltVelocity(FVector(500., 5., 0.), Belt, Rider) && Belt.Equals(FVector(-60., 0., 0.), 0.1));
		// How far it is from the end its lane leaves by (going -X: the X = 0 end), for stepping off
		TestTrue(TEXT("Its route's lane: 3 m from the end it leaves by"), Zones->GetBeltVelocity(FVector(300., 60., 0.), Belt, Rider, &BeltLane)
			&& BeltLane.bRouteLane && FMath::IsNearlyEqual(BeltLane.DistanceToEnd, 300., 1.));
		// ... and how far across from its lane's line, for keeping to it
		// (its lane runs straight along X: the offset is straight across, flat)
		const double RiderLaneY = TwoWayStorage->LanePoints[TwoWayStorage->Lanes[TowardsMinusX].PointsBegin].Y;
		const bool bFromLane = Zones->GetBeltVelocity(FVector(300., 160., 0.), Belt, Rider, &BeltLane);
		TestTrue(FString::Printf(TEXT("Its route's lane: how far across from it (%s, lane at Y %.0f)"), *BeltLane.OffsetFromLane.ToCompactString(), RiderLaneY),
			bFromLane && FMath::IsNearlyZero(BeltLane.OffsetFromLane.X, 0.5) && BeltLane.OffsetFromLane.Z == 0.
			&& FMath::IsNearlyEqual(BeltLane.OffsetFromLane.Y, 160. - RiderLaneY, 0.5));
		// Waiting to get on (before the mouth its lane goes in by, the X = 1000 end, or just inside) isn't stuck; well along it,
		// or with no lane of it on its route, it isn't waiting for it
		TestTrue(TEXT("Before its mouth: waiting for the belt"), Zones->IsWaitingForBelt(Rider, FVector(1200., 100., 0.)));
		TestFalse(TEXT("Far beyond its side: not waiting for it"), Zones->IsWaitingForBelt(Rider, FVector(1200., 700., 0.)));
		TestTrue(TEXT("Just inside it: still"), Zones->IsWaitingForBelt(Rider, FVector(950., 60., 0.)));
		TestFalse(TEXT("Well along it: not waiting"), Zones->IsWaitingForBelt(Rider, FVector(500., 60., 0.)));
		TestFalse(TEXT("At the other end (where its lane leaves): not waiting"), Zones->IsWaitingForBelt(Rider, FVector(-100., 60., 0.)));
		TestFalse(TEXT("No lane of it on its route: not waiting"), Zones->IsWaitingForBelt(FMassEntityHandle(4, 1), FVector(1200., 100., 0.)));
		TestTrue(TEXT("An agent with no route through it: by its side"), Zones->GetBeltVelocity(FVector(500., -60., 0.), Belt, FMassEntityHandle(4, 1))
			&& Belt.Equals(FVector(60., 0., 0.), 0.1));
		Zones->ReleaseLanes(Rider);
	}
	FVector OnLane;
	TestTrue(TEXT("Nearest lane's way, on a lane's segment"), CrowdLaneRouting::NearestLaneDirection(*Zones->GetStorage(Corridor), FVector(500., -60., 0.), OnLane)
		&& OnLane.Equals(FVector(1., 0., 0.), 0.01));
	Zones->UpdateCorridor(Corridor, Line, 380.f, TwoWay);
	Zones->ApplyChanges();
	TestFalse(TEXT("No belt speed: no belts"), Zones->HasBelts());

	// An escalator: a sloping zone, in it along the slope only, up to its top end
	const TArray<FVector> Ramp{ FVector(0., 0., 0.), FVector(1000., 0., 500.) };
	TestTrue(TEXT("Halfway up the escalator: in it"), CrowdLaneRouting::IsInZone(Ramp, 200.f, FVector(500., 0., 250.), FCrowdLaneLayoutTuning().FloorTolerance));
	TestFalse(TEXT("On the floor under it: not in it"), CrowdLaneRouting::IsInZone(Ramp, 200.f, FVector(500., 0., 0.), FCrowdLaneLayoutTuning().FloorTolerance));
	TestTrue(TEXT("Near its top: in it"), CrowdLaneRouting::IsInZone(Ramp, 200.f, FVector(950., 0., 475.), FCrowdLaneLayoutTuning().FloorTolerance));
	TestFalse(TEXT("On the landing past its top: not in it"), CrowdLaneRouting::IsInZone(Ramp, 200.f, FVector(1100., 0., 500.), FCrowdLaneLayoutTuning().FloorTolerance));
	TestEqual(TEXT("Depth in from the end it's entered by: along"), CrowdLaneRouting::DepthInZone(Line, FVector(100., 50., 0.), 1), 100., 0.1);
	TestEqual(TEXT("... against"), CrowdLaneRouting::DepthInZone(Line, FVector(100., 50., 0.), -1), 900., 0.1);

	// An alternating zone switches once nobody is in it: not while an agent stands in it, then its lanes are rebuilt the
	// other way, and the old way can't turn it straight back
	FCrowdZoneSettings Gantry = Alternating;
	Zones->UpdateCorridor(Corridor, Line, 380.f, Gantry);
	Zones->ApplyChanges();
	TestTrue(TEXT("Counts agents in alternating zones"), Zones->WantsAgentLocations());
	const FMassEntityHandle Agent(1, 1);
	const auto LanesGo = [&]() {
		const FZoneGraphStorage* Built = Zones->GetStorage(Corridor);
		double Way = 0.;
		for (const FZoneLaneData& Lane : Built->Lanes) Way += (Built->LanePoints[Lane.PointsEnd - 1] - Built->LanePoints[Lane.PointsBegin]).X;
		return FMath::Sign(Way);
	};
	TestEqual(TEXT("Alternating: starts along its line"), LanesGo(), 1.);
	const FMassEntityHandle Walker(3, 1), Waiter(4, 1), Waiter2(5, 1);
	Zones->CountAgents({ { Walker, FVector(500., 0., 0.), true } });
	TestTrue(TEXT("Someone going through it: the other way waits"), Zones->CheckAccess(Corridor, -1, Agent, false, 100.) == ECrowdZoneAccess::Wait);
	Zones->Tick(0.f);
	TestEqual(TEXT("... and it doesn't switch"), LanesGo(), 1.);
	Zones->CountAgents({ { Walker, FVector(500., 0., 0.), false } });
	TestTrue(TEXT("Someone only standing in it (lingering): it counts as empty"), Zones->CheckAccess(Corridor, -1, Agent, false, 100.) == ECrowdZoneAccess::Wait
		&& Zones->WantsAgentLocations());
	Zones->Tick(0.f);
	TestEqual(TEXT("... so it switches"), LanesGo(), -1.);
	// Back the first way for the rest
	Zones->UpdateCorridor(Corridor, Line, 380.f, OneWay);
	Zones->ApplyChanges();
	Zones->UpdateCorridor(Corridor, Line, 380.f, Gantry);
	Zones->ApplyChanges();
	TestEqual(TEXT("Made alternating again: starts along its line"), LanesGo(), 1.);
	Zones->CountAgents({ { Waiter, FVector(100., 0., 0.), true }, { Waiter2, FVector(900., 0., 0.), true } });
	TestTrue(TEXT("Agents only at its entrances (waiting there): it counts as empty, the other way waits for its lanes"), Zones->CheckAccess(Corridor, -1, Agent, false, 100.) == ECrowdZoneAccess::Wait);
	Zones->Tick(0.f);
	TestEqual(TEXT("... which are rebuilt its way"), LanesGo(), -1.);
	TestEqual(TEXT("Its arrow's way turned too"), Zones->GetFlowDirection(Corridor), -1);
	TestTrue(TEXT("Now it's let in"), Zones->CheckAccess(Corridor, -1, Agent, false, TestWorld.World->GetTimeSeconds()) == ECrowdZoneAccess::Allowed);
	Zones->CheckAccess(Corridor, 1, FMassEntityHandle(2, 1), false, TestWorld.World->GetTimeSeconds());
	Zones->Tick(0.f);
	TestEqual(TEXT("Just turned: the old way can't turn it straight back"), LanesGo(), -1.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPersonalityRoll, "CrowdCrush.Personality.Roll", CC_TEST_FLAGS)
bool FCrowdCrushPersonalityRoll::RunTest(const FString& Parameters) {
	UCrowdPersonalityProfile* Profile = NewObject<UCrowdPersonalityProfile>(GetTransientPackage(), TEXT("PP_Tester"));
	Profile->WalkSpeed = FFloatInterval(0.8f, 1.0f);
	Profile->PersonalSpace = FFloatInterval(0.4f, 0.5f);
	Profile->Curiosity = FCrowdFloatRange(0.9f, 1.f);

	for (int32 i{}; i < 20; ++i) {
		const FCrowdPersonality Rolled = Profile->Roll();
		// Stats are rolled in m and stored in cm, the units the movement and collision code use
		TestTrue(TEXT("Walk speed in range, cm/s"), Rolled.WalkSpeed >= 80.f && Rolled.WalkSpeed <= 100.f);
		TestTrue(TEXT("Personal space in range, cm"), Rolled.PersonalSpace >= 40.f && Rolled.PersonalSpace <= 50.f);
		TestTrue(TEXT("Trait in range"), Rolled.Curiosity >= 0.9f && Rolled.Curiosity <= 1.f);
	}
	TestEqual(TEXT("Neutral personality sets no stats"), FCrowdPersonality{}.WalkSpeed, 0.f);

	// Linger/Wander rolls: by the trait, but never while it's trying to get somewhere after a failed walk (a jammed agent
	// that wandered stayed stuck)
	FCrowdAgentFragment Agent;
	Agent.Personality.Curiosity = 1.f;
	FPersonalityRollInstanceData Roll;
	Roll.ChanceAtOne = 0.5f;
	// Whether the agent is hurried (its seed's roll) is tested by CrowdCrush.Hurry.Passes; here it is left out, so the default seed does not decide this test
	Roll.bNotWhenHurried = false;
	TestTrue(TEXT("Curious: passes under its chance"), FPersonalityRollCondition::Passes(Agent, Roll, 0.4f));
	TestFalse(TEXT("... not over it"), FPersonalityRollCondition::Passes(Agent, Roll, 0.6f));
	Agent.bLastWalkFailed = true;
	TestFalse(TEXT("After a failed walk: never"), FPersonalityRollCondition::Passes(Agent, Roll, 0.f));
	// Seeded: the same stream state rolls the same personality (a spawner resumed by the replay rolls its agents again)
	const FCrowdPersonality First = Profile->Roll(FRandomStream(1234));
	const FCrowdPersonality Again = Profile->Roll(FRandomStream(1234));
	TestTrue(TEXT("Same seed, same personality"), First.WalkSpeed == Again.WalkSpeed && First.PersonalSpace == Again.PersonalSpace
		&& First.Curiosity == Again.Curiosity && First.Patience == Again.Patience);
	TestTrue(TEXT("Another seed, another personality"), Profile->Roll(FRandomStream(98765)).WalkSpeed != First.WalkSpeed);

	TestEqual(TEXT("Display name from the asset name"), Profile->GetDisplayName(), FString(TEXT("Tester")));
	Profile->DisplayName = TEXT("Test passenger");
	TestEqual(TEXT("Display name when set"), Profile->GetDisplayName(), FString(TEXT("Test passenger")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushStepsFinished, "CrowdCrush.Waypoints.StepsFinished", CC_TEST_FLAGS)
bool FCrowdCrushStepsFinished::RunTest(const FString& Parameters) {
	FControllerEntry Walk;
	Walk.Fragment.InitializeAs<FControllerFloorFragment>();
	FControllerEntry End;
	End.Fragment.InitializeAs<FControllerEndFragment>();

	// What a spawner makes: walk, walk, End. An agent at the End step despawns (before this, no state matched it and it stood forever)
	const TArray<FControllerEntry> Steps{ Walk, Walk, End };
	TestFalse(TEXT("First walk"), IsControllerSequenceFinished(Steps, 0));
	TestFalse(TEXT("Second walk"), IsControllerSequenceFinished(Steps, 1));
	TestTrue(TEXT("At End"), IsControllerSequenceFinished(Steps, 2));
	TestTrue(TEXT("Past the last step"), IsControllerSequenceFinished(Steps, 3));
	TestTrue(TEXT("List without End, past its last step"), IsControllerSequenceFinished(TArray<FControllerEntry>{ Walk }, 1));
	TestTrue(TEXT("Empty list"), IsControllerSequenceFinished(TArray<FControllerEntry>{}, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutSpawners, "CrowdCrush.Layout.Spawners", CC_TEST_FLAGS)
bool FCrowdCrushLayoutSpawners::RunTest(const FString& Parameters) {
	// A spawner and a waypoint the "level" already contains when play begins
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		World.SpawnActor<ASpawnerWaypoint>(FVector(100, 0, 0), FRotator::ZeroRotator);
	});
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	const int32 Spawner = Layout->FindObjectType(TEXT("Spawner"));

	TestEqual(TEXT("Level spawner adopted"), Layout->GetObjectCountOfType(Spawner), 1);
	if (Layout->GetObjects().IsEmpty()) return false;
	TestEqual(TEXT("Listed by the name steps use"), Layout->GetObjectName(Layout->GetObjects()[0]), FString(TEXT("SpawnerWaypoint_0")));

	AActor* Placed = Layout->SpawnObject(Spawner, FVector(500, 0, 0));
	if (!TestNotNull(TEXT("Spawner placed"), Placed)) return false;
	TestTrue(TEXT("Is an ASpawnerWaypoint"), Placed->IsA<ASpawnerWaypoint>());
	// If /Game/CustomBlueprints/spawnerwaypointbp is missing or renamed the type silently falls back to the bare C++ class
	TestTrue(TEXT("spawnerwaypointbp was found (not the bare C++ class)"), Placed->GetClass() != ASpawnerWaypoint::StaticClass());
	TestTrue(TEXT("Has a clickable marker"), Placed->GetComponentsBoundingBox(true).IsValid != 0);
	// A mesh that cuts the navmesh where agents spawn strands them there
	TInlineComponentArray<UPrimitiveComponent*> Primitives(Placed);
	for (const UPrimitiveComponent* Primitive : Primitives) {
		TestFalse(FString::Printf(TEXT("%s doesn't affect the navmesh"), *Primitive->GetName()), Primitive->CanEverAffectNavigation());
	}
	// ASpawnerWaypoint::UpdateSpawnAreaDisplay calls it by name: renaming it in the Blueprint stops the area redrawing while paused
	const UFunction* UpdatePlaneScale = Placed->FindFunction(TEXT("UpdatePlaneScale"));
	TestTrue(TEXT("spawnerwaypointbp has UpdatePlaneScale() with no parameters"), UpdatePlaneScale && UpdatePlaneScale->NumParms == 0);

	// The drawn area matches where agents spawn: spawnLength along X (the arrow), spawnWidth along Y
	ASpawnerWaypoint* PlacedSpawner = CastChecked<ASpawnerWaypoint>(Placed);
	PlacedSpawner->spawnLength = 6.f;
	PlacedSpawner->spawnWidth = 1.f;
	PlacedSpawner->UpdateSpawnAreaDisplay();
	bool bDrawsArea = false;
	for (const UPrimitiveComponent* Primitive : Primitives) {
		const FVector Extent = Primitive->Bounds.BoxExtent;
		bDrawsArea |= FMath::IsNearlyEqual(Extent.X, 300.0, 1.0) && FMath::IsNearlyEqual(Extent.Y, 50.0, 1.0);
	}
	TestTrue(TEXT("Draws a 6 m (X) x 1 m (Y) area"), bDrawsArea);
	const UArrowComponent* Arrow = Placed->FindComponentByClass<UArrowComponent>();
	TestTrue(TEXT("Arrow points along X"), Arrow && Arrow->GetForwardVector().Equals(FVector::ForwardVector, 0.01));
	TestNotNull(TEXT("Gets the default agent config"), CastChecked<ASpawnerWaypoint>(Placed)->entityConfig.Get());
	TestTrue(TEXT("Counts for the layout bounds"), Layout->GetLayoutBounds().IsInsideXY(FVector(500, 0, 0)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSpawnerAgents, "CrowdCrush.Spawner.SpawnCountAndDelete", CC_TEST_FLAGS)
bool FCrowdCrushSpawnerAgents::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	UMassEntitySubsystem* MassSubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Mass entity subsystem exists"), MassSubsystem)) return false;

	ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Spawner")), FVector::ZeroVector));
	if (!TestNotNull(TEXT("Spawner placed"), Spawner) || !TestNotNull(TEXT("Has an agent config"), Spawner->entityConfig.Get())) return false;

	// Without steps it spawns nothing (the timer is checked before it counts the tick, so the second tick is the first batch)
	Spawner->Tick(Spawner->spawnDelay + 0.1f);
	Spawner->Tick(Spawner->spawnDelay + 0.1f);
	TestEqual(TEXT("No steps, no agents"), Spawner->GetAgentCount(), 0);

	// "Add step" gives a walk (no target yet), then Despawn stays last
	Spawner->AddWalkStep();
	Spawner->controllers.AddDefaulted_GetRef().Fragment.InitializeAs<FControllerEndFragment>();
	Spawner->AddWalkStep();
	if (!TestEqual(TEXT("Three steps"), Spawner->controllers.Num(), 3)) return false;
	TestTrue(TEXT("New walks go before the Despawn"), Spawner->controllers[1].IsStep<FControllerFloorFragment>());
	TestTrue(TEXT("Despawn stays last"), Spawner->controllers.Last().IsStep<FControllerEndFragment>());

	// A walk with no target yet spawns nothing: those agents would keep the empty step and wait forever
	Spawner->batchCount = 3;
	Spawner->Tick(Spawner->spawnDelay + 0.1f);
	TestEqual(TEXT("Walk without a target, no agents"), Spawner->GetAgentCount(), 0);

	// Once every walk has a target: a batch every spawnDelay
	ABaseWaypoint* Target = Cast<ABaseWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Waypoint")), FVector(1000, 0, 0)));
	if (!TestNotNull(TEXT("Target placed"), Target)) return false;
	for (FControllerEntry& Step : Spawner->controllers) {
		if (!Step.IsStep<FControllerFloorFragment>()) continue;
		Step.ActorClass = Target->GetRegisteredClass();
		Step.Name = Target->GetWaypointName();
	}
	// A 4 m long, 0 m wide area turned a quarter: agents start on a line along Y, not X
	Spawner->SetActorRotation(FRotator(0.0, 90.0, 0.0));
	Spawner->spawnLength = 4.f;
	Spawner->spawnWidth = 0.f;
	Spawner->Tick(Spawner->spawnDelay + 0.1f);
	TestEqual(TEXT("One batch"), Spawner->GetAgentCount(), 3);
	Spawner->Tick(Spawner->spawnDelay);
	TestEqual(TEXT("Two batches"), Spawner->GetAgentCount(), 6);

	// Every agent got the step index and the first step (a walk); deleting the spawner removes them all
	FMassEntityQuery StepAgents;
	StepAgents.Initialize(MassSubsystem->GetMutableEntityManager().AsShared());
	StepAgents.AddRequirement<FControllerIndexFragment>(EMassFragmentAccess::ReadOnly);
	StepAgents.AddRequirement<FControllerFloorFragment>(EMassFragmentAccess::ReadOnly);
	TestEqual(TEXT("Agents are on their first step"), StepAgents.GetNumMatchingEntities(), 6);

	FMassEntityQuery SpawnedAgents;
	SpawnedAgents.Initialize(MassSubsystem->GetMutableEntityManager().AsShared());
	SpawnedAgents.AddRequirement<FControllerIndexFragment>(EMassFragmentAccess::ReadOnly);
	SpawnedAgents.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	FMassExecutionContext Context = MassSubsystem->GetMutableEntityManager().CreateExecutionContext(0.f);
	SpawnedAgents.ForEachEntityChunk(Context, [this](FMassExecutionContext& Chunk) {
		for (const FTransformFragment& Transform : Chunk.GetFragmentView<FTransformFragment>()) {
			const FVector Location = Transform.GetTransform().GetLocation();
			TestTrue(TEXT("Starts in the turned spawn area"), FMath::Abs(Location.X) < 1.0 && FMath::Abs(Location.Y) <= 200.0 + 1.0);
		}
	});
	Layout->DeleteObject(Spawner);
	TestEqual(TEXT("Deleting the spawner removes its agents"), StepAgents.GetNumMatchingEntities(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSpawnerPause, "CrowdCrush.Spawner.PauseSpawning", CC_TEST_FLAGS)
bool FCrowdCrushSpawnerPause::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	const int32 SpawnerType = Layout->FindObjectType(TEXT("Spawner"));
	ASpawnerWaypoint* Paused = Cast<ASpawnerWaypoint>(Layout->SpawnObject(SpawnerType, FVector::ZeroVector));
	ASpawnerWaypoint* Running = Cast<ASpawnerWaypoint>(Layout->SpawnObject(SpawnerType, FVector(0, 500, 0)));
	ABaseWaypoint* Target = Cast<ABaseWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Waypoint")), FVector(1000, 0, 0)));
	if (!TestNotNull(TEXT("Spawners placed"), Paused) || !TestNotNull(TEXT("Spawners placed"), Running)
		|| !TestNotNull(TEXT("Target placed"), Target)) return false;

	// Both: walk to the target, then despawn
	for (ASpawnerWaypoint* Spawner : { Paused, Running }) {
		Spawner->AddWalkStep();
		Spawner->controllers.Last().ActorClass = Target->GetRegisteredClass();
		Spawner->controllers.Last().Name = Target->GetWaypointName();
		Spawner->controllers.AddDefaulted_GetRef().Fragment.InitializeAs<FControllerEndFragment>();
	}

	// One tick each: both timers are now just past spawnDelay, so the next tick would spawn a batch
	// (the timer is checked before it counts the tick)
	Paused->Tick(Paused->spawnDelay + 0.1f);
	Running->Tick(Running->spawnDelay + 0.1f);

	// Each spawner has its own pause: the paused one spawns nothing, the other spawns as usual
	Paused->bSpawningPaused = true;
	Paused->Tick(Paused->spawnDelay + 0.1f);
	Running->Tick(Running->spawnDelay + 0.1f);
	Paused->Tick(Paused->spawnDelay + 0.1f);
	TestEqual(TEXT("Paused spawner spawns nothing"), Paused->GetAgentCount(), 0);
	TestEqual(TEXT("The other one still spawns"), Running->GetAgentCount(), Running->batchCount);

	// Continue: its timer stopped while paused, so it carries on where it was: the batch it was about to spawn
	// comes on the very next tick (a timer started again from 0 would need two)
	Paused->bSpawningPaused = false;
	Paused->Tick(0.1f);
	TestEqual(TEXT("Carries on where it was"), Paused->GetAgentCount(), Paused->batchCount);

	// And the pause didn't count as waiting: a timer that kept running while paused would spawn another batch now
	Paused->Tick(0.1f);
	TestEqual(TEXT("Then waits a full delay"), Paused->GetAgentCount(), Paused->batchCount);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSimulationSpeed, "CrowdCrush.Spawner.SimulationSpeed", CC_TEST_FLAGS)
bool FCrowdCrushSimulationSpeed::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UCrowdSimulationSubsystem* Simulation = World->GetSubsystem<UCrowdSimulationSubsystem>();
	if (!TestNotNull(TEXT("Simulation subsystem exists"), Simulation)) return false;
	AWorldSettings* WorldSettings = World->GetWorldSettings();
	const float LevelMaxFrameTime = WorldSettings->MaxUndilatedFrameTime;

	// The player's camera pawn and the gizmo it owns
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	APawn* Pawn = World->SpawnActor<APawn>();
	FActorSpawnParameters OwnedByPawn;
	OwnedByPawn.Owner = Pawn;
	AActor* Gizmo = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, OwnedByPawn);
	if (!TestNotNull(TEXT("Player spawned"), Controller) || !TestNotNull(TEXT("Pawn spawned"), Pawn) || !TestNotNull(TEXT("Gizmo spawned"), Gizmo)) return false;
	Controller->Possess(Pawn);
	if (!TestTrue(TEXT("The pawn is the player's"), World->GetFirstPlayerController() && World->GetFirstPlayerController()->GetPawn() == Pawn)) return false;

	TestEqual(TEXT("Real time to begin with"), Simulation->GetSpeed(), 1.f);
	Simulation->SetSpeed(4.f);
	TestEqual(TEXT("Four times faster"), Simulation->GetSpeed(), 4.f);
	TestEqual(TEXT("As the world's time dilation"), WorldSettings->GetEffectiveTimeDilation(), 4.f);
	TestEqual(TEXT("The camera keeps real time"), Pawn->CustomTimeDilation, 0.25f);
	TestEqual(TEXT("And the gizmo"), Gizmo->CustomTimeDilation, 0.25f);
	TestEqual(TEXT("A hitch frame simulates at most MaxSimStep with headroom"), WorldSettings->MaxUndilatedFrameTime * 4.f,
		UCrowdSimulationSubsystem::HitchHeadroom * UCrowdSimulationSubsystem::MaxSimStep, 1e-5f);

	// Slow frames hold it back so a frame stays within MaxSimStep; the camera follows
	Simulation->SetSpeed(8.f);
	Simulation->LimitSpeedFor(1.f / 30.f);
	TestEqual(TEXT("30 fps: 3x"), Simulation->GetEffectiveSpeed(), 3.f, 1e-4f);
	TestEqual(TEXT("Asked for stays 8x"), Simulation->GetSpeed(), 8.f);
	TestEqual(TEXT("The camera follows the effective speed"), Pawn->CustomTimeDilation, 1.f / 3.f, 1e-4f);
	Simulation->LimitSpeedFor(1.f / 60.f);
	TestTrue(TEXT("A frame a bit slower than the last one isn't cut short"), WorldSettings->MaxUndilatedFrameTime >= 1.4f / 60.f);
	Simulation->LimitSpeedFor(1.f / 120.f);
	TestEqual(TEXT("120 fps: the full 8x"), Simulation->GetEffectiveSpeed(), 8.f);
	Simulation->LimitSpeedFor(1.f);
	TestEqual(TEXT("Never below real time"), Simulation->GetEffectiveSpeed(), 1.f);

	// Back to real time: the level's own frame limit again
	Simulation->SetSpeed(1.f);
	TestEqual(TEXT("Level's frame limit back"), WorldSettings->MaxUndilatedFrameTime, LevelMaxFrameTime);
	TestEqual(TEXT("Camera at 1 again"), Pawn->CustomTimeDilation, 1.f);
	Simulation->SetSpeed(100.f);
	TestEqual(TEXT("Clamped to the fastest"), Simulation->GetSpeed(), UCrowdSimulationSubsystem::MaxSpeed);
	Simulation->SetSpeed(0.f);
	TestEqual(TEXT("Clamped to the slowest"), Simulation->GetSpeed(), UCrowdSimulationSubsystem::MinSpeed);
	Simulation->LimitSpeedFor(1.f);
	TestEqual(TEXT("Slowed down isn't limited"), Simulation->GetEffectiveSpeed(), UCrowdSimulationSubsystem::MinSpeed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSimulationRestart, "CrowdCrush.Spawner.RestartSimulation", CC_TEST_FLAGS)
bool FCrowdCrushSimulationRestart::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdSimulationSubsystem* Simulation = World->GetSubsystem<UCrowdSimulationSubsystem>();
	UWaypointHandlerSubsystem* Waypoints = World->GetSubsystem<UWaypointHandlerSubsystem>();
	UMassEntitySubsystem* MassSubsystem = World->GetSubsystem<UMassEntitySubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Simulation subsystem exists"), Simulation)
		|| !TestNotNull(TEXT("Waypoint handler exists"), Waypoints) || !TestNotNull(TEXT("Mass entity subsystem exists"), MassSubsystem)) return false;

	const int32 SpawnerType = Layout->FindObjectType(TEXT("Spawner"));
	ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Layout->SpawnObject(SpawnerType, FVector::ZeroVector));
	ASpawnerWaypoint* Paused = Cast<ASpawnerWaypoint>(Layout->SpawnObject(SpawnerType, FVector(0, 500, 0)));
	ABaseWaypoint* Target = Cast<ABaseWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Waypoint")), FVector(1000, 0, 0)));
	if (!TestNotNull(TEXT("Spawners placed"), Spawner) || !TestNotNull(TEXT("Spawners placed"), Paused)
		|| !TestNotNull(TEXT("Target placed"), Target)) return false;
	for (ASpawnerWaypoint* Each : { Spawner, Paused }) {
		Each->AddWalkStep();
		Each->controllers.Last().ActorClass = Target->GetRegisteredClass();
		Each->controllers.Last().Name = Target->GetWaypointName();
		Each->controllers.AddDefaulted_GetRef().Fragment.InitializeAs<FControllerEndFragment>();
	}
	Paused->bSpawningPaused = true;

	// A batch (the timer is checked before it counts the tick, so the second tick spawns it)
	Spawner->batchCount = 2;
	Spawner->Tick(Spawner->spawnDelay + 0.1f);
	Spawner->Tick(Spawner->spawnDelay + 0.1f);
	if (!TestEqual(TEXT("One batch before the restart"), Spawner->GetAgentCount(), 2)) return false;

	// One agent listed as heading to the target, as Claim Waypoint does
	FMassEntityQuery Agents;
	Agents.Initialize(MassSubsystem->GetMutableEntityManager().AsShared());
	Agents.AddRequirement<FControllerIndexFragment>(EMassFragmentAccess::ReadOnly);
	TArray<FMassEntityHandle> Handles;
	FMassExecutionContext Context = MassSubsystem->GetMutableEntityManager().CreateExecutionContext(0.f);
	Agents.ForEachEntityChunk(Context, [&Handles](FMassExecutionContext& Chunk) { Handles.Append(Chunk.GetEntities()); });
	if (!TestEqual(TEXT("Agents found"), Handles.Num(), 2)) return false;
	Waypoints->AddAgentToWaypoint(Target, Handles[0]);

	const FVector TargetLocation = Target->GetActorLocation();
	const int32 NumSteps = Spawner->controllers.Num();
	Simulation->Restart();

	// The crowd is gone; the layout and the spawners' settings are as they were
	TestEqual(TEXT("Agents removed"), Spawner->GetAgentCount(), 0);
	TestEqual(TEXT("No agent entities left"), Agents.GetNumMatchingEntities(), 0);
	TestEqual(TEXT("Waypoint lists no removed agents"), Waypoints->GetNumAgentsOf(Target), 0);
	TestEqual(TEXT("Steps kept"), Spawner->controllers.Num(), NumSteps);
	TestTrue(TEXT("Spawner pause kept"), Paused->bSpawningPaused);
	TestTrue(TEXT("Waypoint still placed where it was"), IsValid(Target) && Target->GetActorLocation().Equals(TargetLocation));
	TestFalse(TEXT("A running simulation keeps running"), Simulation->IsPaused());

	// Its timer starts again from 0: nothing until spawnDelay has passed (the old timer, past spawnDelay, would spawn at once)
	Spawner->Tick(Spawner->spawnDelay - 0.5f);
	Spawner->Tick(1.f);
	TestEqual(TEXT("Nothing before spawnDelay"), Spawner->GetAgentCount(), 0);
	Spawner->Tick(0.1f);
	TestEqual(TEXT("First batch spawnDelay after the restart"), Spawner->GetAgentCount(), 2);
	return true;
}

// Copy / paste (ULayoutClipboard)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushCopyPaste, "CrowdCrush.Layout.CopyPaste", CC_TEST_FLAGS)
bool FCrowdCrushCopyPaste::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutClipboard* Clipboard = TestWorld.World->GetSubsystem<ULayoutClipboard>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Clipboard exists"), Clipboard)
		|| !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)) return false;

	// A resized, turned wall
	AStaticMeshActor* Wall = Cast<AStaticMeshActor>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(0, 0, 0), 30.f));
	if (!TestNotNull(TEXT("Wall placed"), Wall)) return false;
	ULayoutEditorSystem::SetBlockSize(*Wall, FVector(3.0, 0.5, 2.5));
	TestEqual(TEXT("Nothing to paste before a copy"), Clipboard->Paste().Num(), 0);

	// One object: same type, size and rotation, PasteOffset away; the next paste goes as far again
	TestEqual(TEXT("Copies the wall"), Clipboard->Copy({ Wall }), 1);
	const TArray<AActor*> FirstPaste = Clipboard->Paste();
	if (!TestEqual(TEXT("One copy"), FirstPaste.Num(), 1)) return false;
	const AActor* WallCopy = FirstPaste[0];
	TestEqual(TEXT("Same type"), Layout->GetObjects()[Layout->FindObject(WallCopy)].TypeIndex, Layout->FindObjectType(TEXT("Wall")));
	TestTrue(TEXT("Moved by the offset"), WallCopy->GetActorLocation().Equals(Wall->GetActorLocation() + ULayoutClipboard::PasteOffset));
	TestTrue(TEXT("Same rotation"), WallCopy->GetActorQuat().Equals(Wall->GetActorQuat()));
	TestTrue(TEXT("Same size"), WallCopy->GetActorScale3D().Equals(Wall->GetActorScale3D()));
	const TArray<AActor*> SecondPaste = Clipboard->Paste();
	TestTrue(TEXT("Next paste goes further"), SecondPaste.Num() == 1
		&& SecondPaste[0]->GetActorLocation().Equals(Wall->GetActorLocation() + 2.0 * ULayoutClipboard::PasteOffset));

	// A group: a spawner walking to a waypoint, another waypoint it also walks to (not copied), and a gate
	ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Spawner")), FVector(0, 1000, 0)));
	ABaseWaypoint* Target = Cast<ABaseWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Waypoint")), FVector(1000, 1000, 0)));
	ABaseWaypoint* Other = Cast<ABaseWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Waypoint")), FVector(2000, 1000, 0)));
	AThroughputTrigger* Gate = Cast<AThroughputTrigger>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Throughput Gate")), FVector(500, 1000, 0)));
	if (!TestNotNull(TEXT("Spawner placed"), Spawner) || !TestNotNull(TEXT("Target placed"), Target)
		|| !TestNotNull(TEXT("Other placed"), Other) || !TestNotNull(TEXT("Gate placed"), Gate)) return false;
	for (ABaseWaypoint* Walk : { Target, Other }) {
		Spawner->AddWalkStep();
		Spawner->controllers.Last().ActorClass = Walk->GetRegisteredClass();
		Spawner->controllers.Last().Name = Walk->GetWaypointName();
	}
	Spawner->controllers.AddDefaulted_GetRef().Fragment.InitializeAs<FControllerEndFragment>();
	Spawner->batchCount = 4;
	Spawner->spawnDelay = 3.f;
	Spawner->spawnLength = 2.f;
	Spawner->spawnWidth = 1.5f;
	UCrowdPersonalityProfile* Profile = NewObject<UCrowdPersonalityProfile>(GetTransientPackage(), TEXT("PP_CopyTester"));
	Spawner->personality = Profile;
	Gate->SetPlaneSize(FVector2D(600, 300));

	const int32 ObjectsBefore = Layout->GetObjects().Num();
	TestEqual(TEXT("Copies three objects"), Clipboard->Copy({ Spawner, Target, Gate }), 3);
	const TArray<AActor*> GroupPaste = Clipboard->Paste();
	if (!TestEqual(TEXT("Three copies"), GroupPaste.Num(), 3)) return false;
	const ASpawnerWaypoint* SpawnerCopy = Cast<ASpawnerWaypoint>(GroupPaste[0]);
	const ABaseWaypoint* TargetCopy = Cast<ABaseWaypoint>(GroupPaste[1]);
	const AThroughputTrigger* GateCopy = Cast<AThroughputTrigger>(GroupPaste[2]);
	if (!TestNotNull(TEXT("Spawner copied"), SpawnerCopy) || !TestNotNull(TEXT("Waypoint copied"), TargetCopy)
		|| !TestNotNull(TEXT("Gate copied"), GateCopy)) return false;

	TestEqual(TEXT("Spawner: batch count"), SpawnerCopy->batchCount, 4);
	TestEqual(TEXT("Spawner: delay"), SpawnerCopy->spawnDelay, 3.f);
	TestEqual(TEXT("Spawner: area length"), SpawnerCopy->spawnLength, 2.f);
	TestEqual(TEXT("Spawner: area width"), SpawnerCopy->spawnWidth, 1.5f);
	TestTrue(TEXT("Spawner: personality"), SpawnerCopy->personality.Get() == Profile);
	TestTrue(TEXT("Gate: plane size"), GateCopy->PlaneSize.Equals(FVector2D(600, 300)));
	TestNotEqual(TEXT("Waypoint copy has its own name"), TargetCopy->GetWaypointName(), Target->GetWaypointName());
	TestNotEqual(TEXT("Spawner copy has its own name"), SpawnerCopy->GetWaypointName(), Spawner->GetWaypointName());
	if (!TestEqual(TEXT("Spawner: steps"), SpawnerCopy->controllers.Num(), 3)) return false;
	TestEqual(TEXT("Walks to the copied waypoint's copy"), SpawnerCopy->controllers[0].Name, TargetCopy->GetWaypointName());
	TestTrue(TEXT("Same step class"), SpawnerCopy->controllers[0].ActorClass == Target->GetRegisteredClass());
	TestEqual(TEXT("Still walks to the waypoint that wasn't copied"), SpawnerCopy->controllers[1].Name, Other->GetWaypointName());
	TestEqual(TEXT("The original's steps are unchanged"), Spawner->controllers[0].Name, Target->GetWaypointName());

	// One undo takes the whole paste away; redo brings back the same names, and the step still walks to the copy
	// (the undo step is recorded after the steps are switched to the copies)
	const FString TargetCopyName = TargetCopy->GetWaypointName();
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestTrue(TEXT("Undo the paste"), UndoRedoSystem->Undo().bApplied);
	TestEqual(TEXT("All three copies gone"), Layout->GetObjects().Num(), ObjectsBefore);
	const FLayoutUndoResult Redone = UndoRedoSystem->Redo();
	TestTrue(TEXT("Redo the paste"), Redone.bApplied);
	TestEqual(TEXT("All three copies back"), Layout->GetObjects().Num(), ObjectsBefore + 3);
	const ABaseWaypoint* RedoneTarget = nullptr;
	const ASpawnerWaypoint* RedoneSpawner = nullptr;
	for (AActor* Actor : Redone.Changed) {
		if (Cast<ASpawnerWaypoint>(Actor)) {
			RedoneSpawner = Cast<ASpawnerWaypoint>(Actor);
		} else if (Cast<ABaseWaypoint>(Actor)) {
			RedoneTarget = Cast<ABaseWaypoint>(Actor);
		}
	}
	if (!TestNotNull(TEXT("Waypoint copy back"), RedoneTarget) || !TestNotNull(TEXT("Spawner copy back"), RedoneSpawner)) return false;
	TestEqual(TEXT("Waypoint copy keeps its name"), RedoneTarget->GetWaypointName(), TargetCopyName);
	TestTrue(TEXT("Spawner copy still walks to it"), !RedoneSpawner->controllers.IsEmpty() && RedoneSpawner->controllers[0].Name == TargetCopyName);

	// Something that isn't a layout object can't be copied: the last copy stays
	AStaticMeshActor* NotLayout = TestWorld.World->SpawnActor<AStaticMeshActor>();
	TestEqual(TEXT("Nothing copied"), Clipboard->Copy({ NotLayout }), 0);
	TestEqual(TEXT("Still pastes the last copy"), Clipboard->Paste().Num(), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutSpawnerRoundTrip, "CrowdCrush.Layout.SaveLoad.SpawnerRoundTrip", CC_TEST_FLAGS)
bool FCrowdCrushLayoutSpawnerRoundTrip::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	const FString Name = Files.Reserve(TEXT("CrowdCrushTest_Spawners"));
	const int32 Waypoint = Layout->FindObjectType(TEXT("Waypoint"));
	const int32 Spawner = Layout->FindObjectType(TEXT("Spawner"));

	// Waypoint_0 is deleted, so the saved waypoint is Waypoint_1: loading must bring that name back, not renumber it
	AActor* Deleted = Layout->SpawnObject(Waypoint, FVector(0, 0, 0));
	ABaseWaypoint* Target = Cast<ABaseWaypoint>(Layout->SpawnObject(Waypoint, FVector(1000, 0, 0)));
	ASpawnerWaypoint* Source = Cast<ASpawnerWaypoint>(Layout->SpawnObject(Spawner, FVector(-1000, 0, 0)));
	if (!TestNotNull(TEXT("Waypoint placed"), Target) || !TestNotNull(TEXT("Spawner placed"), Source)) return false;
	Layout->DeleteObject(Deleted);
	TestEqual(TEXT("Target name"), Target->GetWaypointName(), FString(TEXT("Waypoint_1")));

	Source->batchCount = 3;
	Source->spawnDelay = 2.5f;
	Source->spawnLength = 4.f;
	Source->spawnWidth = 3.f;
	// One of the shared personalities (UCrowdPersonalityLibrary), referred to by id in the layout
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Personality library exists"), Library)) return false;
	UCrowdPersonalityProfile* TestProfile = Library->Create();
	Library->RenamePersonality(*TestProfile, TEXT("SaveLoadTester"));
	Source->personality = TestProfile;
	FControllerEntry& Walk = Source->controllers.AddDefaulted_GetRef();
	Walk.Fragment.InitializeAs<FControllerFloorFragment>();
	Walk.ActorClass = AWaypoint::StaticClass();
	Walk.Mode = EControllerNameMode::NAME;
	Walk.Name = Target->GetWaypointName();
	Source->controllers.AddDefaulted_GetRef().Fragment.InitializeAs<FControllerEndFragment>();
	const FString SourceName = Source->GetWaypointName();
	Target->SetWaypointSets({ TEXT("Gantry"), TEXT("Entrance") });
	Target->SetArrivalArea(3.f, 2.f);
	Target->SetArrivalTolerance(0.8f);

	FString Message;
	if (!TestTrue(TEXT("Save"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;
	Layout->DeleteAllObjects();
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, Name, Message))) return false;

	ASpawnerWaypoint* Loaded = nullptr;
	const ABaseWaypoint* LoadedTarget = nullptr;
	for (const FLayoutObject& Object : Layout->GetObjects()) {
		Loaded = Loaded ? Loaded : Cast<ASpawnerWaypoint>(Object.Actor);
		LoadedTarget = LoadedTarget ? LoadedTarget : Cast<AWaypoint>(Object.Actor);
	}
	if (!TestNotNull(TEXT("Spawner loaded"), Loaded) || !TestNotNull(TEXT("Waypoint loaded"), LoadedTarget)) return false;
	TestEqual(TEXT("Waypoint keeps its name"), LoadedTarget->GetWaypointName(), FString(TEXT("Waypoint_1")));
	TestEqual(TEXT("Spawner keeps its name"), Loaded->GetWaypointName(), SourceName);
	TestEqual(TEXT("Batch"), Loaded->batchCount, 3);
	TestEqual(TEXT("Delay"), Loaded->spawnDelay, 2.5f);
	TestEqual(TEXT("Spawn area length"), Loaded->spawnLength, 4.f);
	TestEqual(TEXT("Spawn area width"), Loaded->spawnWidth, 3.f);
	TestTrue(TEXT("Personality"), Loaded->personality != nullptr && Loaded->personality->Id == TestProfile->Id
		&& Loaded->personality->GetDisplayName() == TEXT("SaveLoadTester"));
	if (!TestEqual(TEXT("Both steps"), Loaded->controllers.Num(), 2)) return false;
	TestTrue(TEXT("Walk step"), Loaded->controllers[0].Fragment.GetScriptStruct() == FControllerFloorFragment::StaticStruct());
	TestTrue(TEXT("Walk target class"), Loaded->controllers[0].ActorClass == AWaypoint::StaticClass());
	TestEqual(TEXT("Walk target"), Loaded->controllers[0].Name, FString(TEXT("Waypoint_1")));
	TestTrue(TEXT("Walk mode"), Loaded->controllers[0].Mode == EControllerNameMode::NAME);
	TestTrue(TEXT("End step"), Loaded->controllers[1].Fragment.GetScriptStruct() == FControllerEndFragment::StaticStruct());
	UWaypointHandlerSubsystem* Waypoints = TestWorld.World->GetSubsystem<UWaypointHandlerSubsystem>();
	TestTrue(TEXT("The step finds its target"), Waypoints->ChooseRandomWaypoint(Loaded->controllers[0]) == LoadedTarget);

	// The waypoint is back in its sets, so a SET step finds it
	TestEqual(TEXT("Waypoint keeps its sets"), LoadedTarget->WaypointSets, TArray<FString>{ TEXT("Gantry"), TEXT("Entrance") });
	FControllerEntry SetStep = Loaded->controllers[0];
	SetStep.Mode = EControllerNameMode::SET;
	SetStep.Name = TEXT("Entrance");
	TestTrue(TEXT("A SET step finds it"), Waypoints->ChooseRandomWaypoint(SetStep) == LoadedTarget);

	// Its arrival area and tolerance; the spawner (a waypoint too) its defaults
	TestEqual(TEXT("Waypoint keeps its arrival area length"), LoadedTarget->despawnLength, 3.f);
	TestEqual(TEXT("Waypoint keeps its arrival area width"), LoadedTarget->despawnWidth, 2.f);
	TestEqual(TEXT("Waypoint keeps its arrival tolerance"), LoadedTarget->arrivalTolerance, 0.8f);
	TestEqual(TEXT("Spawner's default arrival tolerance"), Loaded->arrivalTolerance, 0.2f);

	// A step type that doesn't exist (renamed, or a hand-edited file) is left out instead of breaking the spawner
	Files.Write(TEXT("CrowdCrushTest_BadStep"), TEXT("{\"Version\":7,\"Objects\":[{\"Type\":\"Spawner\",\"Steps\":[{\"StepType\":\"/Script/Gam300.NoSuchFragment\"},{\"StepType\":\"/Script/Gam300.ControllerEndFragment\"}]}]}"));
	if (!TestTrue(TEXT("Load bad step"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_BadStep"), Message))) return false;
	if (!TestEqual(TEXT("One spawner"), Layout->GetObjects().Num(), 1)) return false;
	const ASpawnerWaypoint* BadStep = Cast<ASpawnerWaypoint>(Layout->GetObjects()[0].Actor);
	if (!TestNotNull(TEXT("Spawner loaded"), BadStep)) return false;
	TestEqual(TEXT("Only the valid step"), BadStep->controllers.Num(), 1);
	// No SpawnArea in the file (made before it was saved): the default area
	TestEqual(TEXT("Default spawn area length"), BadStep->spawnLength, 1.f);
	TestEqual(TEXT("Default spawn area width"), BadStep->spawnWidth, 1.f);
	TestNull(TEXT("No Personality in the file: none"), BadStep->personality.Get());
	// No ArrivalArea / ArrivalTolerance (made before they were saved): the defaults
	TestTrue(TEXT("Default arrival area and tolerance"), BadStep->despawnLength == 1.f && BadStep->despawnWidth == 1.f
		&& BadStep->arrivalTolerance == 0.2f);

	// A personality that isn't a profile (renamed since, or a hand-edited file): the spawner loads without one
	Files.Write(TEXT("CrowdCrushTest_BadPersonality"), TEXT("{\"Version\":8,\"Objects\":[{\"Type\":\"Spawner\",\"Personality\":\"/Game/NoSuchFolder/PP_Nobody.PP_Nobody\"}]}"));
	if (!TestTrue(TEXT("Load bad personality"), FLayoutSaveLoad::Load(*Layout, TEXT("CrowdCrushTest_BadPersonality"), Message))) return false;
	if (!TestEqual(TEXT("One spawner"), Layout->GetObjects().Num(), 1)) return false;
	const ASpawnerWaypoint* BadPersonality = Cast<ASpawnerWaypoint>(Layout->GetObjects()[0].Actor);
	if (TestNotNull(TEXT("Spawner loaded"), BadPersonality)) {
		TestNull(TEXT("No personality"), BadPersonality->personality.Get());
	}
	return true;
}

// What the .exe relies on: the real profiles are found by class in the asset registry (the layout editor's Personality
// list) and a layout brings one back from its real /Game path
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutSpawnerPersonality, "CrowdCrush.Layout.SaveLoad.SpawnerPersonality", CC_TEST_FLAGS)
bool FCrowdCrushLayoutSpawnerPersonality::RunTest(const FString& Parameters) {
	TArray<FAssetData> Assets;
	IAssetRegistry::GetChecked().WaitForCompletion();	// The editor scans assets in the background at startup
	IAssetRegistry::GetChecked().GetAssetsByClass(UCrowdPersonalityProfile::StaticClass()->GetClassPathName(), Assets, true);
	if (!TestTrue(TEXT("Personality profiles in the asset registry"), Assets.Num() > 0)) return false;
	UCrowdPersonalityProfile* Profile = Cast<UCrowdPersonalityProfile>(Assets[0].GetAsset());
	if (!TestNotNull(TEXT("Profile loads"), Profile)) return false;

	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	const FString Name = Files.Reserve(TEXT("CrowdCrushTest_Personality"));
	ASpawnerWaypoint* Source = Cast<ASpawnerWaypoint>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Spawner")), FVector::ZeroVector));
	if (!TestNotNull(TEXT("Spawner placed"), Source)) return false;
	// Spawners use the shared copy of the asset (UCrowdPersonalityLibrary)
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Library exists"), Library)) return false;
	Profile = Library->FindCopyOfAsset(FSoftObjectPath(Profile));
	if (!TestNotNull(TEXT("The shared copy of the profile"), Profile)) return false;
	Source->personality = Profile;

	FString Message;
	if (!TestTrue(TEXT("Save"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;
	Layout->DeleteAllObjects();
	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, Name, Message))) return false;
	if (!TestEqual(TEXT("One spawner"), Layout->GetObjects().Num(), 1)) return false;
	const ASpawnerWaypoint* Loaded = Cast<ASpawnerWaypoint>(Layout->GetObjects()[0].Actor);
	if (TestNotNull(TEXT("Spawner loaded"), Loaded)) {
		// Loading a station never changes the shared personalities: the very same one
		TestTrue(TEXT("Same personality"), Loaded->personality == Profile);
	}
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
// Crowd audio: discrete voices (pure helpers in CrowdAudioVoices, no audio device needed)
// ---------------------------------------------------------------------------------------------------------------------

namespace CrowdCrushTests {
	/** Voice candidate for entity Index at Distance cm from the listener, not voiced yet. */
	CrowdAudio::FCandidate AudioCandidate(int32 Index, double Distance, float Speed = 0.f) {
		CrowdAudio::FCandidate Candidate;
		// Serial 1: a handle with serial 0 counts as unset, which AssignVoices treats as a free slot
		Candidate.Entity = FMassEntityHandle(Index, 1);
		Candidate.Location = FVector(Distance, 0, 0);
		Candidate.RankKey = CrowdAudio::RankKey(FMath::Square(Distance), false, 1.f);
		Candidate.Speed = Speed;
		return Candidate;
	}

	const CrowdAudio::FVoiceSlot* FindVoice(const TArray<CrowdAudio::FVoiceSlot>& Slots, int32 Index) {
		return Slots.FindByPredicate([Index](const CrowdAudio::FVoiceSlot& Slot) { return Slot.Entity == FMassEntityHandle(Index, 1); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioNearest, "CrowdCrush.Audio.NearestSelection", CC_TEST_FLAGS)
bool FCrowdCrushAudioNearest::RunTest(const FString& Parameters) {
	// 100 agents at 1..100 m in a scrambled order: the 8 nearest are kept, sorted nearest first
	TArray<CrowdAudio::FCandidate> Heap;
	for (int32 i = 0; i < 100; ++i) {
		// 37 shares no factor with 100, so this visits every distance 1..100 exactly once, out of order
		const int32 Metres = (i * 37) % 100 + 1;
		CrowdAudio::InsertNearest(Heap, CrowdCrushTests::AudioCandidate(Metres, Metres * 100.0), 8);
	}
	TestEqual(TEXT("Heap never grows past the limit"), Heap.Num(), 8);
	CrowdAudio::FinishNearest(Heap);
	for (int32 i = 0; i < Heap.Num(); ++i) {
		TestEqual(FString::Printf(TEXT("Candidate %d is the %d. nearest"), i, i + 1), Heap[i].Entity.Index, i + 1);
	}

	// Fewer agents than voices: all of them are kept
	TArray<CrowdAudio::FCandidate> Few;
	CrowdAudio::InsertNearest(Few, CrowdCrushTests::AudioCandidate(1, 500.0), 8);
	CrowdAudio::InsertNearest(Few, CrowdCrushTests::AudioCandidate(2, 200.0), 8);
	CrowdAudio::FinishNearest(Few);
	if (TestEqual(TEXT("Both kept"), Few.Num(), 2)) TestEqual(TEXT("Nearest first"), Few[0].Entity.Index, 2);

	// No voices: nothing is kept
	TArray<CrowdAudio::FCandidate> None;
	CrowdAudio::InsertNearest(None, CrowdCrushTests::AudioCandidate(1, 100.0), 0);
	TestEqual(TEXT("Zero voices keeps nothing"), None.Num(), 0);

	// Tie with the worst kept candidate: the one that was in first stays, so equal agents don't swap voices
	TArray<CrowdAudio::FCandidate> Tie;
	CrowdAudio::InsertNearest(Tie, CrowdCrushTests::AudioCandidate(1, 300.0), 1);
	CrowdAudio::InsertNearest(Tie, CrowdCrushTests::AudioCandidate(2, 300.0), 1);
	if (TestEqual(TEXT("Tie keeps one"), Tie.Num(), 1)) TestEqual(TEXT("Tie: first in wins"), Tie[0].Entity.Index, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioCandidateBand, "CrowdCrush.Audio.CandidateBand", CC_TEST_FLAGS)
bool FCrowdCrushAudioCandidateBand::RunTest(const FString& Parameters) {
	// Acquire 8 m, release 10 m (squared, cm)
	const double Acquire = FMath::Square(800.0);
	const double Release = FMath::Square(1000.0);
	TestTrue(TEXT("New agent inside the acquire radius"), CrowdAudio::IsVoiceCandidate(FMath::Square(799.0), false, Acquire, Release));
	TestFalse(TEXT("New agent exactly at the acquire radius"), CrowdAudio::IsVoiceCandidate(Acquire, false, Acquire, Release));
	TestFalse(TEXT("New agent in the release band"), CrowdAudio::IsVoiceCandidate(FMath::Square(900.0), false, Acquire, Release));
	TestTrue(TEXT("Voiced agent in the release band keeps competing"), CrowdAudio::IsVoiceCandidate(FMath::Square(900.0), true, Acquire, Release));
	TestTrue(TEXT("Voiced agent just inside the release radius"), CrowdAudio::IsVoiceCandidate(FMath::Square(999.0), true, Acquire, Release));
	TestFalse(TEXT("Voiced agent exactly at the release radius"), CrowdAudio::IsVoiceCandidate(Release, true, Acquire, Release));
	TestFalse(TEXT("Voiced agent beyond the release radius"), CrowdAudio::IsVoiceCandidate(FMath::Square(1100.0), true, Acquire, Release));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioStickiness, "CrowdCrush.Audio.Stickiness", CC_TEST_FLAGS)
bool FCrowdCrushAudioStickiness::RunTest(const FString& Parameters) {
	const double Five = FMath::Square(500.0);
	TestTrue(TEXT("A voiced agent ranks better than an unvoiced one at the same distance"),
		CrowdAudio::RankKey(Five, true, 0.8f) < CrowdAudio::RankKey(Five, false, 0.8f));
	TestEqual(TEXT("Stickiness 1 is no bias"), CrowdAudio::RankKey(Five, true, 1.f), Five);

	// With stickiness 0.8 a voiced agent at 5 m ranks like an agent at 4 m
	const double Voiced = CrowdAudio::RankKey(Five, true, 0.8f);
	TestTrue(TEXT("Keeps the voice against a newcomer at 4.5 m"), Voiced < CrowdAudio::RankKey(FMath::Square(450.0), false, 0.8f));
	TestTrue(TEXT("Loses it to a newcomer at 3.9 m"), Voiced > CrowdAudio::RankKey(FMath::Square(390.0), false, 0.8f));

	// One voice: agent 1 at 5 m holds it while agent 2 hovers at 4.5 m, so nothing flips back and forth
	TArray<CrowdAudio::FCandidate> Heap;
	CrowdAudio::FCandidate Holder = CrowdCrushTests::AudioCandidate(1, 500.0);
	Holder.RankKey = CrowdAudio::RankKey(FMath::Square(500.0), true, 0.8f);
	CrowdAudio::InsertNearest(Heap, CrowdCrushTests::AudioCandidate(2, 450.0), 1);
	CrowdAudio::InsertNearest(Heap, Holder, 1);
	CrowdAudio::FinishNearest(Heap);
	if (TestEqual(TEXT("One kept"), Heap.Num(), 1)) TestEqual(TEXT("The voiced agent keeps it"), Heap[0].Entity.Index, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioAssignment, "CrowdCrush.Audio.VoiceAssignment", CC_TEST_FLAGS)
bool FCrowdCrushAudioAssignment::RunTest(const FString& Parameters) {
	using CrowdCrushTests::AudioCandidate;
	using CrowdCrushTests::FindVoice;

	TArray<CrowdAudio::FVoiceSlot> Slots;
	Slots.SetNum(2);

	// Two agents take the two free slots and are (re)started
	CrowdAudio::AssignVoices(Slots, { AudioCandidate(1, 100.0), AudioCandidate(2, 200.0) });
	const CrowdAudio::FVoiceSlot* One = FindVoice(Slots, 1);
	const CrowdAudio::FVoiceSlot* Two = FindVoice(Slots, 2);
	if (!TestNotNull(TEXT("Agent 1 voiced"), One) || !TestNotNull(TEXT("Agent 2 voiced"), Two)) return false;
	TestTrue(TEXT("New voice is wanted and needs a start"), One->bWanted && One->bNeedsStart);
	const int32 SlotOfOne = int32(One - Slots.GetData());

	// Next sample: agent 1 keeps the same slot, its position moves on and From is the previous sample
	Slots[SlotOfOne].bNeedsStart = false;
	Slots[SlotOfOne].Gain = 1.f;
	CrowdAudio::AssignVoices(Slots, { AudioCandidate(2, 200.0), AudioCandidate(1, 150.0) });
	TestEqual(TEXT("Agent 1 kept its slot"), int32(FindVoice(Slots, 1) - Slots.GetData()), SlotOfOne);
	TestFalse(TEXT("Kept voice isn't restarted"), Slots[SlotOfOne].bNeedsStart);
	TestEqual(TEXT("From = previous sample"), Slots[SlotOfOne].From.X, 100.0);
	TestEqual(TEXT("To = this sample"), Slots[SlotOfOne].To.X, 150.0);

	// Agent 2 drops out: its slot fades out but keeps the agent; agent 1 stays wanted
	CrowdAudio::AssignVoices(Slots, { AudioCandidate(1, 150.0) });
	const CrowdAudio::FVoiceSlot* Leaving = FindVoice(Slots, 2);
	if (!TestNotNull(TEXT("Agent 2 still on its slot while fading"), Leaving)) return false;
	TestFalse(TEXT("Agent 2 not wanted"), Leaving->bWanted);
	TestTrue(TEXT("Agent 1 still wanted"), FindVoice(Slots, 1)->bWanted);

	// Agent 2 comes back before it faded out: same slot, the fade reverses, no restart
	const int32 SlotOfTwo = int32(Leaving - Slots.GetData());
	Slots[SlotOfTwo].bNeedsStart = false;
	Slots[SlotOfTwo].Gain = 0.4f;
	CrowdAudio::AssignVoices(Slots, { AudioCandidate(1, 150.0), AudioCandidate(2, 300.0) });
	TestEqual(TEXT("Agent 2 back on its slot"), int32(FindVoice(Slots, 2) - Slots.GetData()), SlotOfTwo);
	TestTrue(TEXT("Wanted again"), Slots[SlotOfTwo].bWanted);
	TestFalse(TEXT("Not restarted"), Slots[SlotOfTwo].bNeedsStart);
	TestEqual(TEXT("Gain kept, so the fade just reverses"), Slots[SlotOfTwo].Gain, 0.4f);

	// Pool full of wanted voices: a third agent gets nothing
	CrowdAudio::AssignVoices(Slots, { AudioCandidate(1, 150.0), AudioCandidate(2, 300.0), AudioCandidate(3, 400.0) });
	TestNull(TEXT("No slot for a third agent"), FindVoice(Slots, 3));

	// Agent 2 drops out for agent 3 while still loud: its slot isn't stolen (that would cut it off), agent 3 waits
	CrowdAudio::AssignVoices(Slots, { AudioCandidate(1, 150.0), AudioCandidate(3, 120.0) });
	TestNull(TEXT("Agent 3 waits while the fading voice is loud"), FindVoice(Slots, 3));
	if (!TestNotNull(TEXT("Agent 2 keeps fading on its slot"), FindVoice(Slots, 2))) return false;
	TestFalse(TEXT("Agent 2 not wanted"), FindVoice(Slots, 2)->bWanted);
	TestEqual(TEXT("Its gain is untouched"), Slots[SlotOfTwo].Gain, 0.4f);

	// Once it has nearly faded out, agent 3 takes the slot (no free one) and starts silent
	Slots[SlotOfTwo].Gain = 0.5f * CrowdAudio::MaxStealGain;
	CrowdAudio::AssignVoices(Slots, { AudioCandidate(1, 150.0), AudioCandidate(3, 120.0) });
	const CrowdAudio::FVoiceSlot* Three = FindVoice(Slots, 3);
	if (!TestNotNull(TEXT("Agent 3 stole the quiet fading slot"), Three)) return false;
	TestEqual(TEXT("Stolen slot is agent 2's"), int32(Three - Slots.GetData()), SlotOfTwo);
	TestNull(TEXT("Agent 2 lost its voice"), FindVoice(Slots, 2));
	TestTrue(TEXT("Stolen voice restarts"), Three->bNeedsStart);
	TestEqual(TEXT("Stolen voice fades in from silence"), Three->Gain, 0.f);
	TestEqual(TEXT("New voice starts where its agent is"), Three->From.X, 120.0);

	// Several quiet fading slots: the quietest is taken
	TArray<CrowdAudio::FVoiceSlot> Fading;
	Fading.SetNum(3);
	const float FadingGains[] = { 0.6f * CrowdAudio::MaxStealGain, 0.2f * CrowdAudio::MaxStealGain, 0.4f * CrowdAudio::MaxStealGain };
	for (int32 i = 0; i < 3; ++i) {
		Fading[i].Entity = FMassEntityHandle(10 + i, 1);
		Fading[i].Gain = FadingGains[i];
	}
	CrowdAudio::AssignVoices(Fading, { AudioCandidate(20, 100.0) });
	const CrowdAudio::FVoiceSlot* Newcomer = FindVoice(Fading, 20);
	if (TestNotNull(TEXT("Newcomer got a fading slot"), Newcomer)) TestEqual(TEXT("The quietest one"), int32(Newcomer - Fading.GetData()), 1);
	TestNotNull(TEXT("The louder fading voices keep their agents"), FindVoice(Fading, 10));
	TestNotNull(TEXT("The louder fading voices keep their agents (2)"), FindVoice(Fading, 12));

	// One loud and one quiet fading slot, two newcomers: only the quiet slot is taken, the loud one keeps fading
	TArray<CrowdAudio::FVoiceSlot> Mixed;
	Mixed.SetNum(2);
	Mixed[0].Entity = FMassEntityHandle(10, 1);
	Mixed[0].Gain = 0.5f;
	Mixed[1].Entity = FMassEntityHandle(11, 1);
	Mixed[1].Gain = 0.5f * CrowdAudio::MaxStealGain;
	CrowdAudio::AssignVoices(Mixed, { AudioCandidate(20, 100.0), AudioCandidate(21, 200.0) });
	const CrowdAudio::FVoiceSlot* First = FindVoice(Mixed, 20);
	if (TestNotNull(TEXT("Nearest newcomer took the quiet slot"), First)) TestEqual(TEXT("Quiet slot"), int32(First - Mixed.GetData()), 1);
	TestNull(TEXT("Second newcomer waits"), FindVoice(Mixed, 21));
	if (TestNotNull(TEXT("Loud fading voice not stolen"), FindVoice(Mixed, 10))) TestEqual(TEXT("Loud voice gain untouched"), Mixed[0].Gain, 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioGainFade, "CrowdCrush.Audio.GainFade", CC_TEST_FLAGS)
bool FCrowdCrushAudioGainFade::RunTest(const FString& Parameters) {
	// 0.5 s fade in, 1 s fade out, 0.25 s steps (exact in binary)
	float Gain = 0.f;
	Gain = CrowdAudio::StepGain(Gain, true, 0.5f, 1.f, 0.25f);
	TestEqual(TEXT("Half way in"), Gain, 0.5f);
	Gain = CrowdAudio::StepGain(Gain, true, 0.5f, 1.f, 0.25f);
	TestEqual(TEXT("Fully in"), Gain, 1.f);
	Gain = CrowdAudio::StepGain(Gain, true, 0.5f, 1.f, 0.25f);
	TestEqual(TEXT("Clamped at 1"), Gain, 1.f);

	Gain = CrowdAudio::StepGain(Gain, false, 0.5f, 1.f, 0.25f);
	TestEqual(TEXT("Fading out uses the fade-out time"), Gain, 0.75f);
	Gain = CrowdAudio::StepGain(Gain, true, 0.5f, 1.f, 0.0625f);
	TestEqual(TEXT("Reverses from where it was"), Gain, 0.875f);
	Gain = CrowdAudio::StepGain(Gain, false, 0.5f, 1.f, 5.f);
	TestEqual(TEXT("Clamped at 0"), Gain, 0.f);

	TestEqual(TEXT("Zero fade-in is instant"), CrowdAudio::StepGain(0.f, true, 0.f, 1.f, 0.01f), 1.f);
	TestEqual(TEXT("Zero fade-out is instant"), CrowdAudio::StepGain(1.f, false, 0.5f, 0.f, 0.01f), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioFootsteps, "CrowdCrush.Audio.FootstepCadence", CC_TEST_FLAGS)
bool FCrowdCrushAudioFootsteps::RunTest(const FString& Parameters) {
	// 150 cm/s with a 75 cm stride is 2 steps per second; 0.125 s ticks advance the phase by exactly 0.25
	float Phase = 0.f;
	int32 Steps = 0;
	TArray<int32> StepTicks;
	for (int32 Tick = 1; Tick <= 8; ++Tick) {
		const int32 Fired = CrowdAudio::AdvanceStepPhase(Phase, 150.f, 30.f, 75.f, 0.125f);
		TestTrue(TEXT("Never more than one step per short tick"), Fired <= 1);
		Steps += Fired;
		if (Fired > 0) StepTicks.Add(Tick);
	}
	TestEqual(TEXT("2 steps in 1 s"), Steps, 2);
	TestTrue(TEXT("Steps on ticks 4 and 8"), StepTicks == TArray<int32>{ 4, 8 });
	TestEqual(TEXT("Phase wraps to 0"), Phase, 0.f);

	// Standing (below the minimum speed): no steps, phase kept
	Phase = 0.6f;
	TestEqual(TEXT("No steps below min speed"), CrowdAudio::AdvanceStepPhase(Phase, 20.f, 30.f, 75.f, 1.f), 0);
	TestEqual(TEXT("Phase kept while standing"), Phase, 0.6f);

	// A long frame fires every step it covered: 2 s at 150 cm/s is 4 strides (the subsystem still plays only one)
	Phase = 0.f;
	TestEqual(TEXT("Long frame fires 4 steps"), CrowdAudio::AdvanceStepPhase(Phase, 150.f, 30.f, 75.f, 2.f), 4);

	// Phase carries over between ticks: 0.6 + 0.5 is one step with 0.1 left
	Phase = 0.6f;
	TestEqual(TEXT("Carry-over fires one step"), CrowdAudio::AdvanceStepPhase(Phase, 150.f, 30.f, 75.f, 0.25f), 1);
	TestEqual(TEXT("Remainder kept"), Phase, 0.1f, 1e-5f);

	TestEqual(TEXT("Zero stride never steps"), CrowdAudio::AdvanceStepPhase(Phase, 150.f, 30.f, 0.f, 1.f), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioFootstepPick, "CrowdCrush.Audio.FootstepPick", CC_TEST_FLAGS)
bool FCrowdCrushAudioFootstepPick::RunTest(const FString& Parameters) {
	const float Randoms[] = { 0.f, 0.25f, 0.5f, 0.999f, 1.f };

	TestEqual(TEXT("No sounds: nothing picked"), CrowdAudio::PickOtherIndex(INDEX_NONE, 0, 0.5f), int32(INDEX_NONE));
	for (const float R : Randoms) {
		TestEqual(FString::Printf(TEXT("One sound is always it (first step, r=%.3f)"), R), CrowdAudio::PickOtherIndex(INDEX_NONE, 1, R), 0);
		TestEqual(FString::Printf(TEXT("One sound is always it (repeat, r=%.3f)"), R), CrowdAudio::PickOtherIndex(0, 1, R), 0);
		// Two sounds alternate whatever the random number
		TestEqual(FString::Printf(TEXT("Two sounds: after 0 comes 1 (r=%.3f)"), R), CrowdAudio::PickOtherIndex(0, 2, R), 1);
		TestEqual(FString::Printf(TEXT("Two sounds: after 1 comes 0 (r=%.3f)"), R), CrowdAudio::PickOtherIndex(1, 2, R), 0);
		// Never the last one, and always in range
		const int32 Other = CrowdAudio::PickOtherIndex(2, 4, R);
		TestTrue(FString::Printf(TEXT("Four sounds: not the last one, in range (r=%.3f)"), R), Other != 2 && Other >= 0 && Other < 4);
	}

	// First step (no last sound): every sound can be picked, spread over the random range
	TestEqual(TEXT("First step, r=0"), CrowdAudio::PickOtherIndex(INDEX_NONE, 4, 0.f), 0);
	TestEqual(TEXT("First step, r=0.5"), CrowdAudio::PickOtherIndex(INDEX_NONE, 4, 0.5f), 2);
	TestEqual(TEXT("First step, r=1 stays in range"), CrowdAudio::PickOtherIndex(INDEX_NONE, 4, 1.f), 3);
	// Skips over the last one: 3 sounds, last 1, the upper half of the range gives 2
	TestEqual(TEXT("Skips the last one"), CrowdAudio::PickOtherIndex(1, 3, 0.75f), 2);
	TestEqual(TEXT("Below the last one unchanged"), CrowdAudio::PickOtherIndex(1, 3, 0.25f), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioSpaceProbeGeometry, "CrowdCrush.Audio.SpaceProbeGeometry", CC_TEST_FLAGS)
bool FCrowdCrushAudioSpaceProbeGeometry::RunTest(const FString& Parameters) {
	// Fan: even spread starting along +X, then straight up
	TestTrue(TEXT("Ray 0 points along +X"), CrowdAudio::ProbeDirection(0, 8).Equals(FVector::ForwardVector, 1e-4));
	TestTrue(TEXT("Ray 2 of 8 points along +Y"), CrowdAudio::ProbeDirection(2, 8).Equals(FVector::RightVector, 1e-4));
	TestTrue(TEXT("Last ray points up"), CrowdAudio::ProbeDirection(8, 8).Equals(FVector::UpVector, 1e-4));
	TestTrue(TEXT("Past the last ray: up"), CrowdAudio::ProbeDirection(9, 8).Equals(FVector::UpVector, 1e-4));
	TestTrue(TEXT("No horizontal rays: up"), CrowdAudio::ProbeDirection(0, 0).Equals(FVector::UpVector, 1e-4));

	// Origin: a low camera probes from itself, a high one from ear height above the floor below it
	const FVector Camera(100., 200., 1000.);
	TestTrue(TEXT("No floor found: from the camera"), CrowdAudio::ProbeOrigin(Camera, -1.f).Equals(Camera));
	TestTrue(TEXT("At the height limit: from the camera"), CrowdAudio::ProbeOrigin(Camera, CrowdAudio::MaxListenerHeight).Equals(Camera));
	TestTrue(TEXT("Just above the limit: from the floor"), CrowdAudio::ProbeOrigin(Camera, CrowdAudio::MaxListenerHeight + 1.f)
		.Equals(FVector(100., 200., 1000. - CrowdAudio::MaxListenerHeight - 1. + CrowdAudio::EarHeight), 1e-3));
	TestTrue(TEXT("High camera: ear height above the floor"),
		CrowdAudio::ProbeOrigin(Camera, 800.f).Equals(FVector(100., 200., 200. + CrowdAudio::EarHeight)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioSpaceSummary, "CrowdCrush.Audio.SpaceSummary", CC_TEST_FLAGS)
bool FCrowdCrushAudioSpaceSummary::RunTest(const FString& Parameters) {
	const float Max = 3000.f;

	// A closed room: every ray hits at 400 cm, ceiling at 300
	const TArray<float> Closed{ 400.f, 400.f, 400.f, 400.f };
	CrowdAudio::FSpaceProbe Probe = CrowdAudio::SummariseProbe(Closed, 300.f, Max);
	TestEqual(TEXT("Closed: size"), Probe.Size, 400.f);
	TestEqual(TEXT("Closed: fully enclosed"), Probe.Enclosure, 1.f);
	TestEqual(TEXT("Closed: every ray hit"), Probe.HorizontalHits, 4);
	TestTrue(TEXT("Closed: ceiling found"), Probe.bCeiling);

	// Walls on every side but no ceiling (a station built in the layout editor): still fully enclosed
	TestEqual(TEXT("Walls all round, no ceiling: enclosed"), CrowdAudio::SummariseProbe(Closed, -1.f, Max).Enclosure, 1.f);

	// Walls on only some sides and no ceiling: open sky counts for less, fully so at half the rays
	const TArray<float> Half{ 500.f, -1.f, 500.f, -1.f };
	TestEqual(TEXT("Half, no ceiling: scaled by open sky"), CrowdAudio::SummariseProbe(Half, -1.f, Max).Enclosure, 0.5f * CrowdAudio::OpenSkyEnclosure);
	TestFalse(TEXT("Ceiling out of range is no ceiling"), CrowdAudio::SummariseProbe(Half, Max + 1.f, Max).bCeiling);
	TestEqual(TEXT("Ceiling out of range: scaled by open sky"), CrowdAudio::SummariseProbe(Half, Max + 1.f, Max).Enclosure, 0.5f * CrowdAudio::OpenSkyEnclosure);
	const TArray<float> ThreeQuarters{ 500.f, 500.f, 500.f, -1.f };
	TestEqual(TEXT("Three quarters, no ceiling: half way to no penalty"), CrowdAudio::SummariseProbe(ThreeQuarters, -1.f, Max).Enclosure,
		0.75f * FMath::Lerp(CrowdAudio::OpenSkyEnclosure, 1.f, 0.5f), 1e-5f);

	// Half the rays hit with a ceiling: half enclosed, no open-sky penalty; size is the median, misses counting as the probe distance
	Probe = CrowdAudio::SummariseProbe(Half, 300.f, Max);
	TestEqual(TEXT("Half with a ceiling: enclosure"), Probe.Enclosure, 0.5f);
	TestEqual(TEXT("Half: median between a hit and a miss"), Probe.Size, 1750.f);
	TestEqual(TEXT("Half: two hits"), Probe.HorizontalHits, 2);

	// Nothing hit: open air, size at the probe distance, also with a ceiling
	const TArray<float> Open{ -1.f, -1.f, -1.f, -1.f };
	Probe = CrowdAudio::SummariseProbe(Open, -1.f, Max);
	TestEqual(TEXT("Open: size is the probe distance"), Probe.Size, Max);
	TestEqual(TEXT("Open: not enclosed"), Probe.Enclosure, 0.f);
	TestFalse(TEXT("Open: no ceiling"), Probe.bCeiling);
	TestEqual(TEXT("Only a ceiling: not enclosed"), CrowdAudio::SummariseProbe(Open, 300.f, Max).Enclosure, 0.f);

	const TArray<float> AtMax{ Max, Max, Max, Max };
	TestEqual(TEXT("A hit at exactly the probe distance is a miss"), CrowdAudio::SummariseProbe(AtMax, 300.f, Max).Enclosure, 0.f);
	// A ray that started inside geometry is no hit either, not a tiny room
	const TArray<float> Inside{ CrowdAudio::ProbeStartedInside, CrowdAudio::ProbeStartedInside, 400.f, 400.f };
	Probe = CrowdAudio::SummariseProbe(Inside, 300.f, Max);
	TestEqual(TEXT("Started inside: a miss"), Probe.HorizontalHits, 2);
	TestEqual(TEXT("Started inside: counts as the probe distance"), Probe.Size, 0.5f * (400.f + Max));

	// The median ignores a pillar next to the camera and the open ends of a corridor
	const TArray<float> Pillar{ 100.f, 800.f, 800.f, 800.f, 800.f };
	TestEqual(TEXT("Pillar doesn't shrink the room"), CrowdAudio::SummariseProbe(Pillar, 300.f, Max).Size, 800.f);
	// A 3 m wide corridor along X: a ray at angle a from the corridor hits a wall at 150 / |sin a|, along it nothing
	TArray<float> Corridor;
	for (int32 Ray = 0; Ray < 16; ++Ray) {
		const float Sin = FMath::Abs(FMath::Sin(2.f * UE_PI * Ray / 16));
		const float Distance = Sin > 1e-3f ? 150.f / Sin : -1.f;
		Corridor.Add(Distance < Max ? Distance : -1.f);
	}
	TestEqual(TEXT("Corridor reads as narrow"), CrowdAudio::SummariseProbe(Corridor, 300.f, Max).Size, 150.f * UE_SQRT_2, 1.f);

	Probe = CrowdAudio::SummariseProbe(TConstArrayView<float>(), 300.f, Max);
	TestEqual(TEXT("No rays: not enclosed"), Probe.Enclosure, 0.f);
	TestEqual(TEXT("No rays: size is the probe distance"), Probe.Size, Max);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioSpaceMapping, "CrowdCrush.Audio.SpaceMapping", CC_TEST_FLAGS)
bool FCrowdCrushAudioSpaceMapping::RunTest(const FString& Parameters) {
	// From the settings: metres to cm, sizes capped at the probe radius
	CrowdAudio::FSpaceMapping Mapping = CrowdAudio::MakeSpaceMapping(3.f, 20.f, 30.f, 0.5f, 4.5f, 0.5f);
	TestEqual(TEXT("Small size in cm"), Mapping.SmallSize, 300.f);
	TestEqual(TEXT("Large size in cm"), Mapping.LargeSize, 2000.f);
	TestEqual(TEXT("Large size capped at the probe radius"), CrowdAudio::MakeSpaceMapping(3.f, 50.f, 30.f, 0.5f, 4.5f, 0.5f).LargeSize, 3000.f);

	// Pairs given the wrong way round (settings aren't cross-checked) are sorted
	const CrowdAudio::FSpaceMapping Reversed = CrowdAudio::MakeSpaceMapping(20.f, 3.f, 30.f, 4.5f, 0.5f, 0.5f);
	TestEqual(TEXT("Reversed sizes sorted"), Reversed.SmallSize, 300.f);
	TestEqual(TEXT("Reversed sizes sorted (large)"), Reversed.LargeSize, 2000.f);
	TestEqual(TEXT("Reversed decays sorted"), Reversed.MinDecay, 0.5f);
	TestEqual(TEXT("Reversed decays sorted (max)"), Reversed.MaxDecay, 4.5f);
	TestEqual(TEXT("Wet clamped to 1"), CrowdAudio::MakeSpaceMapping(3.f, 20.f, 30.f, 0.5f, 4.5f, 2.f).MaxWet, 1.f);

	// A small size beyond the probe radius can't be measured: both sizes end up at the radius
	const CrowdAudio::FSpaceMapping BeyondProbe = CrowdAudio::MakeSpaceMapping(40.f, 50.f, 30.f, 0.5f, 4.5f, 0.5f);
	TestEqual(TEXT("Small beyond the probe: capped"), BeyondProbe.SmallSize, 3000.f);
	TestEqual(TEXT("Large beyond the probe: capped"), BeyondProbe.LargeSize, 3000.f);

	const auto Map = [&Mapping](float Size, float Enclosure) {
		CrowdAudio::FSpaceProbe Probe;
		Probe.Size = Size;
		Probe.Enclosure = Enclosure;
		return CrowdAudio::MapToReverb(Probe, Mapping);
	};

	TestEqual(TEXT("Small room: shortest tail"), Map(200.f, 1.f).DecayTime, 0.5f);
	TestEqual(TEXT("Big hall: longest tail"), Map(5000.f, 1.f).DecayTime, 4.5f);
	TestEqual(TEXT("Half way: middle tail"), Map(1150.f, 1.f).DecayTime, 2.5f);
	TestEqual(TEXT("Enclosed: full wet"), Map(1000.f, 1.f).Wet, 0.5f);
	TestEqual(TEXT("Open air: dry"), Map(1000.f, 0.f).Wet, 0.f);
	TestEqual(TEXT("Wet follows the enclosure"), Map(1000.f, 0.5f).Wet, 0.25f);
	TestEqual(TEXT("Enclosure above 1 is clamped"), Map(1000.f, 2.f).Wet, 0.5f);

	// Bigger always means a longer tail
	float Last = -1.f;
	for (float Size = 0.f; Size <= 3000.f; Size += 100.f) {
		const float Decay = Map(Size, 1.f).DecayTime;
		TestTrue(FString::Printf(TEXT("Tail never shrinks as the room grows (%.0f cm)"), Size), Decay >= Last);
		Last = Decay;
	}

	// Degenerate mapping (equal sizes) doesn't divide by zero: it switches at that size
	Mapping = BeyondProbe;
	TestEqual(TEXT("Degenerate mapping: below is small"), Map(1000.f, 1.f).SizeAlpha, 0.f);
	TestEqual(TEXT("Degenerate mapping: at the size is large"), Map(3000.f, 1.f).SizeAlpha, 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioReverbThrottle, "CrowdCrush.Audio.ReverbThrottle", CC_TEST_FLAGS)
bool FCrowdCrushAudioReverbThrottle::RunTest(const FString& Parameters) {
	CrowdAudio::FReverbTarget Applied;
	Applied.DecayTime = 2.f;
	Applied.Wet = 0.5f;
	CrowdAudio::FReverbTarget Changed = Applied;
	Changed.Wet = 0.6f;
	CrowdAudio::FReverbTarget Tiny = Applied;
	Tiny.Wet += 0.5f * CrowdAudio::ReverbMinWetChange;
	Tiny.DecayTime += 0.5f * CrowdAudio::ReverbMinDecayChange;

	TestTrue(TEXT("Nothing active: apply at once"), CrowdAudio::ShouldApplyReverb(false, 0.f, Applied, Applied));
	TestFalse(TEXT("Changed, too soon: wait"), CrowdAudio::ShouldApplyReverb(true, 0.5f * CrowdAudio::ReverbUpdateInterval, Applied, Changed));
	TestTrue(TEXT("Changed, interval passed: apply"), CrowdAudio::ShouldApplyReverb(true, CrowdAudio::ReverbUpdateInterval, Applied, Changed));
	TestFalse(TEXT("Tiny change: not worth a crossfade"), CrowdAudio::ShouldApplyReverb(true, 1.f, Applied, Tiny));
	TestFalse(TEXT("Unchanged: wait for the refresh"), CrowdAudio::ShouldApplyReverb(true, 0.5f * CrowdAudio::ReverbRefreshInterval, Applied, Applied));
	TestTrue(TEXT("Unchanged: refreshed in case the device dropped it"), CrowdAudio::ShouldApplyReverb(true, CrowdAudio::ReverbRefreshInterval, Applied, Applied));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioSpaceTuningClamp, "CrowdCrush.Audio.SpaceTuningClamp", CC_TEST_FLAGS)
bool FCrowdCrushAudioSpaceTuningClamp::RunTest(const FString& Parameters) {
	// Values nobody would set on the settings page, as a hand-edited ini or the debug override could give
	CrowdAudio::FSpaceTuning Bad;
	Bad.HorizontalRays = -1;
	Bad.RaysPerTick = 0;
	Bad.ProbeRadius = 0.f;
	Bad.MinDecay = 0.f;
	Bad.MaxDecay = 100.f;
	Bad.MaxWet = 2.f;
	Bad.AttackTime = -1.f;
	Bad.Gain = -0.5f;
	const CrowdAudio::FSpaceTuning Clamped = CrowdAudio::ClampSpaceTuning(Bad);
	TestEqual(TEXT("At least one horizontal ray"), Clamped.HorizontalRays, 1);
	TestEqual(TEXT("At least one ray per frame"), Clamped.RaysPerTick, 1);
	TestEqual(TEXT("Probe radius at least 2 m"), Clamped.ProbeRadius, 2.f);
	TestEqual(TEXT("Decay at least 0.1 s"), Clamped.MinDecay, 0.1f);
	TestEqual(TEXT("Decay at most 20 s"), Clamped.MaxDecay, 20.f);
	TestEqual(TEXT("Wet at most 1"), Clamped.MaxWet, 1.f);
	TestEqual(TEXT("Smoothing not negative"), Clamped.AttackTime, 0.f);
	TestEqual(TEXT("Gain not negative"), Clamped.Gain, 0.f);

	Bad.HorizontalRays = 1000;
	Bad.RaysPerTick = 1000;
	TestEqual(TEXT("At most 64 horizontal rays"), CrowdAudio::ClampSpaceTuning(Bad).HorizontalRays, 64);
	TestEqual(TEXT("At most 65 rays per frame"), CrowdAudio::ClampSpaceTuning(Bad).RaysPerTick, 65);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioSmoothing,"CrowdCrush.Audio.Smoothing", CC_TEST_FLAGS)
bool FCrowdCrushAudioSmoothing::RunTest(const FString& Parameters) {
	TestEqual(TEXT("Zero time constant is instant"), CrowdAudio::StepToward(0.f, 1.f, 0.01f, 0.f, 2.f), 1.f);
	TestEqual(TEXT("Zero release is instant when falling"), CrowdAudio::StepToward(1.f, 0.f, 0.01f, 2.f, 0.f), 0.f);
	TestEqual(TEXT("At the target stays"), CrowdAudio::StepToward(0.5f, 0.5f, 0.1f, 1.f, 1.f), 0.5f);
	TestEqual(TEXT("No time passed: unchanged"), CrowdAudio::StepToward(0.25f, 1.f, 0.f, 1.f, 1.f), 0.25f);

	// After one time constant it has covered 1 - 1/e of the way
	TestEqual(TEXT("Rise uses the attack time"), CrowdAudio::StepToward(0.f, 1.f, 1.f, 1.f, 100.f), 1.f - FMath::Exp(-1.f), 1e-5f);
	TestEqual(TEXT("Fall uses the release time"), CrowdAudio::StepToward(1.f, 0.f, 2.f, 100.f, 2.f), FMath::Exp(-1.f), 1e-5f);

	float Value = 0.f;
	for (int32 i = 0; i < 100; ++i) {
		const float Next = CrowdAudio::StepToward(Value, 1.f, 0.1f, 1.f, 1.f);
		TestTrue(TEXT("Never overshoots, never goes back"), Next >= Value && Next <= 1.f);
		Value = Next;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushAudioSettingsDefaults, "CrowdCrush.Audio.SettingsDefaults", CC_TEST_FLAGS)
bool FCrowdCrushAudioSettingsDefaults::RunTest(const FString& Parameters) {
	// Checked as sane ranges, not exact numbers: the values come from Config/DefaultGame.ini and are tuned there
	const UCrowdAudioSettings* Settings = UCrowdAudioSettings::Get();
	if (!TestNotNull(TEXT("Settings exist"), Settings)) return false;
	TestTrue(TEXT("Max voices 0-32"), Settings->MaxDiscreteVoices >= 0 && Settings->MaxDiscreteVoices <= 32);
	TestTrue(TEXT("Voice radius positive"), Settings->DiscreteRadius > 0.f);
	TestTrue(TEXT("Release radius not inside the acquire radius"), Settings->DiscreteReleaseScale >= 1.f);
	TestTrue(TEXT("Stickiness in (0, 1]"), Settings->DiscreteStickiness > 0.f && Settings->DiscreteStickiness <= 1.f);
	TestTrue(TEXT("Fade times not negative"), Settings->DiscreteFadeInTime >= 0.f && Settings->DiscreteFadeOutTime >= 0.f);
	TestTrue(TEXT("Ambience duck 0-1"), Settings->AmbienceDuck >= 0.f && Settings->AmbienceDuck <= 1.f);
	TestTrue(TEXT("Footstep stride positive"), Settings->FootstepStrideLength > 0.f);
	TestTrue(TEXT("Footstep min speed not negative"), Settings->FootstepMinSpeed >= 0.f);
	TestTrue(TEXT("Space rays 4-64, per tick at least 1"), Settings->SpaceHorizontalRays >= 4 && Settings->SpaceHorizontalRays <= 64 && Settings->SpaceRaysPerTick >= 1);
	TestTrue(TEXT("Space probe radius positive"), Settings->SpaceProbeRadius > 0.f);
	// Small below both large and the probe radius, or the mapping collapses and the decay is stuck at its minimum
	TestTrue(TEXT("Space small size below large size and probe radius"),
		Settings->SpaceSmallSize < FMath::Min(Settings->SpaceLargeSize, Settings->SpaceProbeRadius));	TestTrue(TEXT("Space decay ordered and positive"), Settings->SpaceMinDecay > 0.f && Settings->SpaceMinDecay <= Settings->SpaceMaxDecay);
	TestTrue(TEXT("Space wet 0-1"), Settings->SpaceMaxWet >= 0.f && Settings->SpaceMaxWet <= 1.f);

	// The voices stay inert until there is something to play in the current mode. A fresh object, so the project
	// settings aren't touched; the sound is never loaded (HasDiscreteSound only checks that a path is set).
	UCrowdAudioSettings* Test = NewObject<UCrowdAudioSettings>(GetTransientPackage());
	const TSoftObjectPtr<USoundBase> SomeSound{ FSoftObjectPath(TEXT("/Game/Audio/CrowdAudio.CrowdAudio")) };
	Test->DiscreteSound.Reset();
	Test->FootstepSounds.Reset();
	Test->DiscreteVoiceMode = ECrowdAudioVoiceMode::Loop;
	TestFalse(TEXT("No sound: inert"), Test->HasDiscreteSound());
	Test->FootstepSounds.Add(SomeSound);
	TestFalse(TEXT("Loop mode ignores footstep sounds"), Test->HasDiscreteSound());
	Test->DiscreteVoiceMode = ECrowdAudioVoiceMode::Footsteps;
	TestTrue(TEXT("Footsteps mode plays footstep sounds"), Test->HasDiscreteSound());
	Test->FootstepSounds.Reset();
	Test->DiscreteSound = SomeSound;
	TestTrue(TEXT("Footsteps mode falls back to the discrete sound"), Test->HasDiscreteSound());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Projects: project folders (.ccproj), the project list, and moving version-1 projects into folders
// ---------------------------------------------------------------------------------------------------------------------

namespace CrowdCrushTests {
	/** A new empty folder for the test, deleted with everything in it when it goes out of scope. */
	struct FTempFolder {
		FString Path = FolderUtils::NormalizePath(FPaths::AutomationTransientDir() / (TEXT("CrowdCrushTest_") + FGuid::NewGuid().ToString()));

		FTempFolder() { IFileManager::Get().MakeDirectory(*Path, true); }
		~FTempFolder() { IFileManager::Get().DeleteDirectory(*Path, false, true); }
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushProjectCreate, "CrowdCrush.Projects.CreateAndRead", CC_TEST_FLAGS)
bool FCrowdCrushProjectCreate::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempFolder Location;
	const FString Map = TEXT("/Game/CrowdCrush/EmptyStationOpenWorldNoPartition");

	FString ProjectFile, Error;
	if (!TestTrue(TEXT("Create"), FProjectFiles::CreateProject(Location.Path, TEXT("  My Station  "), Map, ProjectFile, Error))) return false;
	TestTrue(TEXT("In <Location>/<Name>/<Name>.ccproj"), FolderUtils::IsSamePath(ProjectFile, Location.Path / TEXT("My Station/My Station.ccproj")));
	TestTrue(TEXT(".ccproj written"), FPaths::FileExists(ProjectFile));
	TestTrue(TEXT("Layout next to it"), FolderUtils::IsSamePath(FProjectFiles::GetLayoutFile(ProjectFile), Location.Path / TEXT("My Station/Layout.json")));
	TestFalse(TEXT("No layout yet: a new project starts empty"), FPaths::FileExists(FProjectFiles::GetLayoutFile(ProjectFile)));

	FProjectManifest Manifest;
	if (!TestTrue(TEXT("Read back"), FProjectFiles::ReadManifest(ProjectFile, Manifest, Error))) return false;
	TestEqual(TEXT("Name, trimmed"), Manifest.Name, FString(TEXT("My Station")));
	TestEqual(TEXT("Map"), Manifest.MapPath, Map);

	FString Second;
	TestFalse(TEXT("Same name in the same place fails"), FProjectFiles::CreateProject(Location.Path, TEXT("My Station"), Map, Second, Error));
	TestFalse(TEXT("It says why"), Error.IsEmpty());
	TestFalse(TEXT("Empty name fails"), FProjectFiles::CreateProject(Location.Path, TEXT("   "), Map, Second, Error));
	TestTrue(TEXT("Characters not allowed in folder names are removed"), FProjectFiles::CreateProject(Location.Path, TEXT("a/b:c"), Map, Second, Error)
		&& FPaths::GetPath(Second).StartsWith(Location.Path) && !FPaths::GetCleanFilename(FPaths::GetPath(Second)).Contains(TEXT(":")));

	// Names Windows would change or refuse as folder names
	TestEqual(TEXT("Trailing dots dropped"), FProjectFiles::CleanProjectName(TEXT("Station. ")), FString(TEXT("Station")));
	TestEqual(TEXT("Device names get a suffix"), FProjectFiles::CleanProjectName(TEXT("con")), FString(TEXT("con project")));
	TestEqual(TEXT("Ordinary names unchanged"), FProjectFiles::CleanProjectName(TEXT("Tanah Merah (2)")), FString(TEXT("Tanah Merah (2)")));

	// Name suggestions: the first free one, skipping folders that exist and names the list already has
	TestEqual(TEXT("Suggestions are numbered"), FProjectFiles::MakeUniqueProjectName(Location.Path, TEXT("My Station"), [](const FString&) { return false; }), FString(TEXT("My Station 1")));
	FString Numbered;
	FProjectFiles::CreateProject(Location.Path, TEXT("Untitled Project 1"), Map, Numbered, Error);
	TestEqual(TEXT("Suggestion skips an existing folder"), FProjectFiles::MakeUniqueProjectName(Location.Path, TEXT("Untitled Project"), [](const FString&) { return false; }), FString(TEXT("Untitled Project 2")));
	TestEqual(TEXT("Suggestion skips listed names"), FProjectFiles::MakeUniqueProjectName(Location.Path, TEXT("Untitled Project"),
		[](const FString& Name) { return Name == TEXT("Untitled Project 2"); }), FString(TEXT("Untitled Project 3")));
	TestTrue(TEXT("Gives up after MaxNameNumber"), FProjectFiles::MakeUniqueName([](int32 Number) { return FString::FromInt(Number); }, [](const FString&) { return true; }).IsEmpty());

	// A file in the way counts as taken, both for the name suggestion and for CreateProject
	FFileHelper::SaveStringToFile(TEXT("x"), *(Location.Path / TEXT("Blocked")));
	TestFalse(TEXT("A file of that name: not free"), FProjectFiles::IsProjectFolderFree(Location.Path, TEXT("Blocked")));
	TestFalse(TEXT("CreateProject refuses it too"), FProjectFiles::CreateProject(Location.Path, TEXT("Blocked"), Map, Second, Error));
	TestTrue(TEXT("Unused name: free"), FProjectFiles::IsProjectFolderFree(Location.Path, TEXT("Unused")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutFolders, "CrowdCrush.Layout.SaveLoad.Folders", CC_TEST_FLAGS)
bool FCrowdCrushLayoutFolders::RunTest(const FString& Parameters) {
	// The team's layouts are in the project (in git, staged with the .exe) but not in Content; the user's are outside
	// the install folder, next to the project list
	const FString ProjectDir = FolderUtils::NormalizePath(FPaths::ProjectDir());
	TestTrue(TEXT("Team layouts in <Project>/StationLayouts"), FolderUtils::IsSamePath(FLayoutSaveLoad::GetTeamLayoutDirectory(), ProjectDir / TEXT("StationLayouts")));
	TestFalse(TEXT("User layouts not in the project"), FPaths::IsUnderDirectory(FLayoutSaveLoad::GetUserLayoutDirectory(), ProjectDir));
	TestTrue(TEXT("User layouts next to the project list"), FolderUtils::IsSamePath(FPaths::GetPath(FLayoutSaveLoad::GetUserLayoutDirectory()), FPaths::GetPath(FProjectFiles::GetProjectListPath())));
	TestTrue(TEXT("The editor (tests) saves the team's layouts"), FolderUtils::IsSamePath(FLayoutSaveLoad::GetLayoutDirectory(), FLayoutSaveLoad::GetTeamLayoutDirectory()));
	TestTrue(TEXT("Saved to <GetLayoutDirectory>/<Name>.json"), FolderUtils::IsSamePath(FLayoutSaveLoad::GetLayoutFilePath(TEXT("S")), FLayoutSaveLoad::GetLayoutDirectory() / TEXT("S.json")));
	const TArray<FString> Search = FLayoutSaveLoad::GetLayoutSearchDirectories();
	TestTrue(TEXT("Searched: saving folder first, legacy last"), Search.Num() == 3 && FolderUtils::IsSamePath(Search[0], FLayoutSaveLoad::GetLayoutDirectory())
		&& FolderUtils::IsSamePath(Search[2], FLayoutSaveLoad::GetLegacyLayoutDirectory()));

	// Finding a layout: the first folder that has it (in the game: the user's copy, the team's, the legacy one)
	CrowdCrushTests::FTempFolder Folder;
	const TArray<FString> Directories = { Folder.Path / TEXT("User"), Folder.Path / TEXT("Team"), Folder.Path / TEXT("Legacy") };
	auto Find = [&Directories](const TCHAR* Name) { return FLayoutSaveLoad::FindLayoutFile(Name, Directories); };
	TestTrue(TEXT("None yet: empty"), Find(TEXT("S")).IsEmpty());
	FFileHelper::SaveStringToFile(TEXT("{}"), *(Directories[2] / TEXT("S.json")));
	TestTrue(TEXT("Only legacy: legacy"), FolderUtils::IsSamePath(Find(TEXT("S")), Directories[2] / TEXT("S.json")));
	FFileHelper::SaveStringToFile(TEXT("{}"), *(Directories[1] / TEXT("S.json")));
	TestTrue(TEXT("Team's wins over legacy"), FolderUtils::IsSamePath(Find(TEXT("S")), Directories[1] / TEXT("S.json")));
	FFileHelper::SaveStringToFile(TEXT("{}"), *(Directories[0] / TEXT("S.json")));
	TestTrue(TEXT("User's wins"), FolderUtils::IsSamePath(Find(TEXT("S")), Directories[0] / TEXT("S.json")));
	TestTrue(TEXT("Other names not matched"), Find(TEXT("Other")).IsEmpty());
	FFileHelper::SaveStringToFile(TEXT("{}"), *(Folder.Path / TEXT("Outside.json")));
	TestTrue(TEXT("Names can't lead out of the folders"), Find(TEXT("../Outside")).IsEmpty());

	// The list has every name once, from all folders
	FFileHelper::SaveStringToFile(TEXT("{}"), *(Directories[1] / TEXT("TeamOnly.json")));
	FFileHelper::SaveStringToFile(TEXT("{}"), *(Directories[2] / TEXT("OldOnly.json")));
	TestEqual(TEXT("Listed once each, sorted"), FLayoutSaveLoad::FindSavedLayouts(Directories), TArray<FString>({ TEXT("OldOnly"), TEXT("S"), TEXT("TeamOnly") }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushProjectManifestErrors, "CrowdCrush.Projects.ManifestErrors", CC_TEST_FLAGS)
bool FCrowdCrushProjectManifestErrors::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempFolder Folder;
	FProjectManifest Manifest;
	FString Error;

	TestFalse(TEXT("Missing file fails"), FProjectFiles::ReadManifest(Folder.Path / TEXT("Nothing.ccproj"), Manifest, Error));
	TestFalse(TEXT("It says why"), Error.IsEmpty());

	const FString Corrupt = Folder.Path / TEXT("Corrupt.ccproj");
	FFileHelper::SaveStringToFile(TEXT("{ not json"), *Corrupt);
	TestFalse(TEXT("Corrupt file fails"), FProjectFiles::ReadManifest(Corrupt, Manifest, Error));

	const FString NoMap = Folder.Path / TEXT("NoMap.ccproj");
	FFileHelper::SaveStringToFile(TEXT("{ \"Version\": 1, \"Name\": \"x\" }"), *NoMap);
	TestFalse(TEXT("A file without a level isn't a project"), FProjectFiles::ReadManifest(NoMap, Manifest, Error));

	const FString Future = Folder.Path / TEXT("Future.ccproj");
	FFileHelper::SaveStringToFile(TEXT("{ \"Version\": 99, \"Name\": \"x\", \"MapPath\": \"/Game/X\" }"), *Future);
	TestFalse(TEXT("Newer version refused"), FProjectFiles::ReadManifest(Future, Manifest, Error));

	const FString NoName = Folder.Path / TEXT("Renamed.ccproj");
	FFileHelper::SaveStringToFile(TEXT("{ \"Version\": 1, \"MapPath\": \"/Game/X\" }"), *NoName);
	if (TestTrue(TEXT("No name is fine"), FProjectFiles::ReadManifest(NoName, Manifest, Error))) {
		TestEqual(TEXT("It gets the file's name"), Manifest.Name, FString(TEXT("Renamed")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushProjectList, "CrowdCrush.Projects.ProjectList", CC_TEST_FLAGS)
bool FCrowdCrushProjectList::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempFolder Folder;
	const FString ListPath = Folder.Path / TEXT("Sub/Projects.json");

	FProjectListFile List;
	TestTrue(TEXT("No file: missing"), FProjectFiles::LoadProjectList(ListPath, List) == EProjectListRead::Missing);
	TestEqual(TEXT("Empty"), List.Projects.Num(), 0);

	List.LastLocation = TEXT("D:/Somewhere");
	FProjectInfo& Project = List.Projects.AddDefaulted_GetRef();
	Project.Name = TEXT("A");
	Project.MapPath = TEXT("/Game/X");
	Project.ProjectFile = TEXT("D:/Somewhere/A/A.ccproj");
	Project.LastOpened = FDateTime(2026, 10, 29, 12, 0, 0);
	Project.bMissing = true;
	if (!TestTrue(TEXT("Save (makes its folder)"), FProjectFiles::SaveProjectList(ListPath, List))) return false;

	FProjectListFile Loaded;
	if (!TestTrue(TEXT("Load"), FProjectFiles::LoadProjectList(ListPath, Loaded) == EProjectListRead::Read)) return false;
	TestEqual(TEXT("Location"), Loaded.LastLocation, List.LastLocation);
	if (!TestEqual(TEXT("One project"), Loaded.Projects.Num(), 1)) return false;
	TestEqual(TEXT("Path"), Loaded.Projects[0].ProjectFile, Project.ProjectFile);
	TestEqual(TEXT("Opened"), Loaded.Projects[0].LastOpened, Project.LastOpened);
	TestFalse(TEXT("bMissing isn't saved"), Loaded.Projects[0].bMissing);
	TestFalse(TEXT("A project folder isn't a station"), Loaded.Projects[0].IsStation());

	TestTrue(TEXT("Paths compare with either slash and any case"), FolderUtils::IsSamePath(TEXT("D:\\Somewhere\\a\\A.CCPROJ"), TEXT("D:/Somewhere/A/A.ccproj")));
	TestFalse(TEXT("Different files differ"), FolderUtils::IsSamePath(TEXT("D:/Somewhere/A/A.ccproj"), TEXT("D:/Somewhere/B/B.ccproj")));
	TestTrue(TEXT("Network paths keep their leading //"), FolderUtils::NormalizePath(TEXT("\\\\server\\share\\P\\P.ccproj")).StartsWith(TEXT("//server/share/")));
	TestTrue(TEXT("Doubled slashes inside a path don't matter"), FolderUtils::IsSamePath(TEXT("D:/Somewhere//A/A.ccproj"), TEXT("D:/Somewhere/A/A.ccproj")));

	// A list written by a newer version isn't overwritten (its new fields would be lost)
	FFileHelper::SaveStringToFile(TEXT("{ \"Version\": 99, \"Projects\": [] }"), *ListPath);
	TestFalse(TEXT("Newer list not overwritten"), FProjectFiles::SaveProjectList(ListPath, List));
	FString Json;
	FFileHelper::LoadFileToString(Json, *ListPath);
	TestTrue(TEXT("Still the newer file"), Json.Contains(TEXT("99")));

	// A damaged list (crash, bad hand edit) reads as unreadable, not missing, and is kept as .bad when saved over
	FFileHelper::SaveStringToFile(TEXT("{ not json"), *ListPath);
	FProjectListFile Damaged;
	TestTrue(TEXT("Damaged list: unreadable"), FProjectFiles::LoadProjectList(ListPath, Damaged) == EProjectListRead::Unreadable);
	TestTrue(TEXT("Saving over it works"), FProjectFiles::SaveProjectList(ListPath, List));
	FString Backup;
	TestTrue(TEXT("The damaged file is kept as .bad"), FFileHelper::LoadFileToString(Backup, *(ListPath + TEXT(".bad"))) && Backup.Contains(TEXT("not json")));
	TestFalse(TEXT("No .tmp left behind"), FPaths::FileExists(ListPath + TEXT(".tmp")));

	// A save stopped after deleting the old list but before renaming the new one: the finished .tmp is read
	IFileManager::Get().Move(*(ListPath + TEXT(".tmp")), *ListPath);
	FProjectListFile FromTemp;
	if (TestTrue(TEXT("Only the .tmp: read"), FProjectFiles::LoadProjectList(ListPath, FromTemp) == EProjectListRead::Read)) {
		TestEqual(TEXT("With its projects"), FromTemp.Projects.Num(), 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushProjectResolve, "CrowdCrush.Projects.ResolveAndRelocate", CC_TEST_FLAGS)
bool FCrowdCrushProjectResolve::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempFolder Location;
	const FString Map = TEXT("/Game/CrowdCrush/EmptyStationOpenWorldNoPartition");
	const auto IsKnownLevel = [&Map](const FString& MapPath) { return MapPath == Map; };
	FString ProjectFile, Error;
	if (!TestTrue(TEXT("Create"), FProjectFiles::CreateProject(Location.Path, TEXT("Real Name"), Map, ProjectFile, Error))) return false;

	// The list's copy may be out of date: the .ccproj wins
	FProjectInfo Stale;
	Stale.Name = TEXT("Old Name");
	Stale.MapPath = TEXT("/Game/Old");
	Stale.ProjectFile = ProjectFile.Replace(TEXT("/"), TEXT("\\"));
	Stale.bMissing = true;
	FProjectInfo Resolved;
	if (TestTrue(TEXT("Resolves"), FProjectFiles::ResolveProject(Stale, Map, IsKnownLevel, Resolved, Error))) {
		TestEqual(TEXT("Name from the .ccproj"), Resolved.Name, FString(TEXT("Real Name")));
		TestEqual(TEXT("Level from the .ccproj"), Resolved.MapPath, Map);
		TestEqual(TEXT("Path normalized"), Resolved.ProjectFile, ProjectFile);
		TestFalse(TEXT("Not missing"), Resolved.bMissing);
	}

	// A station opens on the stations' level, also from a list entry saved before 2026-10-31 that names its old level
	FProjectInfo Station;
	Station.Name = TEXT("DemoWalk");
	Station.MapPath = TEXT("/Game/Stations/DemoWalk");
	TestTrue(TEXT("Stations resolve on the stations' level"), FProjectFiles::ResolveProject(Station, Map, IsKnownLevel, Resolved, Error)
		&& Resolved.Name == Station.Name && Resolved.MapPath == Map && Resolved.IsStation());

	FProjectInfo Gone = Stale;
	Gone.ProjectFile = Location.Path / TEXT("Gone/Gone.ccproj");
	Error.Reset();
	TestFalse(TEXT("A missing .ccproj fails"), FProjectFiles::ResolveProject(Gone, Map, IsKnownLevel, Resolved, Error));
	TestFalse(TEXT("It says why"), Error.IsEmpty());

	FString OtherLevel;
	FProjectFiles::CreateProject(Location.Path, TEXT("Elsewhere"), TEXT("/Game/NotInThisBuild"), OtherLevel, Error);
	FProjectInfo Unknown;
	Unknown.ProjectFile = OtherLevel;
	Error.Reset();
	TestFalse(TEXT("A level this build doesn't have fails"), FProjectFiles::ResolveProject(Unknown, Map, IsKnownLevel, Resolved, Error));
	TestTrue(TEXT("It names the level"), Error.Contains(TEXT("/Game/NotInThisBuild")));

	// Relocating replaces the old entry; relocating to the same file keeps one entry
	FProjectListFile List;
	FProjectFiles::RecordOpened(List, Gone);
	FProjectFiles::ResolveProject(Stale, Map, IsKnownLevel, Resolved, Error);
	FProjectFiles::RecordRelocated(List, Gone.ProjectFile, Resolved);
	TestEqual(TEXT("One entry after relocating"), List.Projects.Num(), 1);
	TestTrue(TEXT("The new place"), FolderUtils::IsSamePath(List.Projects[0].ProjectFile, ProjectFile));
	FProjectFiles::RecordRelocated(List, ProjectFile, Resolved);
	TestEqual(TEXT("Same file: still one entry"), List.Projects.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushProjectListBookkeeping, "CrowdCrush.Projects.ListBookkeeping", CC_TEST_FLAGS)
bool FCrowdCrushProjectListBookkeeping::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempFolder Location;
	const FString Map = TEXT("/Game/CrowdCrush/EmptyStationOpenWorldNoPartition");
	FString ProjectFile, Error;
	if (!TestTrue(TEXT("Create"), FProjectFiles::CreateProject(Location.Path, TEXT("Here"), Map, ProjectFile, Error))) return false;

	// Stations are told apart by name: an entry saved before 2026-10-31 names the station's old level
	FProjectInfo Station;
	Station.Name = TEXT("DemoWalk");
	Station.MapPath = TEXT("/Game/Stations/DemoWalk");
	FProjectInfo GoneStation;
	GoneStation.Name = TEXT("Deleted");
	GoneStation.MapPath = Map;

	FProjectInfo Folder;
	Folder.Name = TEXT("Here");
	Folder.MapPath = Map;
	Folder.ProjectFile = ProjectFile;
	FProjectInfo Gone = Folder;
	Gone.Name = TEXT("Gone");
	Gone.ProjectFile = Location.Path / TEXT("Gone/Gone.ccproj");

	FProjectListFile List;
	Folder.LastOpened = FDateTime(2026, 1, 1);
	FProjectFiles::RecordOpened(List, Folder);
	Station.LastOpened = FDateTime(2026, 2, 1);
	FProjectFiles::RecordOpened(List, Station);
	FProjectFiles::RecordOpened(List, Gone);
	FProjectFiles::RecordOpened(List, GoneStation);

	// Opening again (the path written another way) replaces the entry
	FProjectInfo Reopened = Folder;
	Reopened.ProjectFile = ProjectFile.Replace(TEXT("/"), TEXT("\\"));
	Reopened.LastOpened = FDateTime(2026, 3, 1);
	FProjectFiles::RecordOpened(List, Reopened);
	TestEqual(TEXT("No duplicate entries"), List.Projects.Num(), 4);

	// The stations as listed now (UProjectSystem::FindStations): every one on the empty level
	FProjectInfo FreshStation;
	FreshStation.Name = TEXT("demowalk");
	FreshStation.MapPath = Map;
	TestTrue(TEXT("Same station: same name, any case or level"), FProjectFiles::IsSameProject(FreshStation, Station));
	TestFalse(TEXT("Stations with other names differ"), FProjectFiles::IsSameProject(FreshStation, GoneStation));
	FProjectInfo FolderNamedLikeStation = Folder;
	FolderNamedLikeStation.Name = Station.Name;
	TestFalse(TEXT("A project folder is never a station"), FProjectFiles::IsSameProject(Station, FolderNamedLikeStation) || FProjectFiles::IsSameProject(FolderNamedLikeStation, Station));
	const TArray<FProjectInfo> Merged = FProjectFiles::MergeProjects({ FreshStation }, List);
	if (!TestEqual(TEXT("Station, folder, missing folder; station without a layout left out"), Merged.Num(), 3)) return false;
	TestTrue(TEXT("Most recent first"), Merged[0].ProjectFile == Reopened.ProjectFile);
	TestEqual(TEXT("Station keeps its opened time"), Merged[1].LastOpened, Station.LastOpened);
	TestFalse(TEXT("Existing folder isn't missing"), Merged[0].bMissing);
	TestTrue(TEXT("Gone folder is missing"), Merged[2].bMissing);

	FProjectFiles::RemoveProject(List, Gone.ProjectFile);
	TestNull(TEXT("Removed"), FProjectFiles::FindProject(List, Gone));
	TestNotNull(TEXT("Others stay"), FProjectFiles::FindProject(List, Folder));
	FProjectFiles::RemoveProject(List, FString());
	TestNotNull(TEXT("Station entries can't be removed"), FProjectFiles::FindProject(List, Station));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushStationLayouts, "CrowdCrush.Projects.StationLayoutsLoad", CC_TEST_FLAGS)
bool FCrowdCrushStationLayouts::RunTest(const FString& Parameters) {
	// Every team layout is a station opened on the empty level (UProjectSystem::FindStations): each must load there completely
	const UWorld* EmptyLevel = LoadObject<UWorld>(nullptr, TEXT("/Game/CrowdCrush/EmptyStationOpenWorldNoPartition.EmptyStationOpenWorldNoPartition"));
	if (!TestNotNull(TEXT("The empty level loads"), EmptyLevel)) return false;
	const TArray<FString> Stations = FLayoutSaveLoad::FindSavedLayouts({ FLayoutSaveLoad::GetTeamLayoutDirectory() });
	TestTrue(TEXT("There are stations"), Stations.Num() > 0);

	for (const FString& Station : Stations) {
		// The empty level's meshes under their names, which layouts move or delete as level objects
		CrowdCrushTests::FTestWorld TestWorld([EmptyLevel](UWorld& World) {
			for (const AActor* Actor : EmptyLevel->PersistentLevel->Actors) {
				if (const AStaticMeshActor* LevelMesh = Cast<AStaticMeshActor>(Actor)) {
					FActorSpawnParameters Params;
					Params.Name = LevelMesh->GetFName();
					World.SpawnActor<AStaticMeshActor>(Params)->GetStaticMeshComponent()->SetStaticMesh(LevelMesh->GetStaticMeshComponent()->GetStaticMesh());
				}
			}
		});
		ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
		const UWaypointHandlerSubsystem* Waypoints = TestWorld.World->GetSubsystem<UWaypointHandlerSubsystem>();
		if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Waypoint handler exists"), Waypoints)) return false;

		// The team's file itself, not a user copy of the same name
		const FString FilePath = FLayoutSaveLoad::GetTeamLayoutDirectory() / (Station + TEXT(".json"));
		FLayoutSaveFile File;
		FString JsonText, Message;
		if (!TestTrue(FString::Printf(TEXT("%s is a layout file"), *Station), FFileHelper::LoadFileToString(JsonText, *FilePath)
			&& FJsonObjectConverter::JsonObjectStringToUStruct(JsonText, &File))) continue;
		if (!TestTrue(FString::Printf(TEXT("%s loads"), *Station), FLayoutSaveLoad::LoadFromFile(*Layout, FilePath, Message))) continue;

		// Level objects not in the file are deleted, so only an object that failed to load or a missing level object makes a difference
		TestEqual(FString::Printf(TEXT("%s: every object loaded (%s)"), *Station, *Message), Layout->GetObjects().Num(), File.Objects.Num());
		// A type path that doesn't resolve (e.g. /Script/Gam300.* without its redirect) only logs a warning: the step is left
		// out, or a target class is dropped and the step kept without its target
		int32 StepsInFile = 0, StepsLoaded = 0, TargetsInFile = 0, TargetsLoaded = 0;
		for (const FLayoutSaveObject& Saved : File.Objects) {
			StepsInFile += Saved.Steps.Num();
			for (const FLayoutSaveStep& Step : Saved.Steps) {
				TargetsInFile += Step.TargetClass.IsEmpty() ? 0 : 1;
			}
		}
		for (const FLayoutObject& Object : Layout->GetObjects()) {
			const ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Object.Actor);
			if (!Spawner) continue;
			StepsLoaded += Spawner->controllers.Num();
			for (const FControllerEntry& Step : Spawner->controllers) {
				if (Step.ActorClass) {
					++TargetsLoaded;
					// A SET step's name is a set's (a member is picked, as agents do), a NAME step's a waypoint's
					TestNotNull(FString::Printf(TEXT("%s: %s's step finds %s"), *Station, *Spawner->GetWaypointName(), *Step.Name),
						Step.Mode == EControllerNameMode::SET ? Waypoints->ChooseRandomWaypoint(Step) : Waypoints->GetWaypointByName(Step.ActorClass, Step.Name));
				}
			}
		}
		TestEqual(FString::Printf(TEXT("%s: every step loaded"), *Station), StepsLoaded, StepsInFile);
		TestEqual(FString::Printf(TEXT("%s: every step's target class loaded"), *Station), TargetsLoaded, TargetsInFile);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushProjectMigrate, "CrowdCrush.Projects.MigrateOldProject", CC_TEST_FLAGS)
bool FCrowdCrushProjectMigrate::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempFolder OldLayouts, Location;
	const FString Map = TEXT("/Game/CrowdCrush/EmptyStationOpenWorld");

	// A version-1 project: Saved/Layouts/<Name>.json with a model in <Name>_Models
	FFileHelper::SaveStringToFile(TEXT("{ \"Version\": 6 }"), *(OldLayouts.Path / TEXT("Old.json")));
	FFileHelper::SaveStringToFile(TEXT("model"), *(OldLayouts.Path / TEXT("Old_Models/Duck/Duck.glb")));

	FString ProjectFile, Error;
	if (!TestTrue(TEXT("Migrate"), FProjectFiles::MigrateOldProject(TEXT("Old"), Map, OldLayouts.Path, Location.Path, ProjectFile, Error))) return false;
	TestTrue(TEXT("Its own folder"), FolderUtils::IsSamePath(ProjectFile, Location.Path / TEXT("Old/Old.ccproj")));
	TestTrue(TEXT("Layout copied"), FPaths::FileExists(FProjectFiles::GetLayoutFile(ProjectFile)));
	TestTrue(TEXT("Models copied next to it"), FPaths::FileExists(FLayoutSaveLoad::GetModelDirectoryForFile(FProjectFiles::GetLayoutFile(ProjectFile)) / TEXT("Duck/Duck.glb")));
	TestTrue(TEXT("Old files kept"), FPaths::FileExists(OldLayouts.Path / TEXT("Old.json")));

	FProjectManifest Manifest;
	if (TestTrue(TEXT("Manifest"), FProjectFiles::ReadManifest(ProjectFile, Manifest, Error))) {
		TestEqual(TEXT("Keeps its level"), Manifest.MapPath, Map);
	}

	FString Again;
	TestTrue(TEXT("Migrating again reuses the folder"), FProjectFiles::MigrateOldProject(TEXT("Old"), Map, OldLayouts.Path, Location.Path, Again, Error) && FolderUtils::IsSamePath(Again, ProjectFile));

	// A folder of that name holding something else isn't touched
	IFileManager::Get().MakeDirectory(*(Location.Path / TEXT("Taken")), true);
	FString TakenProjectFile;
	if (TestTrue(TEXT("Never saved, name taken"), FProjectFiles::MigrateOldProject(TEXT("Taken"), Map, OldLayouts.Path, Location.Path, TakenProjectFile, Error))) {
		TestTrue(TEXT("Goes to <Name> (2)"), FolderUtils::IsSamePath(TakenProjectFile, Location.Path / TEXT("Taken (2)/Taken (2).ccproj")));
		TestFalse(TEXT("No layout: it was never saved"), FPaths::FileExists(FProjectFiles::GetLayoutFile(TakenProjectFile)));
	}

	// A project the user made with the same name and level isn't mistaken for an earlier migration
	FString UserMade;
	FProjectFiles::CreateProject(Location.Path, TEXT("Untitled Project 1"), Map, UserMade, Error);
	FString Migrated;
	if (TestTrue(TEXT("Same name as a user's project"), FProjectFiles::MigrateOldProject(TEXT("Untitled Project 1"), Map, OldLayouts.Path, Location.Path, Migrated, Error))) {
		TestFalse(TEXT("Not the user's folder"), FolderUtils::IsSamePath(Migrated, UserMade));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushProjectMigrateList, "CrowdCrush.Projects.MigrateOldProjectList", CC_TEST_FLAGS)
bool FCrowdCrushProjectMigrateList::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempFolder OldSaved, Location;
	const FString OldListPath = OldSaved.Path / TEXT("Projects.json");
	const FString OldLayouts = OldSaved.Path / TEXT("Layouts");
	const auto IsFolderProject = [](const FString& MapPath) { return MapPath == TEXT("/Game/CrowdCrush/EmptyStationOpenWorld"); };
	FProjectListFile List;
	TArray<FString> Errors;

	TestFalse(TEXT("No old list: nothing to do"), FProjectFiles::MigrateOldProjectList(OldListPath, OldLayouts, Location.Path, IsFolderProject, List, Errors));

	// Version 1: two projects made with New Project and a station's opened time. "Blocked" can't get a folder.
	FFileHelper::SaveStringToFile(TEXT("{ \"Projects\": ["
		"{ \"Name\": \"Mine\", \"MapPath\": \"/Game/CrowdCrush/EmptyStationOpenWorld\", \"LastOpened\": \"2026.10.01-10.00.00\" },"
		"{ \"Name\": \"Blocked\", \"MapPath\": \"/Game/CrowdCrush/EmptyStationOpenWorld\" },"
		"{ \"Name\": \"DemoWalk\", \"MapPath\": \"/Game/Stations/DemoWalk\", \"LastOpened\": \"2026.10.02-10.00.00\" } ] }"), *OldListPath);
	FFileHelper::SaveStringToFile(TEXT("{ \"Version\": 6 }"), *(OldLayouts / TEXT("Mine.json")));
	// Every folder name MigrateOldProject would try for "Blocked" is a file, so it fails
	FFileHelper::SaveStringToFile(TEXT("x"), *(Location.Path / TEXT("Blocked")));
	for (int32 Number = 2; Number <= FProjectFiles::MaxNameNumber; ++Number) {
		FFileHelper::SaveStringToFile(TEXT("x"), *(Location.Path / FString::Printf(TEXT("Blocked (%d)"), Number)));
	}

	TestTrue(TEXT("Old list read"), FProjectFiles::MigrateOldProjectList(OldListPath, OldLayouts, Location.Path, IsFolderProject, List, Errors));
	TestEqual(TEXT("One failed"), Errors.Num(), 1);
	TestTrue(TEXT("Migrating leaves the old list alone"), FPaths::FileExists(OldListPath));
	if (!TestEqual(TEXT("Mine and DemoWalk listed"), List.Projects.Num(), 2)) return false;
	const FProjectInfo* Mine = List.Projects.FindByPredicate([](const FProjectInfo& P) { return P.Name == TEXT("Mine"); });
	const FProjectInfo* Demo = List.Projects.FindByPredicate([](const FProjectInfo& P) { return P.Name == TEXT("DemoWalk"); });
	if (!TestNotNull(TEXT("Mine"), Mine) || !TestNotNull(TEXT("DemoWalk"), Demo)) return false;
	TestFalse(TEXT("Mine is a folder now"), Mine->IsStation());
	TestTrue(TEXT("With its layout"), FPaths::FileExists(FProjectFiles::GetLayoutFile(Mine->ProjectFile)));
	TestEqual(TEXT("Keeps its opened time"), Mine->LastOpened, FDateTime(2026, 10, 1, 10, 0, 0));
	TestTrue(TEXT("DemoWalk stays a station"), Demo->IsStation());
	TestEqual(TEXT("DemoWalk keeps its opened time"), Demo->LastOpened, FDateTime(2026, 10, 2, 10, 0, 0));

	// Next start, with the way cleared: every project copied, no duplicates, the old list set aside
	IFileManager::Get().Delete(*(Location.Path / TEXT("Blocked")));
	Errors.Reset();
	TestTrue(TEXT("Again"), FProjectFiles::MigrateOldProjectList(OldListPath, OldLayouts, Location.Path, IsFolderProject, List, Errors));
	TestEqual(TEXT("No errors"), Errors.Num(), 0);
	TestEqual(TEXT("Blocked added, nothing twice"), List.Projects.Num(), 3);
	TestTrue(TEXT("Retire"), FProjectFiles::RetireOldProjectList(OldListPath));
	TestFalse(TEXT("Old list renamed"), FPaths::FileExists(OldListPath));
	TestTrue(TEXT("Kept as .migrated"), FPaths::FileExists(OldListPath + TEXT(".migrated")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutProjectFile, "CrowdCrush.Layout.SaveLoad.ProjectFolder", CC_TEST_FLAGS)
bool FCrowdCrushLayoutProjectFile::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;
	CrowdCrushTests::FTempFolder Folder;
	const FString FilePath = Folder.Path / TEXT("Nested/Layout.json");

	Layout->SpawnObjectAt(Layout->FindObjectType(TEXT("Wall")), FTransform(FVector(100, 200, 150)));
	FString Message;
	if (!TestTrue(TEXT("Save to a path (makes its folder)"), FLayoutSaveLoad::SaveToFile(*Layout, FilePath, Message))) return false;
	TestTrue(TEXT("File there"), FPaths::FileExists(FilePath));

	Layout->DeleteAllObjects();
	if (!TestTrue(TEXT("Load from the path"), FLayoutSaveLoad::LoadFromFile(*Layout, FilePath, Message))) return false;
	if (TestEqual(TEXT("Object back"), Layout->GetObjects().Num(), 1)) {
		TestTrue(TEXT("Where it was"), Layout->GetObjects()[0].Actor->GetActorLocation().Equals(FVector(100, 200, 150), 0.1));
	}
	TestTrue(TEXT("Model folder is <file>_Models"), FolderUtils::IsSamePath(FLayoutSaveLoad::GetModelDirectoryForFile(FilePath), Folder.Path / TEXT("Nested/Layout_Models")));
	TestTrue(TEXT("Named layouts' model folder unchanged"), FolderUtils::IsSamePath(FLayoutSaveLoad::GetModelDirectory(TEXT("x")), FLayoutSaveLoad::GetLayoutDirectory() / TEXT("x_Models")));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Station map (OSM)
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushStationMapGeo, "CrowdCrush.StationMap.GeoRoundTrip", CC_TEST_FLAGS)
bool FCrowdCrushStationMapGeo::RunTest(const FString& Parameters) {
	const AOsmMapActor* Map = GetDefault<AOsmMapActor>();

	TestTrue(TEXT("The origin is at the actor"), Map->GeoToLocal(Map->OriginLat, Map->OriginLon).IsNearlyZero(0.01));

	// 0.001° of latitude is about 110.5 m north (+X)
	const FVector North = Map->GeoToLocal(Map->OriginLat + 0.001, Map->OriginLon);
	TestNearlyEqual(TEXT("0.001 deg north is ~110.5 m along +X"), North.X, 11054.0, 1.0);
	TestNearlyEqual(TEXT("North has no east component"), North.Y, 0.0, 0.01);
	TestTrue(TEXT("East is +Y"), Map->GeoToLocal(Map->OriginLat, Map->OriginLon + 0.001).Y > 0.0);

	double Lat = 0.0, Lon = 0.0;
	Map->LocalToGeo(Map->GeoToLocal(1.41, 103.91), Lat, Lon);
	TestNearlyEqual(TEXT("Latitude round trip"), Lat, 1.41, 1e-9);
	TestNearlyEqual(TEXT("Longitude round trip"), Lon, 103.91, 1e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushStationMapPrism, "CrowdCrush.StationMap.ConcavePrism", CC_TEST_FLAGS)
bool FCrowdCrushStationMapPrism::RunTest(const FString& Parameters) {
	// An L-shaped footprint (concave), 30,000 cm² of roof
	const TArray<FVector> Footprint = {
		FVector(0, 0, 0), FVector(200, 0, 0), FVector(200, 100, 0), FVector(100, 100, 0), FVector(100, 200, 0), FVector(0, 200, 0)
	};
	FOsmMeshSection Section;
	Section.AddPrism(Footprint, 0.0, 300.0);

	// Walls: two triangles per edge on each side. Roof: N - 2 triangles, added last.
	const int32 N = Footprint.Num();
	TestEqual(TEXT("Triangle count"), Section.Triangles.Num() / 3, 4 * N + (N - 2));

	double RoofArea = 0.0;
	for (int32 Index = Section.Triangles.Num() - 3 * (N - 2); Index < Section.Triangles.Num(); Index += 3) {
		const FVector& A = Section.Vertices[Section.Triangles[Index]];
		const FVector& B = Section.Vertices[Section.Triangles[Index + 1]];
		const FVector& C = Section.Vertices[Section.Triangles[Index + 2]];
		TestNearlyEqual(TEXT("Roof is at the top"), A.Z, 300.0, 0.01);
		RoofArea += FVector::CrossProduct(B - A, C - A).Size() * 0.5;
	}
	// Ear clipping that cut across the notch would cover more than the L
	TestNearlyEqual(TEXT("Roof covers exactly the L"), RoofArea, 30000.0, 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushStationMapDatabase, "CrowdCrush.StationMap.DatabaseFootprint", CC_TEST_FLAGS)
bool FCrowdCrushStationMapDatabase::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	const AOsmMapActor* Map = TestWorld.World->SpawnActor<AOsmMapActor>();
	if (!TestNotNull(TEXT("Map spawned"), Map)) return false;

	TestTrue(TEXT("The database file exists (Content/OsmData)"), FPaths::FileExists(Map->GetDatabaseFullPath()));

	// Punggol MRT, the shipped station. The map's default origin is the centre of its footprint.
	TArray<FVector> Footprint;
	if (!TestTrue(TEXT("Punggol MRT footprint is in the database"), Map->GetBuildingFootprint(35091648, Footprint))) return false;
	TestTrue(TEXT("Footprint has at least 3 corners"), Footprint.Num() >= 3);
	TestTrue(TEXT("Closing corner is dropped"), FVector::DistSquared2D(Footprint[0], Footprint.Last()) >= 1.0);
	FVector Centre = FVector::ZeroVector;
	for (const FVector& Point : Footprint) Centre += Point;
	Centre /= Footprint.Num();
	TestTrue(TEXT("Footprint is centred near the map origin (within 50 m)"), Centre.Size2D() < 5000.0);

	TArray<FVector> Missing;
	TestFalse(TEXT("A building that isn't in the database has no footprint"), Map->GetBuildingFootprint(1, Missing));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushStationMapGround, "CrowdCrush.StationMap.GroundCoversData", CC_TEST_FLAGS)
bool FCrowdCrushStationMapGround::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	const AOsmMapActor* Map = TestWorld.World->SpawnActor<AOsmMapActor>();
	if (!TestNotNull(TEXT("Map spawned"), Map)) return false;

	FBox Data;
	if (!TestTrue(TEXT("The database's area is known once it's open"), Map->GetDataBounds(Data))) return false;
	// The shipped map covers all of Singapore, well past 1.5 km from Punggol MRT in every direction
	TestTrue(TEXT("The data reaches past 1.5 km from the station"), Data.Max.X > 150000.0 && Data.Max.Y > 150000.0);

	// The actor sits at the origin, so the ground's world bounds are in actor space
	const FBox Ground = Map->GroundMesh->Bounds.GetBox();
	const double Margin = Map->GroundMarginM * 100.0 - 1.0;
	TestTrue(TEXT("Ground reaches past the data on every side by the margin"),
		Ground.Min.X <= Data.Min.X - Margin && Ground.Min.Y <= Data.Min.Y - Margin &&
		Ground.Max.X >= Data.Max.X + Margin && Ground.Max.Y >= Data.Max.Y + Margin);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushStationMapSettings, "CrowdCrush.StationMap.SettingsStationsExist", CC_TEST_FLAGS)
bool FCrowdCrushStationMapSettings::RunTest(const FString& Parameters) {
	const UStationMapSettings* Settings = GetDefault<UStationMapSettings>();
	auto LevelExists = [](const TSoftObjectPtr<UWorld>& Level) {
		return !Level.IsNull() && FPackageName::DoesPackageExist(Level.ToSoftObjectPath().GetLongPackageName());
	};

	TestTrue(TEXT("The map level exists"), LevelExists(Settings->MapLevel));
	TestTrue(TEXT("At least one station is listed"), Settings->Stations.Num() > 0);

	// Each row must be on the map: a station of the shipped database by name, or a building in it
	CrowdCrushTests::FTestWorld TestWorld;
	const AOsmMapActor* Map = TestWorld.World->SpawnActor<AOsmMapActor>();
	if (!TestNotNull(TEXT("Map spawned"), Map)) return false;
	TArray<FOsmStation> Stations;
	Map->GetStations(Stations);
	for (const FStationMapEntry& Entry : Settings->Stations) {
		const bool bStation = Stations.ContainsByPredicate([&Entry](const FOsmStation& Station) {
			return UStationMapSettings::StationNamesMatch(Entry.StationName, Station.Name);
		});
		TArray<FVector> Footprint;
		const bool bBuilding = Entry.OsmBuildingId != 0 && Map->GetBuildingFootprint(Entry.OsmBuildingId, Footprint);
		TestTrue(FString::Printf(TEXT("%s is a station in the map's database, or its OSM building is"), *Entry.StationName), bStation || bBuilding);
		// No station is allowed (shown grey); a set one must be a team layout, which the start menu lists too
		if (!Entry.TargetStation.IsEmpty()) {
			TestFalse(FString::Printf(TEXT("%s's station %s is a team layout"), *Entry.StationName, *Entry.TargetStation),
				FLayoutSaveLoad::FindLayoutFile(Entry.TargetStation, { FLayoutSaveLoad::GetTeamLayoutDirectory() }).IsEmpty());
		}
	}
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
		// Spawners load it by path in BeginPlay; without it no agents spawn
		TEXT("/Game/Mass/Config/DA_CrowdAgent.DA_CrowdAgent"),
	};
	for (const TCHAR* Path : Assets) {
		TestNotNull(FString::Printf(TEXT("%s loads"), Path), StaticLoadObject(UObject::StaticClass(), nullptr, Path));
	}
	TestNotNull(TEXT("waypointbp class loads"), StaticLoadClass(AActor::StaticClass(), nullptr, TEXT("/Game/CustomBlueprints/waypointbp.waypointbp_C")));
	TestNotNull(TEXT("spawnerwaypointbp class loads"), StaticLoadClass(AActor::StaticClass(), nullptr, TEXT("/Game/CustomBlueprints/spawnerwaypointbp.spawnerwaypointbp_C")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushPauseReflection, "CrowdCrush.Contracts.PauseReflection", CC_TEST_FLAGS)
bool FCrowdCrushPauseReflection::RunTest(const FString& Parameters) {
	// UCrowdSimulationSubsystem sets this protected engine property by reflection so the camera works while paused
	const FBoolProperty* FullTick = FindFProperty<FBoolProperty>(APlayerController::StaticClass(), TEXT("bShouldPerformFullTickWhenPaused"));
	TestNotNull(TEXT("APlayerController::bShouldPerformFullTickWhenPaused exists"), FullTick);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushThemeFonts, "CrowdCrush.Contracts.ThemeFonts", CC_TEST_FLAGS)
bool FCrowdCrushThemeFonts::RunTest(const FString& Parameters) {
	// A missing or renamed Content/UI/Fonts file only shows as boxes instead of icons, so check it loads
	TestTrue(TEXT("Icon font file exists"), FPaths::FileExists(ImGuiTheme::GetIconFontPath()));

	// A temporary ImGui context, so the game's own (if any) is left alone. The plugin only sets ImGui's allocators when it
	// makes its first context, which a test run hasn't done (the defaults assert), so use FMemory and put them back after.
	ImGuiMemAllocFunc PreviousAlloc = nullptr;
	ImGuiMemFreeFunc PreviousFree = nullptr;
	void* PreviousUserData = nullptr;
	ImGui::GetAllocatorFunctions(&PreviousAlloc, &PreviousFree, &PreviousUserData);
	ImGui::SetAllocatorFunctions([](size_t Size, void*) { return FMemory::Malloc(Size); }, [](void* Ptr, void*) { FMemory::Free(Ptr); });
	ImGuiContext* const PreviousContext = ImGui::GetCurrentContext();
	ImGuiContext* const Context = ImGui::CreateContext();
	ImGui::SetCurrentContext(Context);	// CreateContext keeps the previous one current
	ON_SCOPE_EXIT {
		ImGui::DestroyContext(Context);
		ImGui::SetCurrentContext(PreviousContext);
		ImGui::SetAllocatorFunctions(PreviousAlloc, PreviousFree, PreviousUserData);
	};

	ImFontAtlas& Atlas = *ImGui::GetIO().Fonts;
	TestTrue(TEXT("Icon font loads"), ImGuiTheme::AddFonts(Atlas));
	ImFont* Heading = ImGuiTheme::GetHeadingFont(Atlas);
	if (!TestNotNull(TEXT("Heading font added"), Heading) || !TestTrue(TEXT("Has a default font"), Atlas.Fonts.Size > 0)) return false;
	// U+F04B is ICON_FA_PLAY, on the Run Simulation button
	TestTrue(TEXT("Icons merged into the default font"), Atlas.Fonts[0]->IsGlyphInFont(0xF04B));
	TestTrue(TEXT("Icons merged into the heading font"), Heading->IsGlyphInFont(0xF04B));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushZonesQueueNatural, "CrowdCrush.Zones.QueueNatural", CC_TEST_FLAGS)
bool FCrowdCrushZonesQueueNatural::RunTest(const FString& Parameters) {
	// A queue as people make one: each agent's own gap (the impatient tailgate) and lean to the side (a third of it at the
	// front, fanning out further back), its turn when it came (the impatient and brisk may cut in, never ahead of the front)
	const FCrowdGateTuning Tuning;
	const float R = 30.f, Speed = 140.f;
	const auto Ask = [&](double Along, float Patience, float Pace, uint32 Seed) {
		return FCrowdGateAsk{ Along, 1, R, Speed, Patience, Pace, Seed };
	};
	FCrowdZoneGate Gate;
	FCrowdQueueSpot Spot;
	const FMassEntityHandle InIt(100, 1);
	TestTrue(TEXT("The first goes in"), Gate.AskToEnter(InIt, 1, 0., Ask(-50., 0.5f, 0.5f, 1), Tuning, Spot));
	TArray<FMassEntityHandle> Queued;
	for (int32 i{}; i < 8; ++i) {
		const FMassEntityHandle Agent(i + 1, 1);
		Queued.Add(Agent);
		// Patience from the most impatient to the most patient; nobody brisk enough to cut in (Pace 0)
		Gate.AskToEnter(Agent, 1, 0.1 * (i + 1), Ask(-200., float(i) / 7.f, 0.f, 1000 + i), Tuning, Spot);
	}
	double MaxBeside{}, FrontBeside{};
	double Previous{ 0. };
	bool bSpacedRight{ true };
	for (int32 i{}; i < Queued.Num(); ++i) {
		FCrowdQueueSpot Place;
		TestTrue(TEXT("Queued with a place"), Gate.GetPlace(Queued[i], Place));
		TestEqual(TEXT("In the order they came"), Gate.CountAhead(Queued[i]), i);
		if (i == 0) {
			TestEqual(TEXT("The front one HoldDistance before the mouth"), Place.Along, -double(Tuning.HoldDistance), 1e-6);
			FrontBeside = FMath::Abs(Place.Beside);
		}
		else {
			// Both personal spaces, plus its own gap: within its patience's gap, varied either way
			const double Gap{ Previous - Place.Along - 2. * R };
			const double Kept{ CrowdTuning::ByTrait(Tuning.GapByPatience, float(i) / 7.f) };
			bSpacedRight &= Gap >= Kept * (1. - Tuning.GapVariation) - 1e-6 && Gap <= Kept * (1. + Tuning.GapVariation) + 1e-6;
		}
		MaxBeside = FMath::Max(MaxBeside, FMath::Abs(Place.Beside));
		Previous = Place.Along;
	}
	TestTrue(TEXT("Each behind the one ahead by both personal spaces and its own gap"), bSpacedRight);
	TestTrue(TEXT("Never further aside than the sway"), MaxBeside <= Tuning.QueueSway + 1e-6);
	TestTrue(TEXT("The front one a third of it at most"), FrontBeside <= Tuning.QueueSway / 3. + 1e-6);
	TestTrue(TEXT("Not a straight line"), MaxBeside > 1.);
	TArray<FMassEntityHandle> ToWake;
	Gate.TakeAgentsToWake(ToWake);
	TestTrue(TEXT("Every one that joined is woken"), Algo::AllOf(Queued, [&](FMassEntityHandle Agent) { return ToWake.Contains(Agent); }));

	// Cutting in: the impatient and brisk only, never past the front one
	FCrowdGateTuning Cutting{ Tuning };
	Cutting.CutChance = 1.f;
	Cutting.CutSeconds = 100.f;
	const FMassEntityHandle Cutter(50, 1), Polite(51, 1);
	Gate.AskToEnter(Cutter, 1, 2., Ask(-250., 0.f, 1.f, 7), Cutting, Spot);
	TestEqual(TEXT("Impatient and brisk: cuts in, right behind the front one"), Gate.CountAhead(Cutter), 1);
	Gate.AskToEnter(Polite, 1, 2.1, Ask(-250., 1.f, 1.f, 8), Cutting, Spot);
	TestEqual(TEXT("Patient: takes its turn at the back"), Gate.CountAhead(Polite), Queued.Num() + 1);
	ToWake.Reset();
	Gate.TakeAgentsToWake(ToWake);
	TestTrue(TEXT("Those it cut in ahead of are woken (their places moved back)"), ToWake.Contains(Queued.Last()) && !ToWake.Contains(Queued[0]));

	// Its pass depth: the next one is let in once the one in it is that deep (not once it's out); a short zone, at its half
	Gate.Reset();
	const FMassEntityHandle A(1, 1), B(2, 1);
	const FCrowdGateTuning Single{ CrowdCrushTests::SingleFileGates() };
	TestTrue(TEXT("A in"), Gate.AskToEnter(A, 1, 0., Ask(-50., 0.5f, 0.5f, 1), Single, Spot));
	Gate.AskToEnter(B, 1, 0.1, Ask(-150., 0.5f, 0.5f, 2), Single, Spot);
	Gate.Update({ FCrowdGateOccupant{ A, 60., 940. } }, 1, 100., 0.2, Single);
	TestTrue(TEXT("A short of the pass depth: B waits"), Gate.IsQueued(B));
	Gate.AskToEnter(B, 1, 0.3, Ask(-150., 0.5f, 0.5f, 2), Single, Spot);
	Gate.Update({ FCrowdGateOccupant{ A, 120., 880. } }, 1, 100., 0.3, Single);
	TestTrue(TEXT("A past it: B let in, A still in the zone"), Gate.IsAdmitted(B));
	Gate.Reset();
	Gate.AskToEnter(A, 1, 0., Ask(-50., 0.5f, 0.5f, 1), Single, Spot);
	Gate.AskToEnter(B, 1, 0.1, Ask(-150., 0.5f, 0.5f, 2), Single, Spot);
	Gate.Update({ FCrowdGateOccupant{ A, 60., 60. } }, 1, 100., 0.2, Single);
	TestTrue(TEXT("A 1.2 m zone: past its middle is past"), Gate.IsAdmitted(B));
	Gate.Reset();
	Gate.AskToEnter(A, 1, 0., Ask(-50., 0.5f, 0.5f, 1), Single, Spot);
	Gate.AskToEnter(B, 1, 0.1, Ask(-150., 0.5f, 0.5f, 2), Single, Spot);
	Gate.Update({ FCrowdGateOccupant{ A, 900., 100. } }, 1, 0., 0.2, Single);
	TestTrue(TEXT("No pass depth: B waits until A is out"), Gate.IsQueued(B));
	// Spacing: past the pass depth, B is still let in only once A is EntrySpacing ahead of it, wherever B stands (pushed up
	// to the mouth, it waits longer than at its place)
	FCrowdGateTuning Spaced{ Single };
	Spaced.EntrySpacing = 150.f;
	Gate.Reset();
	Gate.AskToEnter(A, 1, 0., Ask(-50., 0.5f, 0.5f, 1), Spaced, Spot);
	Gate.AskToEnter(B, 1, 0.1, Ask(-10., 0.5f, 0.5f, 2), Spaced, Spot);
	Gate.Update({ FCrowdGateOccupant{ A, 120., 880. } }, 1, 100., 0.2, Spaced);
	TestTrue(TEXT("A past the paddles, B at the mouth only 1.3 m behind it: B waits"), Gate.IsQueued(B));
	Gate.AskToEnter(B, 1, 0.3, Ask(-10., 0.5f, 0.5f, 2), Spaced, Spot);
	Gate.Update({ FCrowdGateOccupant{ A, 145., 855. } }, 1, 100., 0.3, Spaced);
	TestTrue(TEXT("A 1.55 m ahead of B: B let in"), Gate.IsAdmitted(B));
	Gate.Reset();
	const FMassEntityHandle C(3, 1);
	Gate.AskToEnter(A, 1, 0., Ask(-50., 0.5f, 0.5f, 1), Spaced, Spot);
	Gate.Update({ FCrowdGateOccupant{ A, 120., 880. } }, 1, 100., 0.1, Spaced);
	TestFalse(TEXT("Nobody queued, A past the paddles, C walking up right behind it: not let straight in"),
		Gate.AskToEnter(C, 1, 0.2, Ask(-5., 0.5f, 0.5f, 3), Spaced, Spot));
	TestTrue(TEXT("... but 1 m back, it is"), Gate.AskToEnter(B, 1, 0.2, Ask(-100., 0.5f, 0.5f, 2), Spaced, Spot) || Gate.IsQueued(B));

	// The task's steps: it stays for a small gap, notices a bigger one, steps up after reacting, gives way at once
	TestTrue(TEXT("A small gap: stays"), FQueueAtGateTask::DecideStep(10., 30., -1., 5.) == ECrowdQueueStep::Stay);
	TestTrue(TEXT("A real gap: notices"), FQueueAtGateTask::DecideStep(80., 30., -1., 5.) == ECrowdQueueStep::Notice);
	TestTrue(TEXT("... still reacting"), FQueueAtGateTask::DecideStep(80., 30., 5.5, 5.2) == ECrowdQueueStep::Reacting);
	TestTrue(TEXT("... reacted: steps up"), FQueueAtGateTask::DecideStep(80., 30., 5.5, 5.5) == ECrowdQueueStep::StepUp);
	TestTrue(TEXT("Its place behind it (someone cut in): gives way"), FQueueAtGateTask::DecideStep(-40., 30., -1., 5.) == ECrowdQueueStep::StepBack);
	const double Slow{ FQueueAtGateTask::ReactionSeconds(Tuning, 0.f, 3, 0) }, Brisk{ FQueueAtGateTask::ReactionSeconds(Tuning, 1.f, 3, 0) };
	TestTrue(TEXT("The brisk react sooner"), Brisk < Slow);
	TestTrue(TEXT("Within its pace's reaction time, varied"), Slow <= Tuning.ReactionByPace.Min * (1. + Tuning.ReactionVariation) + 1e-6
		&& Slow >= Tuning.ReactionByPace.Min * (1. - Tuning.ReactionVariation) - 1e-6);
	TestTrue(TEXT("Different each time"), !FMath::IsNearlyEqual(FQueueAtGateTask::ReactionSeconds(Tuning, 0.5f, 3, 0), FQueueAtGateTask::ReactionSeconds(Tuning, 0.5f, 3, 1)));
	TestEqual(TEXT("Far off: its walking speed"), double(FQueueAtGateTask::SpeedTo(Tuning, 0.5f, 140.f, 400.)), 140., 1e-3);
	TestTrue(TEXT("Stepping up: slower, the slow the slowest"), FQueueAtGateTask::SpeedTo(Tuning, 0.f, 140.f, 60.) < FQueueAtGateTask::SpeedTo(Tuning, 1.f, 140.f, 60.)
		&& FQueueAtGateTask::SpeedTo(Tuning, 1.f, 140.f, 60.) < 140.f);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Site import (SiteImport plugin, USiteImportSubsystem): floorplan pictures to walls
// ---------------------------------------------------------------------------------------------------------------------

namespace CrowdCrushTests {
	/** Every solid cell of Grid is in exactly one of Rects, and Rects cover no free cell. */
	bool RectsCoverExactly(const FOccupancyGrid& Grid, const TArray<FGridRect>& Rects) {
		TArray<int32> Covered;
		Covered.SetNumZeroed(Grid.GetWidth() * Grid.GetHeight());
		for (const FGridRect& Rect : Rects) {
			if (Rect.Width <= 0 || Rect.Height <= 0) return false;
			for (int32 Y = Rect.Y; Y < Rect.Y + Rect.Height; ++Y) {
				for (int32 X = Rect.X; X < Rect.X + Rect.Width; ++X) {
					if (!Grid.IsSolid(X, Y)) return false;
					++Covered[Grid.Index(X, Y)];
				}
			}
		}
		for (int32 Y = 0; Y < Grid.GetHeight(); ++Y) {
			for (int32 X = 0; X < Grid.GetWidth(); ++X) {
				if (Covered[Grid.Index(X, Y)] != (Grid.IsSolid(X, Y) ? 1 : 0)) return false;
			}
		}
		return true;
	}

	/** A floorplan picture of Width x Height white pixels. */
	FGrayImage WhiteImage(int32 Width, int32 Height) {
		FGrayImage Image;
		Image.Width = Width;
		Image.Height = Height;
		Image.Pixels.Init(255, Width * Height);
		return Image;
	}

	void PaintRect(FGrayImage& Image, const FGridRect& Rect, uint8 Value) {
		for (int32 Y = Rect.Y; Y < Rect.Y + Rect.Height; ++Y) {
			for (int32 X = Rect.X; X < Rect.X + Rect.Width; ++X) {
				Image.Pixels[Y * Image.Width + X] = Value;
			}
		}
	}

	/**
	 * A room as drawn on a plan: a black frame Thickness px thick round the whole picture, with a doorway DoorWidth px wide
	 * in the middle of the bottom wall.
	 */
	FGrayImage RoomImage(int32 Width, int32 Height, int32 Thickness, int32 DoorWidth) {
		FGrayImage Image = WhiteImage(Width, Height);
		PaintRect(Image, { 0, 0, Width, Thickness }, 0);
		PaintRect(Image, { 0, Height - Thickness, Width, Thickness }, 0);
		PaintRect(Image, { 0, 0, Thickness, Height }, 0);
		PaintRect(Image, { Width - Thickness, 0, Thickness, Height }, 0);
		PaintRect(Image, { (Width - DoorWidth) / 2, Height - Thickness, DoorWidth, Thickness }, 255);
		return Image;
	}

	/** Floor area of the walls, in m². */
	double WallArea(const TArray<FWallBox>& Walls) {
		double Area = 0.0;
		for (const FWallBox& Wall : Walls) {
			Area += Wall.Size.X * Wall.Size.Y;
		}
		return Area;
	}

	/** Walls at least MinLength metres long (their longer side). */
	int32 CountLongWalls(const TArray<FWallBox>& Walls, double MinLength) {
		return int32(Algo::CountIf(Walls, [MinLength](const FWallBox& Wall) { return FMath::Max(Wall.Size.X, Wall.Size.Y) >= MinLength; }));
	}

	/** True if a wall's footprint contains Point (metres; Z ignored), taking each wall's yaw into account. */
	bool AnyWallAt(const TArray<FWallBox>& Walls, const FVector2D& Point) {
		return Walls.ContainsByPredicate([&Point](const FWallBox& Wall) {
			double Sin, Cos;
			FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(Wall.Yaw));
			const FVector2D Offset = Point - FVector2D(Wall.BottomCentre.X, Wall.BottomCentre.Y);
			const double AlongX = Offset.X * Cos + Offset.Y * Sin;
			const double AlongY = -Offset.X * Sin + Offset.Y * Cos;
			return FMath::Abs(AlongX) <= Wall.Size.X * 0.5 && FMath::Abs(AlongY) <= Wall.Size.Y * 0.5;
		});
	}

	/**
	 * A room drawn turned by AngleDegrees (a world yaw), centred in a Size x Size picture: a black frame Thickness px thick
	 * around a HalfLength x HalfWidth (half sizes along its own X and Y, in px) rectangle. Pixel centres are placed on
	 * world axes the way the importer reads them (top of the picture +X, right +Y).
	 */
	FGrayImage TurnedRoomImage(int32 Size, double AngleDegrees, double HalfLength, double HalfWidth, double Thickness) {
		FGrayImage Image = WhiteImage(Size, Size);
		double Sin, Cos;
		FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(AngleDegrees));
		for (int32 Y = 0; Y < Size; ++Y) {
			for (int32 X = 0; X < Size; ++X) {
				const double WorldX = Size * 0.5 - (Y + 0.5);
				const double WorldY = (X + 0.5) - Size * 0.5;
				const double Along = FMath::Abs(WorldX * Cos + WorldY * Sin);
				const double Across = FMath::Abs(-WorldX * Sin + WorldY * Cos);
				const bool bInside = Along <= HalfLength && Across <= HalfWidth;
				const bool bInRoom = Along <= HalfLength - Thickness && Across <= HalfWidth - Thickness;
				if (bInside && !bInRoom) {
					Image.Pixels[Y * Size + X] = 0;
				}
			}
		}
		return Image;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportRects, "CrowdCrush.SiteImport.Grid.Rects", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportRects::RunTest(const FString& Parameters) {
	TestEqual(TEXT("Empty grid: no rects"), SiteImport::ExtractRects(FOccupancyGrid()).Num(), 0);
	TestEqual(TEXT("All free: no rects"), SiteImport::ExtractRects(FOccupancyGrid(10, 10)).Num(), 0);

	// A straight wall is one rect
	FOccupancyGrid Straight(12, 6);
	Straight.FillRect({ 1, 2, 8, 2 });
	const TArray<FGridRect> StraightRects = SiteImport::ExtractRects(Straight);
	TestEqual(TEXT("Straight wall: one rect"), StraightRects.Num(), 1);
	TestTrue(TEXT("Straight wall: exactly covered"), CrowdCrushTests::RectsCoverExactly(Straight, StraightRects));

	// A vertical wall too, whichever way it's grown
	FOccupancyGrid Vertical(6, 20);
	Vertical.FillRect({ 2, 1, 2, 18 });
	TestEqual(TEXT("Vertical wall: one rect"), SiteImport::ExtractRects(Vertical).Num(), 1);

	// An L and a T are a couple each
	FOccupancyGrid Shapes(30, 30);
	Shapes.FillRect({ 0, 0, 10, 2 });
	Shapes.FillRect({ 0, 0, 2, 10 });
	Shapes.FillRect({ 15, 15, 12, 2 });
	Shapes.FillRect({ 20, 15, 2, 12 });
	const TArray<FGridRect> ShapeRects = SiteImport::ExtractRects(Shapes);
	TestTrue(TEXT("L and T: at most 4 rects"), ShapeRects.Num() <= 4);
	TestTrue(TEXT("L and T: exactly covered"), CrowdCrushTests::RectsCoverExactly(Shapes, ShapeRects));

	// Noise: whatever the shapes, every solid cell exactly once
	FOccupancyGrid Noise(40, 30);
	FRandomStream Random(1234);
	for (int32 Y = 0; Y < Noise.GetHeight(); ++Y) {
		for (int32 X = 0; X < Noise.GetWidth(); ++X) {
			Noise.SetSolid(X, Y, Random.FRand() < 0.4f);
		}
	}
	const TArray<FGridRect> NoiseRects = SiteImport::ExtractRects(Noise);
	TestTrue(TEXT("Noise: exactly covered"), CrowdCrushTests::RectsCoverExactly(Noise, NoiseRects));

	// A limit stops it early, one past the limit so the caller can tell
	TestTrue(TEXT("Noise makes more than 10 rects"), NoiseRects.Num() > 10);
	TestEqual(TEXT("Stops after MaxRects + 1"), SiteImport::ExtractRects(Noise, 10).Num(), 11);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportGridOps, "CrowdCrush.SiteImport.Grid.MarksGapsDownsample", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportGridOps::RunTest(const FString& Parameters) {
	// Small marks go; long ones (walls, thin dimension lines) stay
	FOccupancyGrid Marks(50, 50);
	Marks.FillRect({ 5, 5, 40, 2 });	// wall
	Marks.FillRect({ 30, 30, 3, 3 });	// a letter
	Marks.FillRect({ 45, 10, 1, 20 });	// a thin line
	Marks.SetSolid(10, 40, true);		// a speck
	TestEqual(TEXT("Two small marks removed"), SiteImport::RemoveSmallMarks(Marks, 5), 2);
	TestEqual(TEXT("Wall and line kept"), Marks.CountSolid(), int64(40 * 2 + 20));
	TestFalse(TEXT("Letter gone"), Marks.IsSolid(31, 31));
	TestEqual(TEXT("MinExtent 1 does nothing"), SiteImport::RemoveSmallMarks(Marks, 1), 0);

	// Closing fills a 2-cell gap, keeps an 8-cell doorway, doesn't thicken walls or shrink one on the edge
	FOccupancyGrid Gaps(60, 30);
	Gaps.FillRect({ 0, 10, 20, 2 });
	Gaps.FillRect({ 22, 10, 20, 2 });	// gap at 20, 21
	Gaps.FillRect({ 50, 10, 10, 2 });	// doorway 42..49
	Gaps.FillRect({ 0, 0, 60, 2 });		// along the top edge
	SiteImport::CloseGaps(Gaps, 1);
	TestTrue(TEXT("Gap filled"), Gaps.IsSolid(20, 10) && Gaps.IsSolid(21, 11));
	TestFalse(TEXT("Doorway open"), Gaps.IsSolid(45, 10) || Gaps.IsSolid(43, 11));
	TestFalse(TEXT("Wall not thicker"), Gaps.IsSolid(5, 9) || Gaps.IsSolid(5, 12));
	TestTrue(TEXT("Edge wall not shrunk"), Gaps.IsSolid(0, 0) && Gaps.IsSolid(59, 1));
	TestTrue(TEXT("Wall ends not grown"), Gaps.IsSolid(41, 10) && !Gaps.IsSolid(42, 10));

	// Partial one-cell layers along a wall's edges go; the wall, a thin line meeting it and a wall's own end stay
	FOccupancyGrid Layers(40, 30);
	Layers.FillRect({ 0, 10, 40, 4 });		// wall, rows 10-13
	Layers.FillRect({ 5, 9, 6, 1 });		// partial layer on top
	Layers.FillRect({ 20, 14, 10, 1 });		// and underneath
	Layers.FillRect({ 15, 0, 1, 9 });		// a thin line ending on top of the wall (rows 0-8, a gap at row 9)
	Layers.FillRect({ 35, 14, 1, 10 });		// a thin line hanging from the wall's underside
	Layers.FillRect({ 0, 20, 8, 3 });		// a separate short wall
	const int64 Before = Layers.CountSolid();
	SiteImport::TrimEdgeLayers(Layers);
	TestFalse(TEXT("Layer on top trimmed"), Layers.IsSolid(7, 9));
	TestFalse(TEXT("Layer underneath trimmed"), Layers.IsSolid(25, 14));
	TestTrue(TEXT("Wall kept"), Layers.IsSolid(0, 10) && Layers.IsSolid(39, 13));
	TestTrue(TEXT("Thin line kept"), Layers.IsSolid(15, 0) && Layers.IsSolid(15, 8));
	TestTrue(TEXT("Hanging line kept where it meets the wall"), Layers.IsSolid(35, 14) && Layers.IsSolid(35, 23));
	TestTrue(TEXT("Short wall kept"), Layers.IsSolid(0, 20) && Layers.IsSolid(7, 22));
	TestEqual(TEXT("Only the two layers"), Before - Layers.CountSolid(), int64(6 + 10));

	// Downsampling keeps a single cell (thin walls aren't lost), with partial blocks at the end
	FOccupancyGrid Fine(10, 10);
	Fine.SetSolid(9, 9, true);
	const FOccupancyGrid Coarse = SiteImport::Downsample(Fine, 4);
	TestEqual(TEXT("Coarse width"), Coarse.GetWidth(), 3);
	TestEqual(TEXT("Coarse height"), Coarse.GetHeight(), 3);
	TestTrue(TEXT("The cell survives"), Coarse.IsSolid(2, 2));
	TestEqual(TEXT("Only that one"), Coarse.CountSolid(), int64(1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportFloorplan, "CrowdCrush.SiteImport.Floorplan.BuildWalls", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportFloorplan::RunTest(const FString& Parameters) {
	using CrowdCrushTests::AnyWallAt;
	// 400 x 200 px at 5 cm: a 20 m (Y) x 10 m (X) room, 40 cm walls, a 2 m doorway at the bottom
	FGrayImage Image = CrowdCrushTests::RoomImage(400, 200, 8, 40);
	CrowdCrushTests::PaintRect(Image, { 40, 40, 20, 20 }, 0);	// a 1 m pillar near the top-left corner
	CrowdCrushTests::PaintRect(Image, { 100, 100, 5, 5 }, 40);	// a 25 cm letter, dark grey

	FFloorplanSettings Settings;
	Settings.MetresPerPixel = 0.05;
	const FFloorplanResult Result = SiteImport::BuildWallsFromImage(Image, Settings);
	TestTrue(TEXT("Automatic threshold between the letter and the paper"), Result.Threshold >= 40 && Result.Threshold < 255);
	TestEqual(TEXT("The letter is ignored"), Result.MarksRemoved, 1);
	TestTrue(TEXT("Plan size"), Result.PlanSizeMetres.Equals(FVector2D(10.0, 20.0), 1e-6));
	TestEqual(TEXT("Grid at 10 cm"), Result.CellSize, 0.1, 1e-9);
	TestTrue(TEXT("A few walls, not one per cell"), Result.Walls.Num() >= 5 && Result.Walls.Num() <= 8);

	// Frame (minus doorway) plus pillar, in m²
	const double ExpectedArea = ((400.0 * 200.0 - 384.0 * 184.0) - 40.0 * 8.0 + 20.0 * 20.0) * 0.05 * 0.05;
	TestEqual(TEXT("Walls cover the drawn walls"), CrowdCrushTests::WallArea(Result.Walls), ExpectedArea, 0.01);
	TestFalse(TEXT("Walls stand on the ground, 3 m tall"), Result.Walls.ContainsByPredicate([](const FWallBox& Wall) {
		return Wall.BottomCentre.Z != 0.0 || !FMath::IsNearlyEqual(Wall.Size.Z, 3.0);
	}));

	// Orientation: the top of the picture is +X, its right +Y, centred on the origin
	TestTrue(TEXT("Top wall at +X"), AnyWallAt(Result.Walls, FVector2D(4.8, 0.0)));
	TestFalse(TEXT("Doorway open at -X"), AnyWallAt(Result.Walls, FVector2D(-4.8, 0.0)));
	TestTrue(TEXT("Wall beside the doorway"), AnyWallAt(Result.Walls, FVector2D(-4.8, 1.5)));
	TestTrue(TEXT("Pillar top-left: +X, -Y"), AnyWallAt(Result.Walls, FVector2D(2.5, -7.5)));
	TestFalse(TEXT("Not mirrored"), AnyWallAt(Result.Walls, FVector2D(2.5, 7.5)));
	TestFalse(TEXT("Middle of the room is free"), AnyWallAt(Result.Walls, FVector2D(0.0, 0.0)));

	// The same drawn light on dark, with Invert
	FGrayImage Negative = Image;
	for (uint8& Pixel : Negative.Pixels) Pixel = 255 - Pixel;
	FFloorplanSettings Inverted = Settings;
	Inverted.bInvert = true;
	Inverted.Threshold = 128;
	TestEqual(TEXT("Inverted: same walls"), CrowdCrushTests::WallArea(SiteImport::BuildWallsFromImage(Negative, Inverted).Walls), ExpectedArea, 0.01);

	// A coarser grid: the room still has its doorway
	FFloorplanSettings Coarse = Settings;
	Coarse.CellSize = 0.4;
	const FFloorplanResult CoarseResult = SiteImport::BuildWallsFromImage(Image, Coarse);
	TestEqual(TEXT("Coarse grid cell"), CoarseResult.CellSize, 0.4, 1e-9);
	TestFalse(TEXT("Coarse: doorway still open"), AnyWallAt(CoarseResult.Walls, FVector2D(-4.8, 0.0)));

	TestEqual(TEXT("Blank paper: no walls"), SiteImport::BuildWallsFromImage(CrowdCrushTests::WhiteImage(50, 50), Settings).Walls.Num(), 0);
	TestEqual(TEXT("No image: no walls"), SiteImport::BuildWallsFromImage(FGrayImage(), Settings).Walls.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDecode, "CrowdCrush.SiteImport.Floorplan.Decode", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDecode::RunTest(const FString& Parameters) {
	TestTrue(TEXT("PNG is an image"), SiteImport::IsFloorplanImageFile(TEXT("C:/Plans/Punggol.PNG")));
	TestTrue(TEXT("JPEG is an image"), SiteImport::IsFloorplanImageFile(TEXT("plan.jpeg")));
	TestFalse(TEXT("PDF isn't"), SiteImport::IsFloorplanImageFile(TEXT("plan.pdf")));
	FString CheckError;
	TestTrue(TEXT("PNG passes the check"), SiteImport::CheckFloorplanFile(TEXT("plan.png"), CheckError));
	TestFalse(TEXT("PDF: told to export"), SiteImport::CheckFloorplanFile(TEXT("plan.pdf"), CheckError) || !CheckError.Contains(TEXT("PNG")));
	CheckError.Reset();
	TestFalse(TEXT("DWG: told to convert to DXF"), SiteImport::CheckFloorplanFile(TEXT("plan.dwg"), CheckError) || !CheckError.Contains(TEXT("DXF")));
	TestTrue(TEXT("DXF passes the check"), SiteImport::CheckFloorplanFile(TEXT("plan.DXF"), CheckError));
	FGrayImage NotLoaded;
	TestFalse(TEXT("LoadGrayImage checks first"), SiteImport::LoadGrayImage(TEXT("C:/does/not/exist.pdf"), NotLoaded, CheckError) || !CheckError.Contains(TEXT("PDF")));
	TestFalse(TEXT("A DXF isn't a picture"), SiteImport::LoadGrayImage(TEXT("C:/does/not/exist.dxf"), NotLoaded, CheckError));

	// 8 x 4 colour picture: left half black, right half white, one transparent pixel (paper)
	FImage Source(8, 4, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	TArrayView64<FColor> Colors = Source.AsBGRA8();
	for (int32 Y = 0; Y < 4; ++Y) {
		for (int32 X = 0; X < 8; ++X) {
			Colors[Y * 8 + X] = X < 4 ? FColor(0, 0, 0, 255) : FColor(255, 255, 255, 255);
		}
	}
	Colors[1 * 8 + 1] = FColor(0, 0, 0, 0);
	IImageWrapperModule& ImageWrapper = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	TArray64<uint8> Png;
	if (!TestTrue(TEXT("Test PNG encoded"), ImageWrapper.CompressImage(Png, EImageFormat::PNG, Source))) return false;

	FGrayImage Decoded;
	FString Error;
	if (!TestTrue(TEXT("PNG decodes"), SiteImport::DecodeGrayImage(Png, Decoded, Error))) return false;
	TestEqual(TEXT("Width"), Decoded.Width, 8);
	TestEqual(TEXT("Height"), Decoded.Height, 4);
	TestEqual(TEXT("Black stays black"), int32(Decoded.Get(0, 0)), 0);
	TestEqual(TEXT("White stays white"), int32(Decoded.Get(7, 3)), 255);
	TestEqual(TEXT("Transparent is paper"), int32(Decoded.Get(1, 1)), 255);
	const int32 Threshold = SiteImport::FindThreshold(Decoded);
	TestTrue(TEXT("Black-and-white threshold in the middle"), Threshold > 64 && Threshold < 192);

	TArray64<uint8> Garbage;
	Garbage.Init(0x5A, 64);
	TestFalse(TEXT("Garbage doesn't decode"), SiteImport::DecodeGrayImage(Garbage, Decoded, Error));
	TestFalse(TEXT("With a reason"), Error.IsEmpty());
	TestFalse(TEXT("Empty doesn't decode"), SiteImport::DecodeGrayImage(TArray64<uint8>(), Decoded, Error));
	TestTrue(TEXT("Failed decode leaves no image"), Decoded.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportGenerate, "CrowdCrush.SiteImport.GenerateAndUndo", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportGenerate::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)
		|| !TestNotNull(TEXT("Site import exists"), Importer)) return false;
	const int32 Wall = Layout->GetWallType();
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);


	// Height of the first generated wall, or -1 if there's none
	auto GeneratedHeight = [Importer]() {
		const TArray<AActor*> Generated = Importer->GetGeneratedActors();
		return Generated.IsEmpty() ? -1.0 : ULayoutEditorSystem::GetBlockSize(*CastChecked<AStaticMeshActor>(Generated[0])).Z;
	};

	FString Message;
	FFloorplanSettings Settings = Importer->GetSettings();
	TestFalse(TEXT("Nothing to generate from"), Importer->Generate(Message));
	TestEqual(TEXT("Nothing placed"), Layout->GetPlacedObjectCount(), 0);

	// 10 x 5 m room at 5 cm per pixel
	Importer->SetFloorplan(CrowdCrushTests::RoomImage(200, 100, 8, 40), TEXT("Room.png"));
	TestTrue(TEXT("Has a floorplan"), Importer->HasFloorplan());
	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	const TArray<AActor*> First = Importer->GetGeneratedActors();
	const int32 NumWalls = First.Num();
	if (!TestTrue(TEXT("Some walls"), NumWalls > 0)) return false;
	TestEqual(TEXT("Every generated wall is in the layout"), Layout->GetPlacedObjectCount(), NumWalls);
	TestEqual(TEXT("Count matches the list"), Importer->GetGeneratedCount(), NumWalls);
	double Area = 0.0;
	bool bAllWalls = true;
	for (AActor* Actor : First) {
		bAllWalls &= Layout->GetObjects()[Layout->FindObject(Actor)].TypeIndex == Wall;
		const FVector Size = ULayoutEditorSystem::GetBlockSize(*CastChecked<AStaticMeshActor>(Actor));
		Area += Size.X * Size.Y;
		bAllWalls &= FMath::IsNearlyEqual(Size.Z, 3.0, 1e-3);
	}
	TestTrue(TEXT("Placed as 3 m Walls"), bAllWalls);
	const double ExpectedArea = ((200.0 * 100.0 - 184.0 * 84.0) - 40.0 * 8.0) * 0.05 * 0.05;
	TestEqual(TEXT("Placed walls have the plan's sizes"), Area, ExpectedArea, 0.01);
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestEqual(TEXT("Generating is one undo step"), UndoRedoSystem->GetUndoStepCount(), 1);

	// Generating again replaces them, in one step
	Settings.WallHeight = 2.0;
	Importer->SetSettings(Settings);
	TestTrue(TEXT("Generates again"), Importer->Generate(Message));
	TestEqual(TEXT("Replaced, not added"), Layout->GetPlacedObjectCount(), NumWalls);
	TestEqual(TEXT("Same number of walls"), Importer->GetGeneratedCount(), NumWalls);
	TestEqual(TEXT("New height"), GeneratedHeight(), 2.0, 1e-3);
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestEqual(TEXT("Replacing is one step"), UndoRedoSystem->GetUndoStepCount(), 2);

	// One Ctrl+Z brings the first walls back, still known as generated (new actors, flagged from their undo photo); redo the second again
	TestTrue(TEXT("Undo replace"), UndoRedoSystem->Undo().bApplied);
	TestEqual(TEXT("Old walls back, new ones gone"), Layout->GetPlacedObjectCount(), NumWalls);
	TestEqual(TEXT("Restored walls are tracked"), Importer->GetGeneratedCount(), NumWalls);
	TestEqual(TEXT("They're the 3 m ones"), GeneratedHeight(), 3.0, 1e-3);
	TestTrue(TEXT("Redo replace"), UndoRedoSystem->Redo().bApplied);
	TestEqual(TEXT("Redone walls are tracked"), Importer->GetGeneratedCount(), NumWalls);
	TestEqual(TEXT("They're the 2 m ones"), GeneratedHeight(), 2.0, 1e-3);

	// Generate after undo and redo still replaces: one set, never two on top of each other
	TestTrue(TEXT("Undo"), UndoRedoSystem->Undo().bApplied);
	TestTrue(TEXT("Redo"), UndoRedoSystem->Redo().bApplied);
	Settings.WallHeight = 4.0;
	Importer->SetSettings(Settings);
	TestTrue(TEXT("Generates after undo/redo"), Importer->Generate(Message));
	TestEqual(TEXT("Still one set"), Layout->GetPlacedObjectCount(), NumWalls);
	TestEqual(TEXT("The new one"), GeneratedHeight(), 4.0, 1e-3);

	// Clear is one step, and undoing it brings tracked walls back
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	const int32 StepsBeforeClear = UndoRedoSystem->GetUndoStepCount();
	TestEqual(TEXT("Clear removes them all"), Importer->ClearGenerated(), NumWalls);
	TestEqual(TEXT("None left"), Layout->GetPlacedObjectCount(), 0);
	CrowdCrushTests::SettleUndo(*UndoRedoSystem);
	TestEqual(TEXT("Clear is one step"), UndoRedoSystem->GetUndoStepCount(), StepsBeforeClear + 1);
	TestTrue(TEXT("Undo clear"), UndoRedoSystem->Undo().bApplied);
	TestEqual(TEXT("Cleared walls back and tracked"), Importer->GetGeneratedCount(), NumWalls);

	// Clearing the undo history (removing a model, loading a layout) keeps them tracked: the next Generate still replaces them
	UndoRedoSystem->ClearHistory();
	TestEqual(TEXT("Still tracked after ClearHistory"), Importer->GetGeneratedCount(), NumWalls);
	TestTrue(TEXT("Generates after ClearHistory"), Importer->Generate(Message));
	TestEqual(TEXT("After ClearHistory: still one set"), Layout->GetPlacedObjectCount(), NumWalls);

	// A hand-placed wall isn't generated: Generate leaves it alone
	AActor* HandPlaced = Layout->SpawnObject(Wall, FVector::ZeroVector);
	UndoRedoSystem->RecordPlaced(HandPlaced);
	TestTrue(TEXT("Generates with a hand-placed wall"), Importer->Generate(Message));
	TestEqual(TEXT("Hand-placed wall kept"), Layout->GetPlacedObjectCount(), NumWalls + 1);
	TestTrue(TEXT("It's the same actor"), IsValid(HandPlaced) && Layout->FindObject(HandPlaced) != INDEX_NONE);

	// A plan kilometres wide (wrong scale) is refused before anything changes
	Settings.MetresPerPixel = 25.0;	// 200 px = 5 km
	Importer->SetSettings(Settings);
	TestFalse(TEXT("Huge plan refused"), Importer->Generate(Message));
	TestTrue(TEXT("Says to check the scale"), Message.Contains(TEXT("scale")));
	TestEqual(TEXT("Huge plan: nothing changed"), Layout->GetPlacedObjectCount(), NumWalls + 1);

	// A setting that would make tens of thousands of walls is refused, placing and removing nothing
	FGrayImage Checkerboard = CrowdCrushTests::WhiteImage(300, 300);
	for (int32 Y = 0; Y < 300; ++Y) {
		for (int32 X = (Y % 2); X < 300; X += 2) Checkerboard.Pixels[Y * 300 + X] = 0;
	}
	Importer->SetFloorplan(MoveTemp(Checkerboard), TEXT("Noise.png"));
	Settings.MetresPerPixel = 0.1;
	Settings.MinMarkSize = 0.0;
	Settings.MaxGapWidth = 0.0;
	Importer->SetSettings(Settings);
	TestFalse(TEXT("Too many walls refused"), Importer->Generate(Message));
	TestEqual(TEXT("Too many: nothing changed"), Layout->GetPlacedObjectCount(), NumWalls + 1);
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportWallAngle, "CrowdCrush.SiteImport.Floorplan.WallAngle", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportWallAngle::RunTest(const FString& Parameters) {
	using CrowdCrushTests::AnyWallAt;
	// A 15 x 22 m room (half sizes 150 and 220 px at 5 cm), 50 cm walls, drawn turned by 12 degrees
	constexpr double Angle = 12.0;
	const FGrayImage Turned = CrowdCrushTests::TurnedRoomImage(600, Angle, 150.0, 220.0, 10.0);
	const double Found = SiteImport::FindWallAngle(Turned, 128, false);
	TestEqual(TEXT("Finds the room's angle"), Found, Angle, 0.3);
	TestEqual(TEXT("Same the other way round"), SiteImport::FindWallAngle(CrowdCrushTests::TurnedRoomImage(600, -20.0, 150.0, 220.0, 10.0), 128, false), -20.0, 0.3);
	TestEqual(TEXT("A straight room: 0"), SiteImport::FindWallAngle(CrowdCrushTests::RoomImage(400, 200, 8, 40), 128, false), 0.0, 1e-9);
	TestEqual(TEXT("Blank paper: 0"), SiteImport::FindWallAngle(CrowdCrushTests::WhiteImage(100, 100), 128, false), 0.0, 1e-9);

	// Built straight, the turned walls are staircases of many small walls; built at the angle, one long wall per side (and a few
	// small pieces at the corners, where the turned edges meet)
	FFloorplanSettings Settings;
	Settings.MetresPerPixel = 0.05;
	const FFloorplanResult Staircase = SiteImport::BuildWallsFromImage(Turned, Settings);
	Settings.WallAngle = Angle;
	const FFloorplanResult Straightened = SiteImport::BuildWallsFromImage(Turned, Settings);
	TestTrue(TEXT("Straight build: a staircase"), Staircase.Walls.Num() > 40);
	TestTrue(TEXT("At the angle: a few walls"), Straightened.Walls.Num() <= 12);
	TestTrue(TEXT("One straight wall the length of each side"), CrowdCrushTests::CountLongWalls(Straightened.Walls, 14.0) == 4);
	TestFalse(TEXT("They're turned by the angle"), Straightened.Walls.ContainsByPredicate([](const FWallBox& Wall) { return !FMath::IsNearlyEqual(Wall.Yaw, Angle); }));
	const double DrawnArea = (300.0 * 440.0 - 280.0 * 420.0) * 0.05 * 0.05;
	// Grown by half a cell before turning (so thin lines survive), the walls come out about a cell thicker than drawn
	const double Area = CrowdCrushTests::WallArea(Straightened.Walls);
	TestTrue(TEXT("They cover the drawn walls, a little thicker"), Area >= DrawnArea * 0.95 && Area <= DrawnArea * 1.35);

	// Where the walls are: the middle of the room's +X side, 7.25 m out along its own X, and the free middle
	double Sin, Cos;
	FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(Angle));
	TestTrue(TEXT("Wall on the room's turned side"), AnyWallAt(Straightened.Walls, FVector2D(7.25 * Cos, 7.25 * Sin)));
	TestFalse(TEXT("Middle free"), AnyWallAt(Straightened.Walls, FVector2D(0.0, 0.0)));
	TestFalse(TEXT("Outside free"), AnyWallAt(Straightened.Walls, FVector2D(9.0 * Cos, 9.0 * Sin)));

	// A plan drawn in thin lines (1 and 2 px, under half the 10 cm cell) still gives its walls at an angle: one long wall per side,
	// and a few small pieces where they meet
	for (const double LineWidth : { 1.0, 2.0 }) {
		const FGrayImage Lines = CrowdCrushTests::TurnedRoomImage(600, Angle, 150.0, 220.0, LineWidth);
		const FFloorplanResult Thin = SiteImport::BuildWallsFromImage(Lines, Settings);
		const FString Width = FString::Printf(TEXT("%.0f px lines: "), LineWidth);
		TestTrue(Width + TEXT("a few walls"), Thin.Walls.Num() >= 4 && Thin.Walls.Num() <= 16);
		TestEqual(Width + TEXT("one straight wall along each side"), CrowdCrushTests::CountLongWalls(Thin.Walls, 14.0), 4);
		const double Edge = (150.0 - LineWidth * 0.5) * 0.05;	// the middle of the +X side, along the room's own X
		const double Side = (220.0 - LineWidth * 0.5) * 0.05;	// and of the +Y side, along its own Y
		TestTrue(Width + TEXT("wall on the +X side"), AnyWallAt(Thin.Walls, FVector2D(Edge * Cos, Edge * Sin)));
		TestTrue(Width + TEXT("wall on the +Y side"), AnyWallAt(Thin.Walls, FVector2D(-Side * Sin, Side * Cos)));
		TestFalse(Width + TEXT("middle free"), AnyWallAt(Thin.Walls, FVector2D(0.0, 0.0)));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportShrinkPng, "CrowdCrush.SiteImport.Floorplan.ShrinkAndPng", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportShrinkPng::RunTest(const FString& Parameters) {
	// 10 x 4, left half black: shrunk to at most 4 wide is 4 x 2 (blocks of 3, the last one partial), averaged
	FGrayImage Image = CrowdCrushTests::WhiteImage(10, 4);
	CrowdCrushTests::PaintRect(Image, { 0, 0, 5, 4 }, 0);
	const FGrayImage Small = SiteImport::ShrinkImage(Image, 4);
	TestEqual(TEXT("Shrunk width"), Small.Width, 4);
	TestEqual(TEXT("Shrunk height"), Small.Height, 2);
	TestEqual(TEXT("Black block"), int32(Small.Get(0, 0)), 0);
	TestEqual(TEXT("Mixed block averaged"), int32(Small.Get(1, 0)), 85);	// 2 black, 1 white column
	TestEqual(TEXT("White block"), int32(Small.Get(2, 1)), 255);
	TestEqual(TEXT("Small enough: unchanged"), SiteImport::ShrinkImage(Image, 10).Pixels, Image.Pixels);

	// Written as a PNG and read back: the same picture
	CrowdCrushTests::FTempLayoutFiles Temp;
	const FString Path = Temp.Directory / TEXT("Picture/Plan.png");
	FString Error;
	if (!TestTrue(TEXT("PNG written"), SiteImport::SaveGrayImageAsPng(Image, Path, Error))) return false;
	FGrayImage ReadBack;
	TestTrue(TEXT("PNG read back"), SiteImport::LoadGrayImage(Path, ReadBack, Error));
	TestEqual(TEXT("Same size"), FIntPoint(ReadBack.Width, ReadBack.Height), FIntPoint(10, 4));
	TestEqual(TEXT("Same pixels"), ReadBack.Pixels, Image.Pixels);
	TestFalse(TEXT("No picture: nothing written"), SiteImport::SaveGrayImageAsPng(FGrayImage(), Path, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportUnderlay, "CrowdCrush.SiteImport.UnderlayAndScale", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportUnderlay::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;
	TestNull(TEXT("No picture: nothing on the floor"), Importer->GetUnderlay());

	// 200 x 100 px at 5 cm: a 10 x 5 m picture on the floor (X along its height)
	FFloorplanSettings Scaled;
	Scaled.MetresPerPixel = 0.05;
	Importer->SetSettings(Scaled);
	Importer->SetFloorplan(CrowdCrushTests::RoomImage(200, 100, 8, 40), TEXT("Room.png"));
	AFloorplanUnderlay* Underlay = Importer->GetUnderlay();
	if (!TestNotNull(TEXT("Picture on the floor"), Underlay)) return false;
	TestTrue(TEXT("Its size"), Underlay->GetPlanSize().Equals(FVector2D(5.0, 10.0), 1e-9));
	UTexture2D* Texture = Underlay->GetTexture();
	if (!TestNotNull(TEXT("Has its texture"), Texture)) return false;
	TestEqual(TEXT("Texture is the picture's size"), FIntPoint(Texture->GetSizeX(), Texture->GetSizeY()), FIntPoint(200, 100));
	TestFalse(TEXT("Doesn't collide (clicks, navmesh)"), Underlay->GetActorEnableCollision());
	TestTrue(TEXT("Not a layout object"), TestWorld.World->GetSubsystem<ULayoutEditorSystem>()->FindObject(Underlay) == INDEX_NONE);

	Importer->SetPictureOpacity(0.3f);
	TestEqual(TEXT("Opacity passed on"), Underlay->GetOpacity(), 0.3f);
	Importer->SetShowPicture(false);
	TestTrue(TEXT("Hidden"), Underlay->IsHidden());
	Importer->SetShowPicture(true);
	TestFalse(TEXT("Shown again"), Underlay->IsHidden());

	// Measuring: 5 m on the floor is 100 px at 5 cm; calling those 100 px 20 m makes it 20 cm per pixel
	TestEqual(TEXT("Pixels between two points"), Importer->GetPixelsBetween(FVector(0, 0, 0), FVector(300, 400, 50)), 100.0, 1e-9);
	TestTrue(TEXT("Scale from a measurement"), Importer->SetScaleFromMeasurement(100.0, 20.0));
	TestEqual(TEXT("New scale"), Importer->GetSettings().MetresPerPixel, 0.2, 1e-12);
	TestTrue(TEXT("The picture follows"), Underlay->GetPlanSize().Equals(FVector2D(20.0, 40.0), 1e-9));
	TestFalse(TEXT("Nothing measured: refused"), Importer->SetScaleFromMeasurement(0.0, 20.0));
	TestFalse(TEXT("Out of range: refused"), Importer->SetScaleFromMeasurement(1.0, 1000.0));
	TestEqual(TEXT("Refused: scale kept"), Importer->GetSettings().MetresPerPixel, 0.2, 1e-12);

	Importer->ClearFloorplan();
	TestFalse(TEXT("Picture forgotten"), Importer->HasFloorplan());
	TestNull(TEXT("Nothing on the floor"), Importer->GetUnderlay());
	TestFalse(TEXT("The actor is gone"), IsValid(Underlay));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportSaveLoad, "CrowdCrush.SiteImport.SaveAndLoadWithLayout", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportSaveLoad::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTempLayoutFiles Files;
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Site import exists"), Importer)) return false;

	// A picture made in memory (no file to copy), walls from it, and one wall placed by hand
	FFloorplanSettings Settings;
	Settings.MetresPerPixel = 0.05;
	Settings.WallHeight = 2.5;
	Settings.MinMarkSize = 0.7;
	Importer->SetSettings(Settings);
	Importer->SetPictureOpacity(0.3f);
	Importer->SetFloorplan(CrowdCrushTests::RoomImage(200, 100, 8, 40), TEXT("Room.png"));
	FString Message;
	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	const int32 NumWalls = Importer->GetGeneratedCount();
	Layout->SpawnObject(Layout->GetWallType(), FVector(0, 0, 0));

	const FString Name = Files.Reserve(TEXT("FloorplanTest"));
	TestTrue(TEXT("Saved"), FLayoutSaveLoad::Save(*Layout, Name, Message));
	TestTrue(TEXT("Says the picture is saved"), Message.Contains(TEXT("floorplan picture")));
	const FString ReferenceDir = FLayoutSaveLoad::GetReferenceDirectoryForFile(FLayoutSaveLoad::GetLayoutFilePath(Name));
	TestTrue(TEXT("Picture written next to the layout"), FPaths::FileExists(ReferenceDir / TEXT("Floorplan.png")));
	FString Json;
	FFileHelper::LoadFileToString(Json, *FLayoutSaveLoad::GetLayoutFilePath(Name));
	FLayoutSaveFile SavedFile;
	if (!TestTrue(TEXT("File reads back"), FJsonObjectConverter::JsonObjectStringToUStruct(Json, &SavedFile))) return false;
	TestEqual(TEXT("Picture in the file"), SavedFile.Floorplan.File, FString(TEXT("Floorplan.png")));
	TestEqual(TEXT("Settings in the file"), SavedFile.Floorplan.Settings.WallHeight, 2.5);
	TestEqual(TEXT("Generated walls marked"), int32(Algo::CountIf(SavedFile.Objects, [](const FLayoutSaveObject& Object) { return Object.bFromFloorplan; })), NumWalls);

	// Changed or gone before loading: loading brings it all back
	Importer->ClearFloorplan();
	Importer->SetSettings(FFloorplanSettings());
	Importer->SetPictureOpacity(1.f);
	TestTrue(TEXT("Loaded"), FLayoutSaveLoad::Load(*Layout, Name, Message));
	TestTrue(TEXT("Picture back"), Importer->HasFloorplan());
	TestEqual(TEXT("Its size"), Importer->GetFloorplanSize(), FIntPoint(200, 100));
	TestNotNull(TEXT("On the floor"), Importer->GetUnderlay());
	TestEqual(TEXT("Scale back"), Importer->GetSettings().MetresPerPixel, 0.05, 1e-12);
	TestEqual(TEXT("Wall height back"), Importer->GetSettings().WallHeight, 2.5, 1e-12);
	TestEqual(TEXT("Ignore marks back"), Importer->GetSettings().MinMarkSize, 0.7, 1e-12);
	TestEqual(TEXT("Opacity back"), Importer->GetPictureOpacity(), 0.3f);
	TestEqual(TEXT("Loaded generated walls still count as generated"), Importer->GetGeneratedCount(), NumWalls);
	TestTrue(TEXT("Generates after loading"), Importer->Generate(Message));
	TestEqual(TEXT("Replaced, the hand-placed wall kept"), Layout->GetPlacedObjectCount(), NumWalls + 1);

	// Loaded from its own copy and saved again: kept as it is. Saved under another name: copied there
	TestTrue(TEXT("Saved again"), FLayoutSaveLoad::Save(*Layout, Name, Message));
	TestTrue(TEXT("Still there"), FPaths::FileExists(ReferenceDir / TEXT("Floorplan.png")));
	const FString OtherName = Files.Reserve(TEXT("FloorplanCopy"));
	TestTrue(TEXT("Saved as another layout"), FLayoutSaveLoad::Save(*Layout, OtherName, Message));
	const FString OtherReferenceDir = FLayoutSaveLoad::GetReferenceDirectoryForFile(FLayoutSaveLoad::GetLayoutFilePath(OtherName));
	TestTrue(TEXT("Copied to the other layout"), FPaths::FileExists(OtherReferenceDir / TEXT("Floorplan.png")));

	// Without a picture: the layout saves none and its reference folder goes; loading it takes the picture away
	Importer->ClearFloorplan();
	TestTrue(TEXT("Saved without a picture"), FLayoutSaveLoad::Save(*Layout, OtherName, Message));
	TestFalse(TEXT("Reference folder removed"), FPaths::DirectoryExists(OtherReferenceDir));
	TestTrue(TEXT("Loaded the one with a picture"), FLayoutSaveLoad::Load(*Layout, Name, Message));
	TestTrue(TEXT("Picture shown"), Importer->HasFloorplan());
	TestTrue(TEXT("Loaded the one without"), FLayoutSaveLoad::Load(*Layout, OtherName, Message));
	TestFalse(TEXT("Picture taken away"), Importer->HasFloorplan());

	// A picture missing from the folder: the layout still loads, and says so
	IFileManager::Get().Delete(*(ReferenceDir / TEXT("Floorplan.png")));
	TestTrue(TEXT("Loads without its picture"), FLayoutSaveLoad::Load(*Layout, Name, Message));
	TestTrue(TEXT("Says it's missing"), Message.Contains(TEXT("missing")));
	TestFalse(TEXT("No picture"), Importer->HasFloorplan());

	// A picture that's there but can't be read: the layout loads without it, and saving again keeps the file
	const FString BrokenPicture = ReferenceDir / TEXT("Floorplan.png");
	FFileHelper::SaveStringToFile(TEXT("not a picture"), *BrokenPicture);
	TestTrue(TEXT("Loads with a broken picture"), FLayoutSaveLoad::Load(*Layout, Name, Message));
	TestTrue(TEXT("Says it couldn't be read"), Message.Contains(TEXT("couldn't be read")));
	TestFalse(TEXT("Nothing shown"), Importer->HasFloorplan());
	TestTrue(TEXT("Saved again"), FLayoutSaveLoad::Save(*Layout, Name, Message));
	TestTrue(TEXT("The broken picture is kept"), FPaths::FileExists(BrokenPicture));
	FFileHelper::LoadFileToString(Json, *FLayoutSaveLoad::GetLayoutFilePath(Name));
	FJsonObjectConverter::JsonObjectStringToUStruct(Json, &SavedFile);
	TestEqual(TEXT("And still named in the file"), SavedFile.Floorplan.File, FString(TEXT("Floorplan.png")));
	// Remove forgets it: the next save drops it
	Importer->ClearFloorplan();
	TestTrue(TEXT("Saved after Remove"), FLayoutSaveLoad::Save(*Layout, Name, Message));
	TestFalse(TEXT("Picture gone"), FPaths::FileExists(BrokenPicture));
	return true;
}

// Generated walls are flagged on the actor (FLayoutObjectState::FromFloorplanTag): replay seeks and replay files, which
// re-make objects as new actors, keep them generated; a paste is hand-placed
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportReplay, "CrowdCrush.SiteImport.ReplayKeepsGenerated", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportReplay::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	ULayoutClipboard* Clipboard = TestWorld.World->GetSubsystem<ULayoutClipboard>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Site import exists"), Importer)
		|| !TestNotNull(TEXT("Clipboard exists"), Clipboard)) return false;

	// Generated a second into the recording
	FLayoutReplayTrack Track(*TestWorld.World);
	Track.Reset(0.0);
	Track.Record(0.25, 0.f, true);	// Objects in the first sample count as there from the start
	FString Message;
	Importer->SetFloorplan(CrowdCrushTests::RoomImage(200, 100, 8, 40), TEXT("Room.png"));
	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	const int32 NumWalls = Importer->GetGeneratedCount();
	if (!TestTrue(TEXT("Some walls"), NumWalls > 0)) return false;
	Track.Record(1.0, 0.f, true);

	// Back before it, then to the end (Live): the walls come back as new actors, still generated
	Track.Seek(0.5);
	TestEqual(TEXT("Not there before Generate"), Layout->GetPlacedObjectCount(), 0);
	Track.Seek(1.0);
	TestEqual(TEXT("Made again"), Layout->GetPlacedObjectCount(), NumWalls);
	TestEqual(TEXT("Still generated after the seek"), Importer->GetGeneratedCount(), NumWalls);
	TestTrue(TEXT("Generate again replaces them, not stacks"), Importer->Generate(Message));
	TestEqual(TEXT("One set"), Layout->GetPlacedObjectCount(), NumWalls);

	// A copy pasted is hand-placed: Generate and Clear leave it
	const TArray<AActor*> Generated = Importer->GetGeneratedActors();
	TestEqual(TEXT("Copies one"), Clipboard->Copy({ Generated[0] }), 1);
	const TArray<AActor*> Pasted = Clipboard->Paste();
	if (!TestEqual(TEXT("Pastes one"), Pasted.Num(), 1)) return false;
	TestFalse(TEXT("The paste isn't generated"), FLayoutObjectState::IsFromFloorplan(*Pasted[0]));
	TestEqual(TEXT("Clear removes the generated ones"), Importer->ClearGenerated(), NumWalls);
	TestEqual(TEXT("The paste stays"), Layout->GetPlacedObjectCount(), 1);

	// Replay files keep the flag from format 5; older ones read hand-placed
	FLayoutObjectState Photo;
	Photo.Refresh(*Pasted[0]);
	TestFalse(TEXT("Photo of a hand-placed wall"), Photo.bFromFloorplan);
	FLayoutObjectState::SetFromFloorplan(*Pasted[0], true);
	TestTrue(TEXT("The flag shows as a change"), Photo.Refresh(*Pasted[0]));
	auto RoundTrip = [&Photo](int32 FileVersion) {
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		FLayoutObjectState Saved = Photo;
		Saved.Serialize(Writer, FileVersion);
		FMemoryReader Reader(Bytes);
		FLayoutObjectState Read;
		Read.Serialize(Reader, FileVersion);
		return Read;
	};
	TestTrue(TEXT("Replay file keeps it"), RoundTrip(FLayoutReplayTrack::Version).bFromFloorplan);
	TestFalse(TEXT("Format 5 file: hand-placed"), RoundTrip(5).bFromFloorplan);
	Photo.bFromFloorplan = false;
	Photo.ApplyTo(*Pasted[0]);
	TestFalse(TEXT("Putting a photo back clears it"), FLayoutObjectState::IsFromFloorplan(*Pasted[0]));
	return true;
}

// DXF drawings (SiteImport DxfSource.h): CAD floorplans to walls

namespace CrowdCrushTests {
	/** A DXF file's text: a header with the units ($INSUNITS; negative: no header), then the blocks and entities given as group lines */
	FString DxfDocument(const FString& Entities, int32 Units = 4, const FString& Blocks = FString()) {
		FString Text;
		if (Units >= 0) {
			Text += FString::Printf(TEXT("  0\r\nSECTION\r\n  2\r\nHEADER\r\n  9\r\n$INSUNITS\r\n 70\r\n%d\r\n  0\r\nENDSEC\r\n"), Units);
		}
		if (!Blocks.IsEmpty()) {
			Text += TEXT("0\nSECTION\n2\nBLOCKS\n") + Blocks + TEXT("0\nENDSEC\n");
		}
		return Text + TEXT("0\nSECTION\n2\nENTITIES\n") + Entities + TEXT("0\nENDSEC\n0\nEOF\n");
	}

	FString DxfLine(const TCHAR* Layer, double X0, double Y0, double X1, double Y1) {
		return FString::Printf(TEXT("0\nLINE\n8\n%s\n10\n%.6f\n20\n%.6f\n11\n%.6f\n21\n%.6f\n"), Layer, X0, Y0, X1, Y1);
	}

	/** An LWPOLYLINE through the points (X, Y, and the bulge to the next point as Z) */
	FString DxfPolyline(const TCHAR* Layer, const TArray<FVector>& Points, bool bClosed) {
		FString Text = FString::Printf(TEXT("0\nLWPOLYLINE\n8\n%s\n90\n%d\n70\n%d\n"), Layer, Points.Num(), bClosed ? 1 : 0);
		for (const FVector& Point : Points) {
			Text += FString::Printf(TEXT("10\n%.6f\n20\n%.6f\n"), Point.X, Point.Y);
			if (Point.Z != 0.0) {
				Text += FString::Printf(TEXT("42\n%.6f\n"), Point.Z);
			}
		}
		return Text;
	}

	/**
	 * A room Length x Width (mm, along the drawing's X and Y) drawn as both faces of its walls, Thickness apart: two closed
	 * polylines, turned by AngleDegrees about the drawing's origin.
	 */
	FString DxfDoubleRoom(const TCHAR* Layer, double Length, double Width, double Thickness, double AngleDegrees = 0.0) {
		const FVector2D Corners[4] = { { 0.0, 0.0 }, { 1.0, 0.0 }, { 1.0, 1.0 }, { 0.0, 1.0 } };
		auto Face = [&](double Inset) {
			TArray<FVector> Points;
			for (const FVector2D& Corner : Corners) {
				const FVector2D P(Inset + Corner.X * (Length - 2.0 * Inset), Inset + Corner.Y * (Width - 2.0 * Inset));
				const FVector2D Turned = P.GetRotated(AngleDegrees);
				Points.Emplace(Turned.X, Turned.Y, 0.0);
			}
			return DxfPolyline(Layer, Points, true);
		};
		return Face(0.0) + Face(Thickness);
	}

	/** Two yaws (degrees) give the same wall direction, within a tenth of a degree, a half turn either way */
	bool SameWallYaw(double Yaw, double Expected) {
		return FMath::Abs(FRotator::NormalizeAxis(2.0 * (Yaw - Expected))) < 0.2;
	}

	/** The wall as a box (world X, Y in metres) has its long axis at Yaw */
	bool HasYaw(const FWallBox& Wall, double Yaw) {
		return SameWallYaw(Wall.Yaw, Yaw);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfParse, "CrowdCrush.SiteImport.Dxf.Parse", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfParse::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FDxfDrawing Drawing;
	FString Error;

	// Lines by layer, units from the header (CRLF lines, indented codes), text skipped and counted
	const FString Text = TEXT("0\nTEXT\n8\nA-TEXT\n10\n0\n20\n0\n1\nPlatform\n");
	if (!TestTrue(TEXT("Lines parse"), SiteImport::ParseDxf(DxfDocument(DxfLine(TEXT("A-WALL"), 0, 0, 1000, 0) + DxfLine(TEXT("a-wall"), 0, 0, 0, 1000)
		+ DxfLine(TEXT("A-DOOR"), 0, 0, 500, 500) + Text), Drawing, Error))) return false;
	TestEqual(TEXT("Two layers with lines (case ignored), then the text's"), Drawing.Layers.Num(), 3);
	TestTrue(TEXT("...the text's with no lines, its text counted"), Drawing.Layers.IsValidIndex(2) && Drawing.Layers[2].Name == TEXT("A-TEXT")
		&& Drawing.Layers[2].NumSegments == 0 && Drawing.Layers[2].NumTexts == 1);
	TestEqual(TEXT("Wall layer has two lines"), Drawing.Layers.IsValidIndex(0) ? Drawing.Layers[0].NumSegments : -1, 2);
	TestEqual(TEXT("Units: mm"), Drawing.FileUnits, 4);
	TestEqual(TEXT("mm in metres"), SiteImport::GetMetresPerUnit(Drawing.FileUnits), 0.001);
	TestEqual(TEXT("Unitless read as mm"), SiteImport::GetMetresPerUnit(0), 0.001);
	TestEqual(TEXT("Text skipped"), Drawing.EntitiesSkipped, 1);
	TestTrue(TEXT("Line end read"), Drawing.Segments.Num() == 3 && Drawing.Segments[0].B.Equals(FVector2D(1000, 0)));

	// Polylines: a closed rectangle is 4 lines; a half-circle bulge becomes 12 chords of 15 degrees on its circle
	TestTrue(TEXT("Polylines parse"), SiteImport::ParseDxf(DxfDocument(
		DxfPolyline(TEXT("W"), { FVector(0, 0, 0), FVector(100, 0, 0), FVector(100, 50, 0), FVector(0, 50, 0) }, true)
		+ DxfPolyline(TEXT("ARC"), { FVector(0, 0, 1.0), FVector(2000, 0, 0) }, false)), Drawing, Error));
	TestEqual(TEXT("Closed rectangle: 4 lines"), Drawing.Layers.IsValidIndex(0) ? Drawing.Layers[0].NumSegments : -1, 4);
	TestEqual(TEXT("Half circle: 12 chords"), Drawing.Layers.IsValidIndex(1) ? Drawing.Layers[1].NumSegments : -1, 12);
	double MinY = 0.0;
	bool bOnCircle = true;
	for (const FDxfSegment& Segment : Drawing.Segments) {
		if (Segment.Layer == 1) {
			MinY = FMath::Min(MinY, Segment.B.Y);
			bOnCircle &= FMath::IsNearlyEqual(FVector2D::Distance(Segment.B, FVector2D(1000, 0)), 1000.0, 1e-6);
		}
	}
	TestTrue(TEXT("Chords end on the circle"), bOnCircle);
	TestEqual(TEXT("Positive bulge turns counter-clockwise (below the chord)"), MinY, -1000.0, 1e-6);

	// Old-style POLYLINE / VERTEX / SEQEND, closed triangle
	TestTrue(TEXT("POLYLINE parses"), SiteImport::ParseDxf(DxfDocument(TEXT("0\nPOLYLINE\n8\nW\n66\n1\n70\n1\n")
		TEXT("0\nVERTEX\n8\nW\n10\n0\n20\n0\n0\nVERTEX\n8\nW\n10\n100\n20\n0\n0\nVERTEX\n8\nW\n10\n0\n20\n100\n0\nSEQEND\n8\nW\n")), Drawing, Error));
	TestEqual(TEXT("Triangle: 3 lines"), Drawing.Segments.Num(), 3);

	// Blocks: moved, scaled, turned; layer 0 inside takes the insert's layer; nested; mirrored (extrusion -Z); one that
	// inserts itself stops; paper space skipped
	const FString Blocks = TEXT("0\nBLOCK\n8\n0\n2\nDOOR\n70\n0\n10\n0\n20\n0\n")
		+ DxfLine(TEXT("0"), 0, 0, 100, 0) + DxfLine(TEXT("FIX"), 0, 0, 0, 100) + TEXT("0\nENDBLK\n8\n0\n")
		+ TEXT("0\nBLOCK\n8\n0\n2\nPAIR\n70\n0\n10\n0\n20\n0\n0\nINSERT\n8\n0\n2\nDOOR\n10\n500\n20\n0\n0\nENDBLK\n8\n0\n")
		+ TEXT("0\nBLOCK\n8\n0\n2\nLOOP\n70\n0\n10\n0\n20\n0\n0\nINSERT\n8\n0\n2\nLOOP\n10\n1\n20\n0\n") + DxfLine(TEXT("LOOPED"), 0, 0, 10, 0) + TEXT("0\nENDBLK\n8\n0\n")
		+ TEXT("0\nBLOCK\n8\n0\n2\n*Paper_Space\n70\n0\n10\n0\n20\n0\n") + DxfLine(TEXT("PAPER"), 0, 0, 10, 0) + TEXT("0\nENDBLK\n8\n0\n");
	const FString Inserts = TEXT("0\nINSERT\n8\nA-WALL\n2\nDOOR\n10\n1000\n20\n2000\n41\n2\n42\n2\n50\n90\n")
		TEXT("0\nINSERT\n8\nL2\n2\nPAIR\n10\n0\n20\n0\n")
		TEXT("0\nINSERT\n8\nMIRROR\n2\nDOOR\n10\n100\n20\n0\n230\n-1\n")
		TEXT("0\nINSERT\n8\nL3\n2\nLOOP\n10\n0\n20\n0\n")
		TEXT("0\nLINE\n8\nPAPER\n67\n1\n10\n0\n20\n0\n11\n5\n21\n5\n");
	if (!TestTrue(TEXT("Blocks parse"), SiteImport::ParseDxf(DxfDocument(Inserts, 6, Blocks), Drawing, Error))) return false;
	auto HasSegment = [&Drawing](const TCHAR* Layer, const FVector2D& A, const FVector2D& B) {
		const int32 LayerIndex = Drawing.Layers.IndexOfByPredicate([Layer](const FDxfLayer& Found) { return Found.Name.Equals(Layer, ESearchCase::IgnoreCase); });
		return Drawing.Segments.ContainsByPredicate([&](const FDxfSegment& Segment) {
			return Segment.Layer == LayerIndex && ((Segment.A.Equals(A, 1e-6) && Segment.B.Equals(B, 1e-6)) || (Segment.A.Equals(B, 1e-6) && Segment.B.Equals(A, 1e-6)));
		});
	};
	TestTrue(TEXT("Layer-0 line: scaled, turned, moved, on the insert's layer"), HasSegment(TEXT("A-WALL"), FVector2D(1000, 2000), FVector2D(1000, 2200)));
	TestTrue(TEXT("Line on its own layer keeps it"), HasSegment(TEXT("FIX"), FVector2D(1000, 2000), FVector2D(800, 2000)));
	TestTrue(TEXT("Nested block: layer 0 all the way takes the outer insert's"), HasSegment(TEXT("L2"), FVector2D(500, 0), FVector2D(600, 0)));
	TestTrue(TEXT("Mirrored insert"), HasSegment(TEXT("MIRROR"), FVector2D(-100, 0), FVector2D(-200, 0)));
	const int32 LoopedLines = int32(Algo::CountIf(Drawing.Segments, [&](const FDxfSegment& Segment) { return Drawing.Layers[Segment.Layer].Name == TEXT("LOOPED"); }));
	TestEqual(TEXT("A block inserting itself is drawn once"), LoopedLines, 1);
	TestFalse(TEXT("No paper space"), Drawing.Layers.ContainsByPredicate([](const FDxfLayer& Layer) { return Layer.Name == TEXT("PAPER"); }));
	TestEqual(TEXT("Units: m"), Drawing.FileUnits, 6);

	// A block whose base point isn't 0, inserted as a 2 x 2 array; a mirrored polyline; a line with an unreadable number
	const FString ArrayBlock = TEXT("0\nBLOCK\n8\n0\n2\nPOST\n70\n0\n10\n100\n20\n100\n") + DxfLine(TEXT("0"), 100, 100, 110, 100) + TEXT("0\nENDBLK\n8\n0\n");
	const FString ArrayEntities = TEXT("0\nINSERT\n8\nPOSTS\n2\nPOST\n10\n1000\n20\n0\n70\n2\n71\n2\n44\n500\n45\n300\n")
		TEXT("0\nLWPOLYLINE\n8\nMIRRORED\n90\n2\n70\n0\n10\n10\n20\n5\n10\n20\n20\n5\n230\n-1\n")
		TEXT("0\nLINE\n8\nBAD\n10\n1e999\n20\n0\n11\n1\n21\n0\n");
	if (!TestTrue(TEXT("Arrays parse"), SiteImport::ParseDxf(DxfDocument(ArrayEntities, 4, ArrayBlock), Drawing, Error))) return false;
	TestTrue(TEXT("Array: first cell, base point at the insert point"), HasSegment(TEXT("POSTS"), FVector2D(1000, 0), FVector2D(1010, 0)));
	TestTrue(TEXT("Array: next column"), HasSegment(TEXT("POSTS"), FVector2D(1500, 0), FVector2D(1510, 0)));
	TestTrue(TEXT("Array: next row"), HasSegment(TEXT("POSTS"), FVector2D(1000, 300), FVector2D(1010, 300)));
	TestTrue(TEXT("Array: last cell"), HasSegment(TEXT("POSTS"), FVector2D(1500, 300), FVector2D(1510, 300)));
	TestTrue(TEXT("Mirrored polyline"), HasSegment(TEXT("MIRRORED"), FVector2D(-10, 5), FVector2D(-20, 5)));
	TestTrue(TEXT("Unreadable line skipped"), Drawing.Segments.Num() == 5 && Drawing.EntitiesSkipped == 1);

	// Not DXF, or not readable
	TestFalse(TEXT("Garbage refused"), SiteImport::ParseDxf(TEXT("hello\nworld\n"), Drawing, Error));
	TestFalse(TEXT("No sections refused"), SiteImport::ParseDxf(TEXT("0\nEOF\n"), Drawing, Error));
	const FString Directory = FPaths::AutomationTransientDir() / (TEXT("CrowdCrushDxf_") + FGuid::NewGuid().ToString());
	const FString Binary = Directory / TEXT("Binary.dxf");
	FFileHelper::SaveStringToFile(TEXT("AutoCAD Binary DXF\r\n"), *Binary);
	TestFalse(TEXT("Binary DXF refused"), SiteImport::LoadDxf(Binary, Drawing, Error));
	TestTrue(TEXT("Says to save as ASCII"), Error.Contains(TEXT("ASCII")));
	const FString Empty = Directory / TEXT("Empty.dxf");
	FFileHelper::SaveStringToFile(DxfDocument(Text), *Empty);
	TestFalse(TEXT("A drawing without lines refused"), SiteImport::LoadDxf(Empty, Drawing, Error));
	TestFalse(TEXT("DWG refused"), SiteImport::LoadDxf(Directory / TEXT("Plan.dwg"), Drawing, Error) || !Error.Contains(TEXT("DXF")));
	const FString Good = Directory / TEXT("Good.dxf");
	FFileHelper::SaveStringToFile(DxfDocument(DxfLine(TEXT("W"), 0, 0, 10, 0)), *Good);
	TestTrue(TEXT("A file loads"), SiteImport::LoadDxf(Good, Drawing, Error) && Drawing.Segments.Num() == 1);
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfGuessWalls, "CrowdCrush.SiteImport.Dxf.GuessWallLayers", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfGuessWalls::RunTest(const FString& Parameters) {
	// Every WALL layer, partitions too (PunggolCoast.dxf: A-WALL-BARRIER): they block agents as walls until 6c gives
	// them the Barrier role
	FDxfDrawing Drawing;
	for (const TCHAR* Name : { TEXT("A-WALL"), TEXT("A-WALL-BARRIER"), TEXT("A-ESCL"), TEXT("Walls") }) {
		Drawing.Layers.Add({ Name, 1 });
	}
	const TArray<FString> Guessed = SiteImport::GuessWallLayers(Drawing);
	TestEqual(TEXT("Three wall layers"), Guessed.Num(), 3);
	TestTrue(TEXT("Partitions included"), Guessed.Contains(TEXT("A-WALL-BARRIER")));
	TestFalse(TEXT("Not the escalators"), Guessed.Contains(TEXT("A-ESCL")));

	// No wall layer: every layer
	Drawing.Layers = { { TEXT("0"), 1 }, { TEXT("A-ESCL"), 1 } };
	TestEqual(TEXT("No wall layer: all"), SiteImport::GuessWallLayers(Drawing).Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfWalls, "CrowdCrush.SiteImport.Dxf.Walls", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfWalls::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FDxfSettings Settings;
	Settings.WallLayers = { TEXT("A-WALL") };
	auto Build = [&Settings](const FString& Entities, int32 Units = 4, int32 MaxWalls = MAX_int32 - 1) {
		FDxfDrawing Drawing;
		FString Error;
		SiteImport::ParseDxf(DxfDocument(Entities, Units), Drawing, Error);
		return SiteImport::BuildWallsFromDxf(Drawing, Settings, MaxWalls);
	};

	// One line, 10 m along the drawing's X (world Y): one wall of the single-line thickness, half of it longer at each end
	FDxfResult Result = Build(DxfLine(TEXT("A-WALL"), 0, 0, 10000, 0));
	if (!TestEqual(TEXT("Single line: one wall"), Result.Walls.Num(), 1)) return false;
	TestEqual(TEXT("From a single line"), Result.SingleLineWalls, 1);
	TestEqual(TEXT("Its length"), Result.Walls[0].Size.X, 10.15, 1e-6);
	TestEqual(TEXT("Its thickness"), Result.Walls[0].Size.Y, 0.15, 1e-6);
	TestEqual(TEXT("Its height"), Result.Walls[0].Size.Z, 3.0, 1e-6);
	TestTrue(TEXT("Along world Y"), HasYaw(Result.Walls[0], 90.0));
	TestTrue(TEXT("Centred on the origin"), Result.Walls[0].BottomCentre.Equals(FVector::ZeroVector, 1e-6));
	TestEqual(TEXT("Plan size"), Result.PlanSizeMetres.Y, 10.0, 1e-6);

	// Units: the file's metres, or set by hand over the file's mm
	TestEqual(TEXT("File in metres"), Build(DxfLine(TEXT("A-WALL"), 0, 0, 10, 0), 6).Walls[0].Size.X, 10.15, 1e-6);
	Settings.Units = 5;
	TestEqual(TEXT("Units set to cm"), Build(DxfLine(TEXT("A-WALL"), 0, 0, 1000, 0)).Walls[0].Size.X, 10.15, 1e-6);
	Settings.Units = -1;

	// Two faces 20 cm apart: one wall that thick, between them
	Result = Build(DxfLine(TEXT("A-WALL"), 0, 0, 10000, 0) + DxfLine(TEXT("A-WALL"), 10000, 200, 0, 200));
	if (!TestEqual(TEXT("Double line: one wall"), Result.Walls.Num(), 1)) return false;
	TestEqual(TEXT("From a pair"), Result.PairedWalls, 1);
	TestEqual(TEXT("As thick as the gap"), Result.Walls[0].Size.Y, 0.2, 1e-6);
	TestEqual(TEXT("As long as the faces"), Result.Walls[0].Size.X, 10.0, 1e-6);
	TestTrue(TEXT("Between them"), Result.Walls[0].BottomCentre.Equals(FVector::ZeroVector, 1e-6));

	// Wider than MaxPairGap: two single walls
	TestEqual(TEXT("1 m apart: not a pair"), Build(DxfLine(TEXT("A-WALL"), 0, 0, 10000, 0) + DxfLine(TEXT("A-WALL"), 0, 1000, 10000, 1000)).SingleLineWalls, 2);

	// End caps (lines across the wall's ends) are dropped
	Result = Build(DxfLine(TEXT("A-WALL"), 0, 0, 5000, 0) + DxfLine(TEXT("A-WALL"), 0, 200, 5000, 200)
		+ DxfLine(TEXT("A-WALL"), 0, 0, 0, 200) + DxfLine(TEXT("A-WALL"), 5000, 0, 5000, 200));
	TestEqual(TEXT("Capped wall: one wall"), Result.Walls.Num(), 1);

	// Pieces of one line (a polyline's segments, a line drawn twice) are one wall
	TestEqual(TEXT("Touching pieces joined"), Build(DxfLine(TEXT("A-WALL"), 0, 0, 3000, 0) + DxfLine(TEXT("A-WALL"), 3000, 0, 6000, 0)
		+ DxfLine(TEXT("A-WALL"), 10000, 0, 6000, 0)).Walls.Num(), 1);
	TestEqual(TEXT("Duplicate joined"), Build(DxfLine(TEXT("A-WALL"), 0, 0, 10000, 0) + DxfLine(TEXT("A-WALL"), 2000, 0, 8000, 0)).Walls.Num(), 1);

	// A room drawn as both faces of its walls: four walls, corners filled
	Result = Build(DxfDoubleRoom(TEXT("A-WALL"), 10000, 6000, 200));
	TestEqual(TEXT("Room: four walls"), Result.Walls.Num(), 4);
	TestEqual(TEXT("All from pairs"), Result.PairedWalls, 4);
	TestTrue(TEXT("Outer corner filled"), AnyWallAt(Result.Walls, FVector2D(2.98, 4.98)) && AnyWallAt(Result.Walls, FVector2D(-2.98, -4.98)));
	TestFalse(TEXT("Room is empty"), AnyWallAt(Result.Walls, FVector2D(0.0, 0.0)) || AnyWallAt(Result.Walls, FVector2D(2.7, 4.7)));
	TestEqual(TEXT("Area of the frame (corners counted twice)"), WallArea(Result.Walls), 2.0 * 10.0 * 0.2 + 2.0 * 6.0 * 0.2, 1e-3);

	// The same room turned 30 degrees: four walls at its angle, not staircases
	Result = Build(DxfDoubleRoom(TEXT("A-WALL"), 10000, 6000, 200, 30.0));
	TestEqual(TEXT("Turned room: four walls"), Result.Walls.Num(), 4);
	TestTrue(TEXT("At the room's angle"), Result.Walls.Num() == 4 && Algo::AllOf(Result.Walls, [](const FWallBox& Wall) { return HasYaw(Wall, 60.0) || HasYaw(Wall, -30.0); }));
	TestEqual(TEXT("Same area"), WallArea(Result.Walls), 2.0 * 10.0 * 0.2 + 2.0 * 6.0 * 0.2, 1e-3);

	// A T-junction: the outer face runs on past where the side wall meets the inner one; that bit is filled
	Result = Build(DxfLine(TEXT("A-WALL"), 0, 0, 10000, 0) + DxfLine(TEXT("A-WALL"), 0, 200, 4900, 200) + DxfLine(TEXT("A-WALL"), 5100, 200, 10000, 200)
		+ DxfLine(TEXT("A-WALL"), 4900, 200, 4900, 3000) + DxfLine(TEXT("A-WALL"), 5100, 200, 5100, 3000));
	TestEqual(TEXT("T: three walls"), Result.Walls.Num(), 3);
	TestEqual(TEXT("T: no single lines"), Result.SingleLineWalls, 0);
	TestTrue(TEXT("Junction filled"), AnyWallAt(Result.Walls, FVector2D(-1.4, 0.0)));

	// Only the wall layers; nothing on them, nothing made
	TestEqual(TEXT("Door layer ignored"), Build(DxfLine(TEXT("A-WALL"), 0, 0, 10000, 0) + DxfLine(TEXT("A-DOOR"), 0, 3000, 1000, 3000)).Walls.Num(), 1);
	TestEqual(TEXT("No wall layer: no walls"), Build(DxfLine(TEXT("A-DOOR"), 0, 0, 10000, 0)).Walls.Num(), 0);
	TestEqual(TEXT("Short lines ignored"), Build(DxfLine(TEXT("A-WALL"), 0, 0, 10000, 0) + DxfLine(TEXT("A-WALL"), 0, 3000, 30, 3000)).Walls.Num(), 1);

	// Stops after MaxWalls
	FString Many;
	for (int32 Index = 0; Index < 20; ++Index) {
		Many += DxfLine(TEXT("A-WALL"), 0, Index * 2000.0, 1000, Index * 2000.0);
	}
	Result = Build(Many, 4, 5);
	TestTrue(TEXT("Too many walls"), Result.bTooManyWalls);
	TestEqual(TEXT("Stopped at MaxWalls + 1"), Result.Walls.Num(), 6);

	// A fixed origin: that drawing point goes to the world origin, whatever the wall layers cover
	Settings.Origin = FVector2D::ZeroVector;
	Settings.bHasOrigin = true;
	Settings.WallLayers = { TEXT("A-WALL"), TEXT("A-FAR") };
	Result = Build(DxfLine(TEXT("A-WALL"), 0, 0, 10000, 0) + DxfLine(TEXT("A-FAR"), 0, 80000, 1000, 80000));
	TestTrue(TEXT("Origin kept, however far the other wall layer reaches"), Result.Walls.Num() == 2 && Result.Walls[0].BottomCentre.Equals(FVector(0, 5, 0), 1e-6));
	Settings.WallLayers = { TEXT("A-WALL") };

	// A curve drawn in fine pieces (0.3 m chords on a 100 m radius: each touches the next within the join tolerance)
	// stays a curve, not one straight wall cutting across it
	TArray<FVector> Arc;
	for (int32 Index = 0; Index <= 200; ++Index) {
		const double Angle = Index * 0.003;
		Arc.Emplace(100000.0 * FMath::Cos(Angle), 100000.0 * FMath::Sin(Angle), 0.0);
	}
	Result = Build(DxfPolyline(TEXT("A-WALL"), Arc, false));
	TestTrue(TEXT("Arc: several walls"), Result.Walls.Num() > 1);
	TestTrue(TEXT("Arc: every wall on the curve"), Algo::AllOf(Result.Walls, [](const FWallBox& Wall) {
		return FMath::Abs(FVector2D(Wall.BottomCentre.X, Wall.BottomCentre.Y).Size() - 100.0) < 0.05;
	}));

	// Lines 1 degree apart are only a pair where they're really close enough: here J is 0.72 - 0.75 m from I along I
	// (more than MaxPairGap), though its offsets over its whole length average under it. Both stay walls of their own
	const FVector2D JEnd(30000.0, 230.0 + 30000.0 * FMath::Tan(FMath::DegreesToRadians(1.0)));
	Result = Build(DxfLine(TEXT("A-WALL"), 28000, 0, 30000, 0) + DxfLine(TEXT("A-WALL"), 0, 230, JEnd.X, JEnd.Y));
	TestEqual(TEXT("Skewed lines: not a pair"), Result.PairedWalls, 0);
	const double JAt29m = 230.0 + 29000.0 * FMath::Tan(FMath::DegreesToRadians(1.0));
	TestTrue(TEXT("The far line keeps its wall where the near one is"), AnyWallAt(Result.Walls, FVector2D(JAt29m / 1000.0, 29.0)));

	// A small round column (a 0.3 m polyline circle: 4 cm chords) and a wall drawn in 2.5 cm pieces aren't lost as short lines
	TestEqual(TEXT("Small round column kept"), Build(DxfPolyline(TEXT("A-WALL"), { FVector(0, 0, 1.0), FVector(300, 0, 1.0) }, true)).Walls.Num(), 24);
	FString Pieces;
	for (int32 Index = 0; Index < 40; ++Index) {
		Pieces += DxfLine(TEXT("A-WALL"), Index * 25.0, 0, (Index + 1) * 25.0, 0);
	}
	Result = Build(Pieces);
	TestTrue(TEXT("Wall in tiny pieces: joined into one"), Result.Walls.Num() == 1 && FMath::IsNearlyEqual(Result.Walls[0].Size.X, 1.15, 1e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfRaster, "CrowdCrush.SiteImport.Dxf.Raster", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfRaster::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(DxfDoubleRoom(TEXT("A-WALL"), 10000, 6000, 200)
		+ DxfLine(TEXT("A-DOOR"), 2000, 3000, 3000, 3000)), Drawing, Error))) return false;
	FDxfSettings Settings;
	Settings.WallLayers = { TEXT("A-WALL") };

	// 10 x 6 m and half a metre round it, at 1 cm per pixel (the finest)
	double MetresPerPixel = 0.0;
	const FGrayImage Image = SiteImport::RasterizeDxf(Drawing, Settings, 4096, MetresPerPixel);
	TestEqual(TEXT("1 cm per pixel"), MetresPerPixel, 0.01, 1e-9);
	TestEqual(TEXT("Width"), Image.Width, 1100);
	TestEqual(TEXT("Height"), Image.Height, 700);
	if (Image.Width != 1100 || Image.Height != 700) return false;
	// Darkest pixel around one (lines land on a pixel give or take rounding)
	auto DarkestNear = [&Image](int32 X, int32 Y) {
		int32 Darkest = 255;
		for (int32 DY = -1; DY <= 1; ++DY) {
			for (int32 DX = -1; DX <= 1; ++DX) {
				Darkest = FMath::Min(Darkest, int32(Image.Get(X + DX, Y + DY)));
			}
		}
		return Darkest;
	};
	TestEqual(TEXT("Wall line black (bottom left corner)"), DarkestNear(50, 650), 0);
	TestEqual(TEXT("Wall line black (bottom middle)"), DarkestNear(550, 650), 0);
	TestEqual(TEXT("Other layer grey"), DarkestNear(300, 350), 170);
	TestEqual(TEXT("Paper white"), DarkestNear(600, 300), 255);

	// Kept within MaxSize
	const FGrayImage Small = SiteImport::RasterizeDxf(Drawing, Settings, 100, MetresPerPixel);
	TestTrue(TEXT("Within MaxSize"), Small.Width <= 100 && Small.Height <= 100 && Small.Width >= 99);
	TestEqual(TEXT("Its scale"), MetresPerPixel, 0.11, 1e-9);
	TestTrue(TEXT("Nothing drawn: no picture"), SiteImport::RasterizeDxf(FDxfDrawing(), Settings, 100, MetresPerPixel).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfGenerate, "CrowdCrush.SiteImport.Dxf.GenerateAndSave", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfGenerate::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTempLayoutFiles Files;
	FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)
		|| !TestNotNull(TEXT("Site import exists"), Importer)) return false;
	SettleUndo(*UndoRedoSystem);

	// A drawing on disk: a room turned 30 degrees on A-WALL, a door line on A-DOOR
	const FString Directory = FPaths::AutomationTransientDir() / (TEXT("CrowdCrushDxf_") + FGuid::NewGuid().ToString());
	const FString DrawingFile = Directory / TEXT("Room.dxf");
	FFileHelper::SaveStringToFile(DxfDocument(DxfDoubleRoom(TEXT("A-WALL"), 10000, 6000, 200, 30.0) + DxfLine(TEXT("A-DOOR"), 2000, 3000, 3000, 3000)
		+ DxfLine(TEXT("A-FAR"), 50000, 50000, 51000, 50000)), *DrawingFile);
	FString Message;
	TestFalse(TEXT("A DWG is refused, saying what to do"), Importer->LoadFloorplan(Directory / TEXT("Room.dwg"), Message) || !Message.Contains(TEXT("DXF")));

	// A drawing in metres marked as mm is 1000 times too small: refused, saying to check the units
	const FString TinyFile = Directory / TEXT("Tiny.dxf");
	FFileHelper::SaveStringToFile(DxfDocument(DxfDoubleRoom(TEXT("A-WALL"), 10, 6, 0.2)), *TinyFile);
	if (!TestTrue(TEXT("Tiny drawing opens"), Importer->LoadFloorplan(TinyFile, Message))) return false;
	TestFalse(TEXT("Too small: refused"), Importer->Generate(Message));
	TestTrue(TEXT("Says to check the units"), Message.Contains(TEXT("units")));
	TestEqual(TEXT("Too small: nothing placed"), Layout->GetPlacedObjectCount(), 0);
	if (!TestTrue(TEXT("Drawing opens"), Importer->LoadFloorplan(DrawingFile, Message))) return false;
	TestTrue(TEXT("It's a drawing"), Importer->IsDrawing() && Importer->HasFloorplan());
	const TArray<FString> WallLayers = { TEXT("A-WALL") };
	TestTrue(TEXT("The layer named WALL is ticked, the door isn't"), Importer->GetDrawingSettings().WallLayers == WallLayers);
	TestNotNull(TEXT("Shown on the floor"), Importer->GetUnderlay());

	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	TestEqual(TEXT("Four walls"), Importer->GetGeneratedCount(), 4);
	bool bTurned = true;
	for (AActor* Wall : Importer->GetGeneratedActors()) {
		const double Yaw = Wall->GetActorRotation().Yaw;
		bTurned &= SameWallYaw(Yaw, 60.0) || SameWallYaw(Yaw, -30.0);
		bTurned &= Layout->GetObjects()[Layout->FindObject(Wall)].TypeIndex == Layout->GetWallType();
	}
	TestTrue(TEXT("Placed as Walls at the room's angle"), bTurned);
	SettleUndo(*UndoRedoSystem);
	TestEqual(TEXT("One undo step"), UndoRedoSystem->GetUndoStepCount(), 1);

	FDxfSettings Settings = Importer->GetDrawingSettings();
	Settings.WallHeight = 2.5;
	Importer->SetDrawingSettings(Settings);
	TestTrue(TEXT("Generates again"), Importer->Generate(Message));
	TestEqual(TEXT("Replaced, not added"), Layout->GetPlacedObjectCount(), 4);
	SettleUndo(*UndoRedoSystem);
	TestEqual(TEXT("Replacing is one step"), UndoRedoSystem->GetUndoStepCount(), 2);

	// Ticking a layer far away doesn't move the plan: its origin was fixed when it was opened
	TArray<FVector> RoomWalls;
	for (AActor* Wall : Importer->GetGeneratedActors()) {
		RoomWalls.Add(Wall->GetActorLocation());
	}
	Settings.WallLayers = { TEXT("A-WALL"), TEXT("A-FAR") };
	Importer->SetDrawingSettings(Settings);
	TestTrue(TEXT("Generates with the far layer"), Importer->Generate(Message));
	TArray<FVector> WithFar;
	for (AActor* Wall : Importer->GetGeneratedActors()) {
		WithFar.Add(Wall->GetActorLocation());
	}
	TestTrue(TEXT("The room's walls stay where they were"), WithFar.Num() == 5 && Algo::AllOf(RoomWalls, [&WithFar](const FVector& Location) {
		return WithFar.ContainsByPredicate([&Location](const FVector& Other) { return Other.Equals(Location, 0.5); });
	}));
	Settings.WallLayers = { TEXT("A-WALL") };
	Importer->SetDrawingSettings(Settings);
	TestTrue(TEXT("Generates without it again"), Importer->Generate(Message));

	// No wall layer ticked: refused, nothing changed
	Settings.WallLayers.Reset();
	Importer->SetDrawingSettings(Settings);
	TestFalse(TEXT("No wall layers: refused"), Importer->Generate(Message));
	TestEqual(TEXT("Nothing changed"), Layout->GetPlacedObjectCount(), 4);
	Settings.WallLayers = { TEXT("A-WALL") };
	Importer->SetDrawingSettings(Settings);

	// Saved with the layout: the .dxf copied, the settings in the file
	const FString Name = Files.Reserve(TEXT("DxfTest"));
	TestTrue(TEXT("Saved"), FLayoutSaveLoad::Save(*Layout, Name, Message));
	const FString ReferenceDir = FLayoutSaveLoad::GetReferenceDirectoryForFile(FLayoutSaveLoad::GetLayoutFilePath(Name));
	TestTrue(TEXT("Drawing copied next to the layout"), FPaths::FileExists(ReferenceDir / TEXT("Room.dxf")));
	FString Json;
	FFileHelper::LoadFileToString(Json, *FLayoutSaveLoad::GetLayoutFilePath(Name));
	FLayoutSaveFile SavedFile;
	if (!TestTrue(TEXT("File reads back"), FJsonObjectConverter::JsonObjectStringToUStruct(Json, &SavedFile))) return false;
	TestEqual(TEXT("Drawing in the file"), SavedFile.Floorplan.File, FString(TEXT("Room.dxf")));
	TestTrue(TEXT("Wall layers in the file"), SavedFile.Floorplan.Drawing.WallLayers == WallLayers);
	TestEqual(TEXT("Wall height in the file"), SavedFile.Floorplan.Drawing.WallHeight, 2.5);

	// Gone before loading: loading brings back the drawing, its settings and the generated walls
	Importer->ClearFloorplan();
	Importer->SetDrawingSettings(FDxfSettings());
	TestTrue(TEXT("Loaded"), FLayoutSaveLoad::Load(*Layout, Name, Message));
	TestTrue(TEXT("Drawing back"), Importer->IsDrawing() && Importer->HasFloorplan());
	TestTrue(TEXT("Wall layers back"), Importer->GetDrawingSettings().WallLayers == WallLayers);
	TestEqual(TEXT("Wall height back"), Importer->GetDrawingSettings().WallHeight, 2.5);
	TestEqual(TEXT("Loaded walls count as generated"), Importer->GetGeneratedCount(), 4);
	TestTrue(TEXT("Generates after loading"), Importer->Generate(Message));
	TestEqual(TEXT("Replaced after loading"), Layout->GetPlacedObjectCount(), 4);

	// Opening a picture afterwards: it's a picture again
	Importer->SetFloorplan(RoomImage(200, 100, 8, 40), TEXT("Room.png"));
	TestFalse(TEXT("A picture isn't a drawing"), Importer->IsDrawing());

	// A drawing that's there but can't be read: the layout loads without it, and saving again keeps the file
	const FString BrokenDrawing = ReferenceDir / TEXT("Room.dxf");
	FFileHelper::SaveStringToFile(TEXT("not a drawing"), *BrokenDrawing);
	TestTrue(TEXT("Loads with a broken drawing"), FLayoutSaveLoad::Load(*Layout, Name, Message));
	TestTrue(TEXT("Says it couldn't be read"), Message.Contains(TEXT("couldn't be read")));
	TestFalse(TEXT("Nothing shown"), Importer->HasFloorplan());
	TestTrue(TEXT("Still known as a drawing (the panel shows no picture settings)"), Importer->IsDrawing());
	TestTrue(TEXT("Saved again"), FLayoutSaveLoad::Save(*Layout, Name, Message));
	TestTrue(TEXT("The broken drawing is kept"), FPaths::FileExists(BrokenDrawing));

	// A drawing whose file was moved away since it was opened: the save says so instead of dropping it quietly
	const FString MovedFile = Directory / TEXT("Moved.dxf");
	IFileManager::Get().Copy(*MovedFile, *DrawingFile);
	TestTrue(TEXT("Moved drawing opens"), Importer->LoadFloorplan(MovedFile, Message));
	IFileManager::Get().Delete(*MovedFile);
	TestFalse(TEXT("Save reports the drawing gone"), FLayoutSaveLoad::Save(*Layout, Name, Message));
	TestTrue(TEXT("Says it's gone"), Message.Contains(TEXT("gone")));
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}

// Filters: only walls come in (keep area, thin lines on pictures, blocks in drawings)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportThinAndKeep, "CrowdCrush.SiteImport.Grid.ThinAndKeep", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportThinAndKeep::RunTest(const FString& Parameters) {
	// A wall 5 cells thick along the top edge, a 1-cell line hanging from it, a 2-cell line across the grid
	FOccupancyGrid Grid(20, 20);
	Grid.FillRect({ 0, 0, 20, 5 });
	Grid.FillRect({ 10, 5, 1, 10 });
	Grid.FillRect({ 0, 15, 20, 2 });
	TestEqual(TEXT("Thin lines cleared"), SiteImport::RemoveThin(Grid, 1), int64(10 + 40));
	TestEqual(TEXT("The wall is kept exactly"), Grid.CountSolid(), int64(100));
	TestTrue(TEXT("Wall still there"), Grid.IsSolid(10, 2) && Grid.IsSolid(0, 4) && Grid.IsSolid(19, 4));
	TestFalse(TEXT("Line touching the wall gone"), Grid.IsSolid(10, 10) || Grid.IsSolid(10, 5));
	TestFalse(TEXT("Two-cell line gone"), Grid.IsSolid(5, 15) || Grid.IsSolid(5, 16));
	TestEqual(TEXT("Radius 0 does nothing"), SiteImport::RemoveThin(Grid, 0), int64(0));

	FOccupancyGrid Full(10, 10);
	Full.FillRect({ 0, 0, 10, 10 });
	TestEqual(TEXT("Keep only: the rest cleared"), SiteImport::KeepOnly(Full, { 2, 3, 4, 5 }), int64(80));
	TestTrue(TEXT("Inside kept"), Full.CountSolid() == 20 && Full.IsSolid(2, 3) && Full.IsSolid(5, 7) && !Full.IsSolid(6, 7) && !Full.IsSolid(2, 8));
	return true;
}

namespace CrowdCrushTests {
	/**
	 * A 300 x 100 px plan: a room (frame 8 px thick) over the left 200 px, a 1 px line hanging 30 px from its top wall (a
	 * door swing), and a 20 px square beside it (a table)
	 */
	FGrayImage PlanWithExtras() {
		FGrayImage Image = WhiteImage(300, 100);
		PaintRect(Image, { 0, 0, 200, 8 }, 0);
		PaintRect(Image, { 0, 92, 200, 8 }, 0);
		PaintRect(Image, { 0, 0, 8, 100 }, 0);
		PaintRect(Image, { 192, 0, 8, 100 }, 0);
		PaintRect(Image, { 100, 8, 1, 30 }, 0);
		PaintRect(Image, { 240, 40, 20, 20 }, 0);
		return Image;
	}

	/** Where pixel (X, Y) of Image is on the floor (metres), at MetresPerPixel: the top of the picture +X, its right +Y */
	FVector2D PixelOnFloor(const FGrayImage& Image, double X, double Y, double MetresPerPixel) {
		return FVector2D((Image.Height * 0.5 - (Y + 0.5)) * MetresPerPixel, ((X + 0.5) - Image.Width * 0.5) * MetresPerPixel);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportPictureFilters, "CrowdCrush.SiteImport.Floorplan.Filters", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportPictureFilters::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	const FGrayImage Image = PlanWithExtras();
	FFloorplanSettings Settings;
	Settings.MetresPerPixel = 0.05;
	const FVector2D Swing = PixelOnFloor(Image, 100, 25, 0.05);
	const FVector2D Table = PixelOnFloor(Image, 250, 50, 0.05);

	// No filters: the door swing and the table become walls too
	FFloorplanResult Result = SiteImport::BuildWallsFromImage(Image, Settings);
	TestTrue(TEXT("Unfiltered: swing and table are walls"), AnyWallAt(Result.Walls, Swing) && AnyWallAt(Result.Walls, Table));

	// Lines thinner than 15 cm (3 px) dropped, the 40 cm walls kept
	Settings.MinLineThickness = 0.15;
	Result = SiteImport::BuildWallsFromImage(Image, Settings);
	TestFalse(TEXT("Thin swing gone"), AnyWallAt(Result.Walls, Swing));
	TestTrue(TEXT("Thick table kept by the thin filter"), AnyWallAt(Result.Walls, Table));
	TestEqual(TEXT("Thickness used"), Result.ThinLineWidth, 0.15, 1e-9);

	// Keep area over the room only: the table is cut away; the walls stay where they were
	Settings.KeepArea = FBox2D(FVector2D(0.0, 0.0), FVector2D(200.0 / 300.0, 1.0));
	Result = SiteImport::BuildWallsFromImage(Image, Settings);
	TestFalse(TEXT("Table outside the keep area gone"), AnyWallAt(Result.Walls, Table));
	TestEqual(TEXT("Only the room's frame"), WallArea(Result.Walls), (200.0 * 100.0 - 184.0 * 84.0) * 0.05 * 0.05, 0.01);
	TestTrue(TEXT("Room's walls in place"), AnyWallAt(Result.Walls, PixelOnFloor(Image, 4, 50, 0.05)));
	TestEqual(TEXT("Keep area in pixels"), SiteImport::GetKeepAreaPixels(Image, Settings.KeepArea).Width, 200);

	// A turned plan: walls along its angle are judged by their real thickness, not as the 1.37x thinner a straight square
	// sees them at 30 degrees. 0.2 m walls with 0.15 m set, 0.5 m walls with 0.4 m set: all four sides stay
	FFloorplanSettings Turned;
	Turned.MetresPerPixel = 0.05;
	Turned.WallAngle = 30.0;
	for (const FVector2D& Case : { FVector2D(4.0, 0.15), FVector2D(10.0, 0.4) }) {
		Turned.MinLineThickness = Case.Y;
		const FFloorplanResult TurnedResult = SiteImport::BuildWallsFromImage(TurnedRoomImage(600, 30.0, 150.0, 220.0, Case.X), Turned);
		TestEqual(FString::Printf(TEXT("Turned %.0f px walls with %.2f m set: all kept"), Case.X, Case.Y), CountLongWalls(TurnedResult.Walls, 14.0), 4);
	}

	// Sanitize: a keep area off the picture is none; one reaching past it is clipped
	FFloorplanSettings Odd;
	Odd.KeepArea = FBox2D(FVector2D(2.0, 2.0), FVector2D(3.0, 3.0));
	Odd.Sanitize();
	TestFalse(TEXT("Off the picture: no keep area"), Odd.KeepArea.bIsValid);
	Odd.KeepArea = FBox2D(FVector2D(-1.0, 0.5), FVector2D(0.5, 2.0));
	Odd.Sanitize();
	TestTrue(TEXT("Clipped to the picture"), Odd.KeepArea.bIsValid && Odd.KeepArea.Min.Equals(FVector2D(0.0, 0.5)) && Odd.KeepArea.Max.Equals(FVector2D(0.5, 1.0)));
	Odd.KeepArea = FBox2D(FVector2D(0.8, 0.8), FVector2D(0.2, 0.2));
	Odd.KeepArea.bIsValid = true;
	Odd.Sanitize();
	TestFalse(TEXT("Inverted on both axes: no keep area"), Odd.KeepArea.bIsValid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfFilters, "CrowdCrush.SiteImport.Dxf.Filters", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfFilters::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	// A door block (a leaf block nested in it) inserted on the wall layer; a block of text only; a wall line
	const FString Blocks = TEXT("0\nBLOCK\n8\n0\n2\nLEAF\n70\n0\n10\n0\n20\n0\n") + DxfLine(TEXT("0"), 0, 0, 0, 900) + TEXT("0\nENDBLK\n8\n0\n")
		+ TEXT("0\nBLOCK\n8\n0\n2\nDOOR-900\n70\n0\n10\n0\n20\n0\n") + DxfLine(TEXT("0"), 0, 0, 900, 0)
		+ TEXT("0\nINSERT\n8\n0\n2\nLEAF\n10\n0\n20\n0\n0\nENDBLK\n8\n0\n")
		+ TEXT("0\nBLOCK\n8\n0\n2\nTAG\n70\n0\n10\n0\n20\n0\n0\nTEXT\n8\n0\n10\n0\n20\n0\n1\nA1\n0\nENDBLK\n8\n0\n");
	const FString Entities = DxfLine(TEXT("A-WALL"), 0, 3000, 10000, 3000)
		+ TEXT("0\nINSERT\n8\nA-WALL\n2\nDOOR-900\n10\n5000\n20\n0\n")
		+ TEXT("0\nINSERT\n8\nA-WALL\n2\nTAG\n10\n0\n20\n0\n");
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities, 4, Blocks), Drawing, Error))) return false;
	if (!TestEqual(TEXT("One block listed (the nested leaf is the door's, the text-only block has no lines)"), Drawing.Blocks.Num(), 1)) return false;
	TestEqual(TEXT("Its name"), Drawing.Blocks[0].Name, FString(TEXT("DOOR-900")));
	TestEqual(TEXT("Placed once"), Drawing.Blocks[0].NumInserts, 1);
	TestEqual(TEXT("Its lines, the leaf's too"), Drawing.Blocks[0].NumSegments, 2);
	TestTrue(TEXT("The wall line isn't from a block"), Drawing.Segments.ContainsByPredicate([](const FDxfSegment& Segment) { return Segment.Block == INDEX_NONE; }));
	TestTrue(TEXT("Door blocks are guessed out"), SiteImport::GuessExcludedBlocks(Drawing) == TArray<FString>{ TEXT("DOOR-900") });

	FDxfSettings Settings;
	Settings.WallLayers = { TEXT("A-WALL") };
	Settings.Origin = FVector2D::ZeroVector;
	Settings.bHasOrigin = true;
	TestEqual(TEXT("Door on the wall layer: walls without the block filter"), SiteImport::BuildWallsFromDxf(Drawing, Settings).Walls.Num(), 3);
	Settings.ExcludedBlocks = { TEXT("door-900") };
	const FDxfResult Filtered = SiteImport::BuildWallsFromDxf(Drawing, Settings);
	TestEqual(TEXT("Door block left out (case ignored)"), Filtered.Walls.Num(), 1);
	TestFalse(TEXT("A door line isn't a wall line"), Drawing.Segments.ContainsByPredicate([&](const FDxfSegment& Segment) {
		return Segment.Block != INDEX_NONE && SiteImport::IsWallSegment(Drawing, Settings, Segment);
	}));

	// On the floor: what becomes walls black, the rest grey (the darkest pixel near a drawing point)
	auto ShadeAt = [](const FDxfDrawing& Plan, const FDxfSettings& PlanSettings, const FVector2D& Point) {
		double MetresPerPixel = 0.0;
		const FGrayImage Image = SiteImport::RasterizeDxf(Plan, PlanSettings, 4096, MetresPerPixel);
		const FVector2D Origin = SiteImport::GetDxfOrigin(Plan, PlanSettings);
		const double PixelsPerUnit = 0.001 / MetresPerPixel;
		const int32 X = FMath::FloorToInt(Image.Width * 0.5 + (Point.X - Origin.X) * PixelsPerUnit);
		const int32 Y = FMath::FloorToInt(Image.Height * 0.5 - (Point.Y - Origin.Y) * PixelsPerUnit);
		int32 Darkest = 255;
		for (int32 DY = -1; DY <= 1; ++DY) {
			for (int32 DX = -1; DX <= 1; ++DX) {
				if (X + DX >= 0 && Y + DY >= 0 && X + DX < Image.Width && Y + DY < Image.Height) {
					Darkest = FMath::Min(Darkest, int32(Image.Get(X + DX, Y + DY)));
				}
			}
		}
		return Darkest;
	};
	TestEqual(TEXT("Door left out: drawn grey"), ShadeAt(Drawing, Settings, FVector2D(5450, 0)), 170);
	TestEqual(TEXT("The wall: black"), ShadeAt(Drawing, Settings, FVector2D(5000, 3000)), 0);
	FDxfSettings WithDoors = Settings;
	WithDoors.ExcludedBlocks.Reset();
	TestEqual(TEXT("Door kept: black"), ShadeAt(Drawing, WithDoors, FVector2D(5450, 0)), 0);

	// Keep area: the wall line cut to it, a line wholly outside it left out, the plan size the kept part's
	FDxfDrawing Lines;
	SiteImport::ParseDxf(DxfDocument(DxfLine(TEXT("A-WALL"), 0, 0, 10000, 0) + DxfLine(TEXT("A-WALL"), 0, 50000, 1000, 50000)), Lines, Error);
	FDxfSettings Keep;
	Keep.WallLayers = { TEXT("A-WALL") };
	Keep.Origin = FVector2D::ZeroVector;
	Keep.bHasOrigin = true;
	Keep.KeepArea = FBox2D(FVector2D(2000, -100), FVector2D(6000, 100));
	const FDxfResult Kept = SiteImport::BuildWallsFromDxf(Lines, Keep);
	if (!TestEqual(TEXT("One wall inside the keep area"), Kept.Walls.Num(), 1)) return false;
	TestEqual(TEXT("Cut to it"), Kept.Walls[0].Size.X, 4.15, 1e-6);
	TestTrue(TEXT("In place"), Kept.Walls[0].BottomCentre.Equals(FVector(0, 4, 0), 1e-6));
	TestEqual(TEXT("Plan size of the kept part"), SiteImport::GetDxfPlanSizeMetres(Lines, Keep).Y, 4.0, 1e-6);
	TestEqual(TEXT("The picture still shows all of it"), SiteImport::GetDxfPlanBounds(Lines, Keep, false).Max.Y, 50000.0, 1e-6);
	TestEqual(TEXT("Part inside the keep area: black"), ShadeAt(Lines, Keep, FVector2D(4000, 0)), 0);
	TestEqual(TEXT("Part outside it: grey"), ShadeAt(Lines, Keep, FVector2D(1000, 0)), 170);
	FDxfSettings Empty = Keep;
	Empty.KeepArea = FBox2D(FVector2D(2000, 1000), FVector2D(6000, 2000));
	TestFalse(TEXT("No wall line in the keep area: no plan box"), SiteImport::GetDxfPlanBounds(Lines, Empty).bIsValid);
	TestTrue(TEXT("Picture settings change: redraw"), SiteImport::ChangesDrawingPicture(Keep, Empty) && !SiteImport::ChangesDrawingPicture(Keep, Keep));
	FDxfSettings Cleared = Keep;
	Cleared.KeepArea = FBox2D(ForceInit);
	TestTrue(TEXT("Clearing the keep area is a change too (FBox2D's == ignores bIsValid)"), SiteImport::ChangesDrawingPicture(Keep, Cleared));
	FDxfSettings Unreadable = Keep;
	Unreadable.KeepArea = FBox2D(FVector2D(5, 5), FVector2D(5, 9));
	Unreadable.Sanitize();
	TestFalse(TEXT("A keep area with no width is none"), Unreadable.KeepArea.bIsValid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportKeepArea, "CrowdCrush.SiteImport.KeepArea", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportKeepArea::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTempLayoutFiles Files;
	FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Site import exists"), Importer)) return false;

	TestFalse(TEXT("No floorplan: no keep area"), Importer->SetKeepAreaFromWorld(FVector(0, 0, 0), FVector(100, 100, 0)));
	FString Error;

	// A 300 x 100 px picture at 5 cm: 15 m along Y, 5 m along X. Two corners clicked on the floor (cm)
	FFloorplanSettings Settings;
	Settings.MetresPerPixel = 0.05;
	Settings.MinLineThickness = 0.15;
	Importer->SetSettings(Settings);
	Importer->SetFloorplan(PlanWithExtras(), TEXT("Plan.png"));
	TestFalse(TEXT("Two clicks on one spot aren't an area"), Importer->SetKeepAreaFromWorld(FVector(0, 0, 0), FVector(5, 0, 0)));
	if (!TestTrue(TEXT("Keep area set"), Importer->SetKeepAreaFromWorld(FVector(250, -750, 0), FVector(-250, 250, 0)))) return false;
	const FBox2D& Area = Importer->GetSettings().KeepArea;
	TestTrue(TEXT("In fractions of the picture"), Area.Min.Equals(FVector2D(0.0, 0.0), 1e-9) && Area.Max.Equals(FVector2D(200.0 / 300.0, 1.0), 1e-9));
	TArray<FVector> Corners;
	TestTrue(TEXT("Corners back on the floor"), Importer->GetKeepAreaWorldCorners(Corners) && Corners.Num() == 4
		&& Corners[0].Equals(FVector(250, -750, AFloorplanUnderlay::HeightAboveGround), 1e-6)
		&& Corners[2].Equals(FVector(-250, 250, AFloorplanUnderlay::HeightAboveGround), 1e-6));
	TestFalse(TEXT("An area wholly off the picture is refused"), Importer->SetKeepAreaFromWorld(FVector(5000, 5000, 0), FVector(6000, 6000, 0)));
	TestTrue(TEXT("...keeping the one there was"), Importer->HasKeepArea() && Importer->GetSettings().KeepArea.Max.Equals(FVector2D(200.0 / 300.0, 1.0), 1e-9));

	// Generating keeps the room's walls only
	FString Message;
	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	TestTrue(TEXT("The message says so"), Message.Contains(TEXT("keep area")) && Message.Contains(TEXT("lines under")));
	bool bAllInside = true;
	for (AActor* Wall : Importer->GetGeneratedActors()) {
		bAllInside &= Wall->GetActorLocation().Y <= 260.0;
	}
	TestTrue(TEXT("No wall beside the room (the table)"), bAllInside);

	// The scale changes: the area stays on the same part of the picture
	Settings = Importer->GetSettings();
	Settings.MetresPerPixel = 0.1;
	Importer->SetSettings(Settings);
	TestTrue(TEXT("Still the same fractions"), Importer->GetSettings().KeepArea.Max.Equals(FVector2D(200.0 / 300.0, 1.0), 1e-9));
	TestTrue(TEXT("Twice as far on the floor"), Importer->GetKeepAreaWorldCorners(Corners) && Corners[0].Equals(FVector(500, -1500, AFloorplanUnderlay::HeightAboveGround), 1e-6));

	// Saved and loaded with the layout, like the other settings
	const FString Name = Files.Reserve(TEXT("KeepAreaTest"));
	TestTrue(TEXT("Saved"), FLayoutSaveLoad::Save(*Layout, Name, Message));
	Importer->ClearKeepArea();
	TestFalse(TEXT("Cleared"), Importer->HasKeepArea());
	TestTrue(TEXT("Loaded"), FLayoutSaveLoad::Load(*Layout, Name, Message));
	TestTrue(TEXT("Keep area back"), Importer->HasKeepArea() && Importer->GetSettings().KeepArea.Max.Equals(FVector2D(200.0 / 300.0, 1.0), 1e-9));
	TestEqual(TEXT("Thin-line setting back"), Importer->GetSettings().MinLineThickness, 0.15, 1e-12);

	// Opening another picture: its own whole plan (the keep area was in the last one's fractions); the other settings stay
	const FString OtherPicture = FPaths::AutomationTransientDir() / (TEXT("CrowdCrushKeep_") + FGuid::NewGuid().ToString()) / TEXT("Other.png");
	if (!TestTrue(TEXT("Other picture written"), SiteImport::SaveGrayImageAsPng(RoomImage(200, 100, 8, 40), OtherPicture, Error))) return false;
	TestTrue(TEXT("Other picture opens"), Importer->LoadFloorplan(OtherPicture, Message));
	TestFalse(TEXT("It starts without a keep area"), Importer->HasKeepArea());
	TestEqual(TEXT("The thin-line setting carries over, like the scale"), Importer->GetSettings().MinLineThickness, 0.15, 1e-12);
	IFileManager::Get().DeleteDirectory(*FPaths::GetPath(OtherPicture), false, true);

	// A drawing: the area in its units about its origin, and back
	FDxfDrawing Drawing;
	SiteImport::ParseDxf(DxfDocument(DxfLine(TEXT("A-WALL"), 0, 0, 10000, 0) + DxfLine(TEXT("A-WALL"), 0, 4000, 10000, 4000)), Drawing, Error);
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Lines.dxf"), FString());
	TestFalse(TEXT("A new drawing has no keep area"), Importer->HasKeepArea());
	if (!TestTrue(TEXT("Drawing keep area set"), Importer->SetKeepAreaFromWorld(FVector(-100, -300, 0), FVector(100, 300, 0)))) return false;
	const FBox2D& DrawingArea = Importer->GetDrawingSettings().KeepArea;
	TestTrue(TEXT("In drawing units about the origin (5000, 2000)"), DrawingArea.Min.Equals(FVector2D(2000, 1000), 1e-6) && DrawingArea.Max.Equals(FVector2D(8000, 3000), 1e-6));
	TestTrue(TEXT("Drawing corners back on the floor"), Importer->GetKeepAreaWorldCorners(Corners) && Corners[0].Equals(FVector(-100, -300, AFloorplanUnderlay::HeightAboveGround), 1e-6));
	TestFalse(TEXT("Neither line inside: nothing to generate"), Importer->Generate(Message));
	TestTrue(TEXT("...and it says the keep area is why"), Message.Contains(TEXT("keep area")));
	TestFalse(TEXT("An area wholly off the drawing is refused"), Importer->SetKeepAreaFromWorld(FVector(100000, 100000, 0), FVector(100500, 100500, 0)));
	TestTrue(TEXT("...keeping the one there was"), Importer->HasKeepArea());
	Importer->ClearKeepArea();
	TestTrue(TEXT("Whole drawing again"), !Importer->HasKeepArea() && Importer->Generate(Message));
	return true;
}

namespace CrowdCrushTests {
	/**
	 * A view for the area tests (mm): a room Length x Width with its lower-left corner at (X, Y), drawn as both faces of
	 * its walls on A-WALL, and NumInner short lines inside it on A-STAIR (so it has enough lines to count as a view)
	 */
	FString DxfViewAt(double X, double Y, double Length, double Width, int32 NumInner = 16) {
		FString Text;
		for (const double Inset : { 0.0, 200.0 }) {
			const double X0 = X + Inset, Y0 = Y + Inset, X1 = X + Length - Inset, Y1 = Y + Width - Inset;
			Text += DxfLine(TEXT("A-WALL"), X0, Y0, X1, Y0) + DxfLine(TEXT("A-WALL"), X1, Y0, X1, Y1)
				+ DxfLine(TEXT("A-WALL"), X1, Y1, X0, Y1) + DxfLine(TEXT("A-WALL"), X0, Y1, X0, Y0);
		}
		for (int32 Index = 0; Index < NumInner; ++Index) {
			const double LineX = X + 1000.0 + Index * (Length - 2000.0) / FMath::Max(NumInner - 1, 1);
			Text += DxfLine(TEXT("A-STAIR"), LineX, Y + 1000.0, LineX, Y + 2000.0);
		}
		return Text;
	}

	FString DxfText(double X, double Y, const TCHAR* Text, double Height = 500.0) {
		return FString::Printf(TEXT("0\nTEXT\n8\nA-TEXT\n10\n%.3f\n20\n%.3f\n40\n%.3f\n1\n%s\n"), X, Y, Height, Text);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfViews, "CrowdCrush.SiteImport.Dxf.Views", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfViews::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FString Error;

	// --- Texts kept from model space, MTEXT formatting removed (and still counted as skipped)
	{
		FDxfDrawing Drawing;
		const FString MText = TEXT("0\nMTEXT\n8\nA-TEXT\n10\n5\n20\n6\n40\n2.5\n3\n{\\fArial|b1;LEVEL 1\n1\n\\PPLAN}\n");
		if (!TestTrue(TEXT("Parses with texts"), SiteImport::ParseDxf(DxfDocument(DxfLine(TEXT("A-WALL"), 0, 0, 1000, 0)
			+ DxfText(1, 2, TEXT("SECTION A-A'")) + MText), Drawing, Error))) return false;
		TestEqual(TEXT("Two texts"), Drawing.Texts.Num(), 2);
		if (Drawing.Texts.Num() == 2) {
			TestEqual(TEXT("TEXT as it is"), Drawing.Texts[0].Text, FString(TEXT("SECTION A-A'")));
			TestTrue(TEXT("...at its point"), Drawing.Texts[0].Position.Equals(FVector2D(1, 2)));
			TestEqual(TEXT("MTEXT without its codes, chunks joined"), Drawing.Texts[1].Text, FString(TEXT("LEVEL 1 PLAN")));
			TestEqual(TEXT("...with its height"), Drawing.Texts[1].Height, 2.5, 1e-9);
		}
		TestEqual(TEXT("Still skipped for walls"), Drawing.EntitiesSkipped, 2);
	}
	TestEqual(TEXT("Underline codes dropped"), SiteImport::DecodeDxfText(TEXT("%%uSECTION B-B%%U"), false), FString(TEXT("SECTION B-B")));
	TestEqual(TEXT("%%d and %%nnn"), SiteImport::DecodeDxfText(TEXT("90%%d %%065"), false), FString(TEXT("90\u00B0 A")));
	TestEqual(TEXT("TEXT keeps backslashes and braces"), SiteImport::DecodeDxfText(TEXT("C:\\x {y}"), false), FString(TEXT("C:\\x {y}")));
	TestEqual(TEXT("TEXT Unicode escapes too"), SiteImport::DecodeDxfText(TEXT("90\\U+00B0"), false), FString(TEXT("90\u00B0")));
	TestEqual(TEXT("MTEXT Unicode escapes"), SiteImport::DecodeDxfText(TEXT("{\\fArial|b1;A\\U+00B0B}"), true), FString(TEXT("A\u00B0B")));

	// --- Area kinds from titles
	EImportAreaKind Kind = EImportAreaKind::Top;
	TestTrue(TEXT("A section is a side view"), SiteImport::GuessAreaKind(TEXT("Section A - A'"), Kind) && Kind == EImportAreaKind::Side);
	TestTrue(TEXT("ELEVATION too"), SiteImport::GuessAreaKind(TEXT("NORTH ELEVATION"), Kind) && Kind == EImportAreaKind::Side);
	TestTrue(TEXT("A plan is a top view"), SiteImport::GuessAreaKind(TEXT("Concourse level plan"), Kind) && Kind == EImportAreaKind::Top);
	TestTrue(TEXT("ELEV alone isn't an elevation (a lift)"), SiteImport::GuessAreaKind(TEXT("ELEV 2"), Kind) && Kind == EImportAreaKind::Top);
	TestFalse(TEXT("A legend isn't a view"), SiteImport::GuessAreaKind(TEXT("LEGEND"), Kind));
	TestTrue(TEXT("40 m read as mm: read as metres"), SiteImport::ShouldReadAsMetres(FVector2D(0.04, 0.02), 4, 2.0, 2000.0));
	TestFalse(TEXT("Already metres"), SiteImport::ShouldReadAsMetres(FVector2D(0.04, 0.02), SiteImport::DxfUnitsMetres, 2.0, 2000.0));
	TestFalse(TEXT("Large enough as it is"), SiteImport::ShouldReadAsMetres(FVector2D(40, 20), 4, 2.0, 2000.0));
	TestFalse(TEXT("Too large even in metres"), SiteImport::ShouldReadAsMetres(FVector2D(1.9, 1), 1, 2.0, 50.0));

	// --- Sanitising areas: the import area must be a top view; the keep area follows it
	{
		TArray<FImportArea> Areas;
		Areas.Add({ TEXT("Section"), FBox2D(FVector2D(0, 0), FVector2D(1, 1)), EImportAreaKind::Side });
		Areas.Add({ TEXT("Line"), FBox2D(FVector2D(0, 0), FVector2D(1, 0)), EImportAreaKind::Top });
		Areas.Add({ TEXT("Plan"), FBox2D(FVector2D(2, 2), FVector2D(3, 3)), EImportAreaKind::Top });
		int32 Import = 0;
		FBox2D KeepArea(ForceInit);
		SiteImport::SanitizeImportAreas(Areas, Import, KeepArea);
		TestEqual(TEXT("A box that isn't an area is dropped"), Areas.Num(), 2);
		TestEqual(TEXT("A side view can't be imported: the top view is"), Import, 1);
		TestTrue(TEXT("The keep area is the import area"), KeepArea.bIsValid && KeepArea.Min.Equals(FVector2D(2, 2)) && KeepArea.Max.Equals(FVector2D(3, 3)));
		Areas.RemoveAt(1);
		SiteImport::SanitizeImportAreas(Areas, Import, KeepArea);
		TestTrue(TEXT("Only a side view: nothing imported, no keep area"), Import == INDEX_NONE && !KeepArea.bIsValid);
		TestTrue(TEXT("...and that's a problem to report"), SiteImport::HasAreasButNoTop(Areas, Import));
		TArray<FImportArea> None;
		KeepArea = FBox2D(FVector2D(5, 5), FVector2D(6, 6));
		SiteImport::SanitizeImportAreas(None, Import, KeepArea);
		TestTrue(TEXT("No areas: an older keep area stays"), KeepArea.bIsValid && KeepArea.Min.Equals(FVector2D(5, 5)));
	}

	// --- A drawing with a plan and a section side by side (mm), their titles under them, and a legend
	const FString Views = DxfViewAt(0, 0, 10000, 6000) + DxfText(1000, -1000, TEXT("LEVEL 1 PLAN"))
		+ DxfViewAt(30000, 0, 10000, 6000) + DxfText(31000, -1000, TEXT("%%uSECTION A-A'"))
		+ DxfViewAt(60000, 0, 6000, 6000) + DxfText(61000, -1000, TEXT("LEGEND"));
	{
		FDxfDrawing Drawing;
		if (!TestTrue(TEXT("Views drawing parses"), SiteImport::ParseDxf(DxfDocument(Views), Drawing, Error))) return false;
		const TArray<FDxfViewGuess> Guesses = SiteImport::FindDxfViews(Drawing, 0.001);
		TestEqual(TEXT("Two views suggested (the legend isn't one)"), Guesses.Num(), 2);
		const FDxfViewGuess* Plan = Guesses.FindByPredicate([](const FDxfViewGuess& Guess) { return Guess.Title == TEXT("LEVEL 1 PLAN"); });
		const FDxfViewGuess* Section = Guesses.FindByPredicate([](const FDxfViewGuess& Guess) { return Guess.Title == TEXT("SECTION A-A'"); });
		TestTrue(TEXT("The plan, a top view, round its lines"), Plan && Plan->Kind == EImportAreaKind::Top
			&& Plan->Box.Min.Equals(FVector2D(0, 0), 1e-6) && Plan->Box.Max.Equals(FVector2D(10000, 6000), 1e-6));
		TestTrue(TEXT("The section (its title underlined), a side view"), Section && Section->Kind == EImportAreaKind::Side && Section->Box.Min.X >= 30000.0 - 1e-6);
		const FBox2D Overview = SiteImport::GetDxfOverviewBounds(Drawing);
		TestTrue(TEXT("The overview covers every view"), Overview.Min.Equals(FVector2D(0, 0), 1e-6) && Overview.Max.Equals(FVector2D(66000, 6000), 1e-6));
	}
	{
		// Enough lines to trim: one stray line far away is left out of the overview, the drawing's own edges aren't
		FString Many;
		for (int32 Index = 0; Index < 300; ++Index) {
			Many += DxfLine(TEXT("A-WALL"), Index * 100.0, 0, Index * 100.0, 5000);
		}
		FDxfDrawing Drawing;
		if (!TestTrue(TEXT("Many lines parse"), SiteImport::ParseDxf(DxfDocument(Many + DxfLine(TEXT("A-WALL"), 9000000, 0, 9001000, 0)), Drawing, Error))) return false;
		const FBox2D Overview = SiteImport::GetDxfOverviewBounds(Drawing);
		TestTrue(TEXT("The stray line left out"), Overview.Max.X < 100000.0);
		TestTrue(TEXT("The edges kept"), Overview.Min.Equals(FVector2D(0, 0), 1e-6) && FMath::IsNearlyEqual(Overview.Max.X, 29900.0, 1e-6));
	}

	// --- In the importer: walls only from the import area, a side view never
	FTempLayoutFiles Files;
	FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Site import exists"), Importer)) return false;
	const FString Directory = FPaths::AutomationTransientDir() / (TEXT("CrowdCrushViews_") + FGuid::NewGuid().ToString());
	const FString DrawingFile = Directory / TEXT("Views.dxf");
	FFileHelper::SaveStringToFile(DxfDocument(Views), *DrawingFile);
	FString Message;
	const int32 RevisionBefore = Importer->GetFloorplanRevision();
	if (!TestTrue(TEXT("Drawing opens"), Importer->LoadFloorplan(DrawingFile, Message))) return false;
	TestTrue(TEXT("Another floorplan: a new revision"), Importer->GetFloorplanRevision() != RevisionBefore);
	TestTrue(TEXT("A new drawing has no areas"), Importer->GetAreas().IsEmpty() && Importer->GetImportArea() == INDEX_NONE);
	TestNotNull(TEXT("The whole drawing as a picture to choose on"), Importer->GetOverviewTexture());
	const FVector2D Point(12345, 2345);
	TestTrue(TEXT("Source and overview fractions round trip"), Importer->OverviewToSource(Importer->SourceToOverview(Point)).Equals(Point, 1e-6));
	TestTrue(TEXT("The overview's top is the drawing's +Y"), Importer->SourceToOverview(FVector2D(0, 6000)).Y < Importer->SourceToOverview(FVector2D(0, 0)).Y);
	const double WholeSize = Importer->GetPlanSizeMetres().GetMax();
	if (!TestTrue(TEXT("Whole drawing generates"), Importer->Generate(Message))) return false;
	const int32 WholeWalls = Importer->GetGeneratedCount();
	TestEqual(TEXT("Every view's walls without areas"), WholeWalls, 12);

	const int32 Section = Importer->AddArea(FVector2D(29000, -500), FVector2D(41000, 6500), EImportAreaKind::Side);
	TestEqual(TEXT("A side view added first"), Section, 0);
	TestEqual(TEXT("...isn't imported"), Importer->GetImportArea(), INDEX_NONE);
	TestFalse(TEXT("Only a side view: Generate refuses"), Importer->Generate(Message));
	TestTrue(TEXT("...saying to mark a top view"), Message.Contains(TEXT("Top view")));
	TestEqual(TEXT("...keeping the walls there were"), Importer->GetGeneratedCount(), WholeWalls);
	const int32 Plan = Importer->AddArea(FVector2D(10500, 6500), FVector2D(-500, -500), EImportAreaKind::Top);
	TestEqual(TEXT("The plan added (corners in any order)"), Plan, 1);
	TestEqual(TEXT("The first top view is imported"), Importer->GetImportArea(), Plan);
	TestEqual(TEXT("Named by kind"), Importer->GetAreas()[Plan].Name, FString(TEXT("Plan 1")));
	TestTrue(TEXT("The keep area is the plan"), Importer->HasKeepArea() && Importer->GetDrawingSettings().KeepArea.Min.Equals(FVector2D(-500, -500), 1e-6));
	TestTrue(TEXT("Centred on the plan's box"), Importer->GetDrawingSettings().Origin.Equals(FVector2D(5000, 3000), 1e-6));
	TestTrue(TEXT("The floor shows only the plan"), Importer->GetPlanSizeMetres().GetMax() < 15.0 && WholeSize > 60.0);
	Importer->SetImportArea(Section);
	TestEqual(TEXT("A side view can't be the import area"), Importer->GetImportArea(), Plan);
	TestEqual(TEXT("No box, no area"), Importer->AddArea(FVector2D(5, 5), FVector2D(5, 9), EImportAreaKind::Top), INDEX_NONE);
	FDxfSettings Ticked = Importer->GetDrawingSettings();
	Ticked.WallLayers.Add(TEXT("A-STAIR"));
	Importer->SetDrawingSettings(Ticked);
	TestTrue(TEXT("Ticking layers doesn't move it"), Importer->GetDrawingSettings().Origin.Equals(FVector2D(5000, 3000), 1e-6));
	Ticked.WallLayers.Remove(TEXT("A-STAIR"));
	Importer->SetDrawingSettings(Ticked);
	if (!TestTrue(TEXT("The plan generates"), Importer->Generate(Message))) return false;
	TestEqual(TEXT("Four walls, the plan's only"), Importer->GetGeneratedCount(), 4);
	TestTrue(TEXT("The message names the import area"), Message.Contains(TEXT("import area")));
	bool bNearOrigin = true;
	for (AActor* Wall : Importer->GetGeneratedActors()) {
		bNearOrigin &= FVector::Dist2D(Wall->GetActorLocation(), FVector::ZeroVector) < 700.0;
	}
	TestTrue(TEXT("The plan in the middle of the floor"), bNearOrigin);

	// The floor's own two clicks move the import area (the keep area with areas is it)
	TestTrue(TEXT("Drawn on the floor"), Importer->SetKeepAreaFromWorld(FVector(-200, -400, 0), FVector(200, 400, 0)));
	TestEqual(TEXT("...still two areas"), Importer->GetAreas().Num(), 2);
	TestTrue(TEXT("...the import area moved"), Importer->GetAreas()[Plan].Box.Min.Equals(FVector2D(1000, 1000), 1e-6));

	// Saved with the layout and loaded back
	const FString Name = Files.Reserve(TEXT("AreasTest"));
	if (!TestTrue(TEXT("Saved"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;
	Importer->ClearAreas();
	TestTrue(TEXT("Cleared: the whole drawing"), Importer->GetAreas().IsEmpty() && !Importer->HasKeepArea());
	if (!TestTrue(TEXT("Loaded"), FLayoutSaveLoad::Load(*Layout, Name, Message))) return false;
	const TArray<FImportArea>& Loaded = Importer->GetAreas();
	TestTrue(TEXT("Areas back, kinds and names"), Loaded.Num() == 2 && Loaded[0].Kind == EImportAreaKind::Side && Loaded[1].Name == TEXT("Plan 1"));
	TestEqual(TEXT("Import area back"), Importer->GetImportArea(), 1);
	Importer->RemoveArea(Plan);
	TestEqual(TEXT("Removing the plan leaves the side view"), Importer->GetAreas().Num(), 1);
	Importer->RemoveArea(0);
	TestFalse(TEXT("Removing the last: the whole drawing again"), Importer->HasKeepArea());
	TestTrue(TEXT("...centred on its wall layers again"), Importer->GetDrawingSettings().Origin.Equals(FVector2D(33000, 3000), 1e-6));

	// Names: the first number not taken
	Importer->AddArea(FVector2D(0, 0), FVector2D(10000, 6000), EImportAreaKind::Top);
	Importer->AddArea(FVector2D(30000, 0), FVector2D(40000, 6000), EImportAreaKind::Top);
	Importer->RemoveArea(0);
	const int32 Third = Importer->AddArea(FVector2D(60000, 0), FVector2D(66000, 6000), EImportAreaKind::Top);
	TestTrue(TEXT("Plan 1 again, not a second Plan 2"), Importer->GetAreas().IsValidIndex(Third) && Importer->GetAreas()[Third].Name == TEXT("Plan 1"));
	Importer->ClearAreas();

	// A picture's areas: in its fractions, cut to it; none wholly off it; the picture isn't cropped or moved
	Importer->SetFloorplan(RoomImage(200, 100, 8, 40), TEXT("Room.png"));
	const FVector2D PictureSize = Importer->GetPlanSizeMetres();
	const int32 Cut = Importer->AddArea(FVector2D(-0.5, -0.5), FVector2D(0.5, 0.5), EImportAreaKind::Top);
	TestTrue(TEXT("Cut to the picture"), Cut == 0 && Importer->GetAreas()[0].Box.Min.Equals(FVector2D(0, 0)) && Importer->GetAreas()[0].Box.Max.Equals(FVector2D(0.5, 0.5)));
	TestTrue(TEXT("...and it's the keep area"), Importer->GetSettings().KeepArea.Max.Equals(FVector2D(0.5, 0.5)));
	TestEqual(TEXT("Wholly off the picture: refused"), Importer->AddArea(FVector2D(2, 2), FVector2D(3, 3), EImportAreaKind::Side), INDEX_NONE);
	FImportArea Off = Importer->GetAreas()[0];
	Off.Box = FBox2D(FVector2D(2, 2), FVector2D(3, 3));
	TestFalse(TEXT("Moving it wholly off: refused"), Importer->SetArea(0, Off));
	TestTrue(TEXT("...leaving it as it was"), Importer->GetAreas().Num() == 1 && Importer->GetAreas()[0].Box.Max.Equals(FVector2D(0.5, 0.5)));
	TestTrue(TEXT("A picture isn't cropped to its import area"), Importer->GetPlanSizeMetres().Equals(PictureSize));
	Importer->ClearKeepArea();
	TestTrue(TEXT("Whole floorplan: no areas, no keep area"), Importer->GetAreas().IsEmpty() && !Importer->HasKeepArea());

	// A drawing in metres whose header says mm: offered to read as metres
	FDxfDrawing InMetres;
	SiteImport::ParseDxf(DxfDocument(DxfDoubleRoom(TEXT("A-WALL"), 40, 20, 0.2)), InMetres, Error);
	Importer->SetDrawing(MoveTemp(InMetres), TEXT("Metres.dxf"), FString());
	TestTrue(TEXT("Read as metres offered"), Importer->ShouldSuggestMetres());
	FDxfSettings Metres = Importer->GetDrawingSettings();
	Metres.Units = 6;
	Importer->SetDrawingSettings(Metres);
	TestFalse(TEXT("...not once it is"), Importer->ShouldSuggestMetres());
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportPreview, "CrowdCrush.SiteImport.Preview", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportPreview::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Site import exists"), Importer)) return false;

	FDxfDrawing Drawing;
	FString Error, Message;
	SiteImport::ParseDxf(DxfDocument(DxfDoubleRoom(TEXT("A-WALL"), 10000, 6000, 200)), Drawing, Error);
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Room.dxf"), FString());
	TestTrue(TEXT("A new drawing's preview is due"), Importer->IsPreviewPending());
	Importer->UpdatePreview(true);
	TestTrue(TEXT("Built"), !Importer->IsPreviewPending() && Importer->IsPreviewOk());
	TestEqual(TEXT("Four walls previewed"), Importer->GetPreviewWallCount(), 4);
	TestEqual(TEXT("Their outlines"), Importer->GetPreviewCorners().Num(), 16);
	TestEqual(TEXT("...also in the picker"), Importer->GetPreviewOverviewCorners().Num(), 16);
	TestTrue(TEXT("Says what it would place"), Importer->GetPreviewMessage().StartsWith(TEXT("4 walls")));
	TestEqual(TEXT("The preview places nothing"), Layout->GetPlacedObjectCount(), 0);

	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	TestEqual(TEXT("Places what was previewed"), Importer->GetGeneratedCount(), Importer->GetPreviewWallCount());

	// A change makes it due again, built only after the delay (or now)
	FDxfSettings Settings = Importer->GetDrawingSettings();
	Settings.SingleLineThickness = 0.3;
	Importer->SetDrawingSettings(Settings);
	TestTrue(TEXT("A setting changed: due"), Importer->IsPreviewPending());
	Importer->UpdatePreview();
	TestTrue(TEXT("...not built straight away"), Importer->IsPreviewPending());
	Importer->UpdatePreview(true);
	TestFalse(TEXT("...built when asked"), Importer->IsPreviewPending());
	Importer->SetDrawingSettings(Importer->GetDrawingSettings());
	TestFalse(TEXT("The same settings again: not due"), Importer->IsPreviewPending());
	const int32 PlanArea = Importer->AddArea(FVector2D(-500, -500), FVector2D(10500, 6500), EImportAreaKind::Top);
	TestTrue(TEXT("An import area: due"), PlanArea == 0 && Importer->IsPreviewPending());
	Importer->UpdatePreview(true);
	FImportArea Renamed = Importer->GetAreas()[PlanArea];
	Renamed.Name = TEXT("Concourse");
	Importer->SetArea(PlanArea, Renamed);
	TestFalse(TEXT("Renaming it: not due"), Importer->IsPreviewPending());
	Importer->AddArea(FVector2D(20000, 0), FVector2D(30000, 6000), EImportAreaKind::Side);
	TestFalse(TEXT("Adding a side view: not due"), Importer->IsPreviewPending());
	Importer->ClearAreas();
	TestTrue(TEXT("No areas again: due"), Importer->IsPreviewPending());
	Importer->UpdatePreview(true);

	// Unticking the wall layers: the preview says why nothing would come, and Generate keeps the walls there are
	Settings = Importer->GetDrawingSettings();
	Settings.WallLayers = { TEXT("A-NONE") };
	Importer->SetDrawingSettings(Settings);
	Importer->UpdatePreview(true);
	TestFalse(TEXT("Nothing to place"), Importer->IsPreviewOk());
	TestFalse(TEXT("...with the reason"), Importer->GetPreviewMessage().IsEmpty());
	TestEqual(TEXT("...and no outlines"), Importer->GetPreviewCorners().Num(), 0);
	TestFalse(TEXT("Generate refuses too"), Importer->Generate(Message));
	TestEqual(TEXT("The walls there were stay"), Importer->GetGeneratedCount(), 4);

	Importer->ClearFloorplan();
	Importer->UpdatePreview(true);
	TestTrue(TEXT("No floorplan: no preview"), !Importer->IsPreviewOk() && Importer->GetPreviewWallCount() == 0 && Importer->GetPreviewMessage().IsEmpty());
	TestNull(TEXT("...and no overview"), Importer->GetOverviewTexture());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDrawingOrigin, "CrowdCrush.SiteImport.Dxf.DrawingOrigin", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDrawingOrigin::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;

	// Two floors drawn side by side (mm), as a drawing exported from a layout: the lower one round the drawing's (0, 0),
	// the upper one 40 m to its right
	FDxfDrawing Drawing;
	FString Error, Message;
	SiteImport::ParseDxf(DxfDocument(DxfViewAt(-5000, -3000, 10000, 6000) + DxfViewAt(35000, -3000, 10000, 6000)), Drawing, Error);
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Floors.dxf"), FString());
	TestTrue(TEXT("Opened: centred on the wall layers"), SiteImport::GetDxfOrigin(Importer->GetDrawing(), Importer->GetDrawingSettings()).Equals(FVector2D(20000, 0), 1e-6));
	TestTrue(TEXT("Its (0, 0) is inside the plan: worth suggesting"), SiteImport::IsDrawingOriginInsideWallLayers(Importer->GetDrawing(), Importer->GetDrawingSettings()));

	Importer->SetUseDrawingOrigin(true);
	TestTrue(TEXT("The drawing's own (0, 0)"), Importer->GetDrawingSettings().bUseDrawingOrigin
		&& SiteImport::GetDxfOrigin(Importer->GetDrawing(), Importer->GetDrawingSettings()).IsZero());
	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	int32 Lower = 0, Upper = 0;
	for (AActor* Wall : Importer->GetGeneratedActors()) {
		const FVector Location = Wall->GetActorLocation();
		Lower += FMath::Abs(Location.Y) < 600.0 ? 1 : 0;	// the drawing's right is world +Y
		Upper += Location.Y > 3400.0 && Location.Y < 4600.0 ? 1 : 0;
	}
	TestTrue(TEXT("The lower floor round the world centre, the upper one 40 m along +Y"), Lower == 4 && Upper == 4);

	// Choosing the upper floor as the import area doesn't move the centre (it would without the option)
	Importer->AddArea(FVector2D(34000, -4000), FVector2D(46000, 4000), EImportAreaKind::Top);
	TestTrue(TEXT("Areas keep the drawing's (0, 0)"), SiteImport::GetDxfOrigin(Importer->GetDrawing(), Importer->GetDrawingSettings()).IsZero());
	if (!TestTrue(TEXT("The upper floor generates"), Importer->Generate(Message))) return false;
	bool bWhereItWas = Importer->GetGeneratedCount() == 4;
	for (AActor* Wall : Importer->GetGeneratedActors()) {
		bWhereItWas &= Wall->GetActorLocation().Y > 3400.0 && Wall->GetActorLocation().Y < 4600.0;
	}
	TestTrue(TEXT("...at its place relative to the lower one"), bWhereItWas);

	// Centring again: the import area's wall lines, not every floor's; the option off
	Importer->CentreDrawingOnWallLayers();
	TestFalse(TEXT("Centring turns the option off"), Importer->GetDrawingSettings().bUseDrawingOrigin);
	TestTrue(TEXT("...centred on the import area's walls"), Importer->GetDrawingSettings().Origin.Equals(FVector2D(40000, 0), 1e-6));
	Importer->SetUseDrawingOrigin(true);
	Importer->SetUseDrawingOrigin(false);
	TestTrue(TEXT("Turning it off centres on the walls"), !Importer->GetDrawingSettings().bUseDrawingOrigin
		&& Importer->GetDrawingSettings().Origin.Equals(FVector2D(40000, 0), 1e-6));

	// Sanitising: with the option the origin is (0, 0), whatever was saved
	FDxfSettings Odd;
	Odd.bUseDrawingOrigin = true;
	Odd.Origin = FVector2D(123, 456);
	Odd.Sanitize();
	TestTrue(TEXT("Sanitised to (0, 0)"), Odd.Origin.IsZero() && Odd.bHasOrigin);

	// A plan kilometres from the drawing's (0, 0), as on a national grid: refused with the option, not placed out there
	FDxfDrawing Far;
	SiteImport::ParseDxf(DxfDocument(DxfViewAt(5000000, 4000000, 10000, 6000)), Far, Error);
	Importer->SetDrawing(MoveTemp(Far), TEXT("Far.dxf"), FString());
	TestTrue(TEXT("The far plan reads (more than 2 km out)"), SiteImport::GetDxfPlanBounds(Importer->GetDrawing(), Importer->GetDrawingSettings()).Min.X > 2000000.0);
	TestTrue(TEXT("Centred on it, it generates"), Importer->Generate(Message));
	const int32 Placed = Importer->GetGeneratedCount();
	Importer->SetUseDrawingOrigin(true);
	TestTrue(TEXT("...its reach from (0, 0) known"), Importer->GetDrawingReachMetres() > 2000.0);
	TestFalse(TEXT("With the drawing's (0, 0): refused"), Importer->Generate(Message));
	TestTrue(TEXT("...naming the option"), Message.Contains(TEXT("Use the drawing's own (0, 0)")));
	TestEqual(TEXT("...keeping the walls there were"), Importer->GetGeneratedCount(), Placed);
	Importer->UpdatePreview(true);
	TestFalse(TEXT("...and the preview says so"), Importer->IsPreviewOk());

	// A plan drawn from its corner at (0, 0): not suggested
	FDxfDrawing Corner;
	SiteImport::ParseDxf(DxfDocument(DxfDoubleRoom(TEXT("A-WALL"), 10000, 6000, 200)), Corner, Error);
	Importer->SetDrawing(MoveTemp(Corner), TEXT("Corner.dxf"), FString());
	TestFalse(TEXT("A new drawing starts without the option"), Importer->GetDrawingSettings().bUseDrawingOrigin);
	TestFalse(TEXT("A corner at (0, 0) isn't a meant origin"), SiteImport::IsDrawingOriginInsideWallLayers(Importer->GetDrawing(), Importer->GetDrawingSettings()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfShapes, "CrowdCrush.SiteImport.Dxf.Shapes", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfShapes::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	// Closed polylines are kept whole as well as their lines: flagged closed, or ending where they start; open ones aren't
	FDxfDrawing Drawing;
	FString Error;
	const FString Entities = DxfPolyline(TEXT("A-FLOR"), { FVector(0, 0, 0), FVector(4000, 0, 0), FVector(4000, 3000, 0), FVector(0, 3000, 0) }, true)
		+ DxfPolyline(TEXT("A-FLOR"), { FVector(0, 0, 0), FVector(1000, 0, 0), FVector(1000, 1000, 0), FVector(0, 1000, 0), FVector(0, 0, 0) }, false)
		+ DxfPolyline(TEXT("A-WALL"), { FVector(0, 0, 0), FVector(5000, 0, 0), FVector(5000, 5000, 0) }, false);
	// The same rectangle in a block, inserted 10 m along X on layer A-FLOR (its lines are on layer 0)
	const FString Blocks = TEXT("0\nBLOCK\n2\nPAD\n10\n0\n20\n0\n")
		+ DxfPolyline(TEXT("0"), { FVector(0, 0, 0), FVector(2000, 0, 0), FVector(2000, 2000, 0), FVector(0, 2000, 0) }, true) + TEXT("0\nENDBLK\n");
	const FString Insert = TEXT("0\nINSERT\n8\nA-FLOR\n2\nPAD\n10\n10000\n20\n0\n");
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities + Insert, 4, Blocks), Drawing, Error))) return false;
	TestEqual(TEXT("Three closed shapes"), Drawing.Shapes.Num(), 3);
	bool bFourCorners = true;
	for (const FDxfShape& Shape : Drawing.Shapes) {
		bFourCorners &= Shape.Points.Num() == 4 && Drawing.Layers[Shape.Layer].Name == TEXT("A-FLOR");
	}
	TestTrue(TEXT("Four corners each (the repeated one dropped), on A-FLOR (the block's on the insert's layer)"), bFourCorners);
	const FDxfLayer* FloorLayer = Drawing.Layers.FindByPredicate([](const FDxfLayer& Layer) { return Layer.Name == TEXT("A-FLOR"); });
	TestTrue(TEXT("Counted on the layer"), FloorLayer && FloorLayer->NumShapes == 3);
	TestTrue(TEXT("The block's shape moved with the insert"), Drawing.Shapes.Last().Points[0].Equals(FVector2D(10000, 0), 1e-6)
		&& Drawing.Shapes.Last().Block != INDEX_NONE);
	TestEqual(TEXT("Their lines are still lines"), Drawing.Segments.Num(), 4 + 4 + 2 + 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportLayerRoles, "CrowdCrush.SiteImport.Dxf.LayerRoles", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportLayerRoles::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	auto RoleOf = [](const TArray<FDxfLayerRole>& Roles, const TCHAR* Layer) {
		const FDxfLayerRole* Found = Roles.FindByPredicate([Layer](const FDxfLayerRole& Role) { return Role.Layer == Layer; });
		return Found ? Found->Role : EDxfLayerRole::Ignore;
	};

	// Guesses: PunggolCoast.dxf's names (objects' roles: CrowdCrush.SiteImport.Dxf.ObjectRoles)
	FDxfDrawing Drawing;
	for (const TCHAR* Name : { TEXT("A-WALL"), TEXT("A-WALL-BARRIER"), TEXT("A-FLOR"), TEXT("A-DOOR"), TEXT("S-SLAB"), TEXT("A-FLOR-OTLN"), TEXT("A-FLOR-CASE") }) {
		Drawing.Layers.Add({ Name, 1, 0 });
	}
	TArray<FDxfLayerRole> Guessed = SiteImport::GuessLayerRoles(Drawing);
	TestEqual(TEXT("One per layer"), Guessed.Num(), 7);
	// The US National CAD Standard's floor outline layers, not its other A-FLOR-... ones (casework)
	TestTrue(TEXT("A-FLOR-OTLN a floor, A-FLOR-CASE not"), RoleOf(Guessed, TEXT("A-FLOR-OTLN")) == EDxfLayerRole::Floors
		&& RoleOf(Guessed, TEXT("A-FLOR-CASE")) == EDxfLayerRole::Ignore);
	TestTrue(TEXT("Walls"), RoleOf(Guessed, TEXT("A-WALL")) == EDxfLayerRole::Walls && RoleOf(Guessed, TEXT("A-WALL-BARRIER")) == EDxfLayerRole::Barriers);
	TestTrue(TEXT("Floors"), RoleOf(Guessed, TEXT("A-FLOR")) == EDxfLayerRole::Floors && RoleOf(Guessed, TEXT("S-SLAB")) == EDxfLayerRole::Floors);
	TestTrue(TEXT("The rest ignored"), RoleOf(Guessed, TEXT("A-DOOR")) == EDxfLayerRole::Ignore);
	// No WALL layer: every layer but the floors' is a wall layer, as before
	FDxfDrawing NoWalls;
	NoWalls.Layers = { { TEXT("0"), 1, 0 }, { TEXT("A-DOOR"), 1, 0 }, { TEXT("A-FLOR"), 1, 0 } };
	Guessed = SiteImport::GuessLayerRoles(NoWalls);
	TestTrue(TEXT("No WALL layer: the others are walls"), RoleOf(Guessed, TEXT("0")) == EDxfLayerRole::Walls
		&& RoleOf(Guessed, TEXT("A-DOOR")) == EDxfLayerRole::Walls && RoleOf(Guessed, TEXT("A-FLOR")) == EDxfLayerRole::Floors);

	// Without roles (an older layout, or code that sets WallLayers): WallLayers say what's a wall, nothing is a floor
	FDxfSettings Old;
	Old.WallLayers = { TEXT("A-STAIR") };
	TestTrue(TEXT("Old: its wall layer"), SiteImport::GetLayerRole(Old, TEXT("a-stair")) == EDxfLayerRole::Walls);
	TestTrue(TEXT("Old: no floors"), SiteImport::GetLayerRole(Old, TEXT("A-FLOR")) == EDxfLayerRole::Ignore);
	// Turned on: the old wall layers stay the walls (not the guessed ones), floors guessed, nothing else changed
	SiteImport::InitLayerRoles(Drawing, Old);
	TestTrue(TEXT("Roles on"), Old.bHasLayerRoles);
	TestTrue(TEXT("The old wall layer is still the only wall layer"), Old.WallLayers == TArray<FString>{ TEXT("A-STAIR") }
		&& SiteImport::GetLayerRole(Old, TEXT("A-WALL")) == EDxfLayerRole::Ignore);
	TestTrue(TEXT("Floors guessed"), SiteImport::GetLayerRole(Old, TEXT("A-FLOR")) == EDxfLayerRole::Floors);
	const FDxfSettings Before = Old;
	SiteImport::InitLayerRoles(Drawing, Old);
	TestTrue(TEXT("Settings with roles are left as they are"), Old == Before);

	// Setting a role keeps WallLayers in step straight away
	SiteImport::SetLayerRole(Old, TEXT("A-WALL"), EDxfLayerRole::Walls);
	SiteImport::SetLayerRole(Old, TEXT("A-STAIR"), EDxfLayerRole::Ignore);
	TestTrue(TEXT("Walls follow the roles"), Old.WallLayers == TArray<FString>{ TEXT("A-WALL") });
	// ...and WallLayers set straight (code from before roles) change the roles
	Old.WallLayers = { TEXT("A-FLOR") };
	Old.Sanitize();
	TestTrue(TEXT("Set straight: that layer is the wall layer"), SiteImport::GetLayerRole(Old, TEXT("A-FLOR")) == EDxfLayerRole::Walls
		&& SiteImport::GetLayerRole(Old, TEXT("A-WALL")) == EDxfLayerRole::Ignore && Old.WallLayers == TArray<FString>{ TEXT("A-FLOR") });

	// Sanitising: one role per layer (case ignored, the last given), none without a name
	FDxfSettings Messy;
	Messy.bHasLayerRoles = true;
	Messy.LayerRoles = { { TEXT("A-WALL"), EDxfLayerRole::Walls }, { TEXT(""), EDxfLayerRole::Walls }, { TEXT("a-wall "), EDxfLayerRole::Floors } };
	Messy.Sanitize();
	TestTrue(TEXT("One role left, the last"), Messy.LayerRoles.Num() == 1 && Messy.LayerRoles[0].Role == EDxfLayerRole::Floors);
	TestTrue(TEXT("...no wall layers"), Messy.WallLayers.IsEmpty());
	SiteImport::SetLayerRole(Messy, TEXT("A-WALL"), EDxfLayerRole::Walls);
	FDxfSettings Unknown = Messy;
	Unknown.LayerRoles[0].Role = EDxfLayerRole(200);
	Unknown.WallLayers.Reset();	// as a newer build's file would have it: that layer isn't a wall layer
	Unknown.Sanitize();
	TestTrue(TEXT("An unknown role value in memory: ignored"), Unknown.LayerRoles[0].Role == EDxfLayerRole::Ignore && Unknown.WallLayers.IsEmpty());
	// A role name the build doesn't know can't be read from JSON at all: why a new role raises the layout version
	FDxfSettings NewerFile;
	AddExpectedError(TEXT("Unable to import"), EAutomationExpectedErrorFlags::Contains, 0);	// the engine logs each level of the failure
	TestFalse(TEXT("An unknown role name in a file: the file isn't read"), FJsonObjectConverter::JsonObjectStringToUStruct(
		TEXT("{\"bHasLayerRoles\":true,\"layerRoles\":[{\"layer\":\"A-X\",\"role\":\"Lifts\"}]}"), &NewerFile));
	FDxfSettings Barriers;
	TestTrue(TEXT("...a new role written by name reads back"), FJsonObjectConverter::JsonObjectStringToUStruct(
		TEXT("{\"bHasLayerRoles\":true,\"layerRoles\":[{\"layer\":\"A-X\",\"role\":\"Barriers\"}]}"), &Barriers)
		&& Barriers.LayerRoles.Num() == 1 && Barriers.LayerRoles[0].Role == EDxfLayerRole::Barriers);
	FDxfSettings NewRoles;
	TestTrue(TEXT("...and 6c-2's"), FJsonObjectConverter::JsonObjectStringToUStruct(
		TEXT("{\"bHasLayerRoles\":true,\"layerRoles\":[{\"layer\":\"A-X\",\"role\":\"Escalators\"},{\"layer\":\"A-Y\",\"role\":\"Gantries\"}]}"), &NewRoles)
		&& NewRoles.LayerRoles.Num() == 2 && NewRoles.LayerRoles[0].Role == EDxfLayerRole::Escalators && NewRoles.LayerRoles[1].Role == EDxfLayerRole::Gantries);

	// Saved and read back as JSON (the layout file); a file from before roles has none
	FString Json;
	TestTrue(TEXT("Writes"), FJsonObjectConverter::UStructToJsonObjectString(Messy, Json));
	TestTrue(TEXT("By name"), Json.Contains(TEXT("\"Walls\"")));
	FDxfSettings Read;
	TestTrue(TEXT("Reads"), FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Read));
	TestTrue(TEXT("Roles back"), Read.bHasLayerRoles && Read.LayerRoles == Messy.LayerRoles && Read.WallLayers == Messy.WallLayers);
	FDxfSettings Older;
	TestTrue(TEXT("An older file reads"), FJsonObjectConverter::JsonObjectStringToUStruct(TEXT("{\"wallLayers\":[\"A-WALL\"]}"), &Older));
	TestTrue(TEXT("...without roles, its walls kept"), !Older.bHasLayerRoles && SiteImport::GetLayerRole(Older, TEXT("A-WALL")) == EDxfLayerRole::Walls);

	// Opened with an older layout's settings: roles from them; a new drawing: guessed
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;
	FDxfDrawing Room;
	FString Error;
	SiteImport::ParseDxf(DxfDocument(DxfDoubleRoom(TEXT("A-WALL"), 10000, 6000, 200) + DxfDoubleRoom(TEXT("A-FLOR"), 10000, 6000, 200)), Room, Error);
	FDxfDrawing RoomCopy = Room;
	Importer->SetDrawing(MoveTemp(Room), TEXT("Room.dxf"), FString());
	TestTrue(TEXT("New drawing: roles guessed"), Importer->GetDrawingSettings().bHasLayerRoles
		&& SiteImport::GetLayerRole(Importer->GetDrawingSettings(), TEXT("A-FLOR")) == EDxfLayerRole::Floors
		&& Importer->GetDrawingSettings().WallLayers == TArray<FString>{ TEXT("A-WALL") });
	FDxfSettings Saved = Importer->GetDrawingSettings();
	Saved.LayerRoles.Reset();
	Saved.bHasLayerRoles = false;
	Saved.WallLayers = { TEXT("A-WALL"), TEXT("A-FLOR") };	// both were wall layers in the older build
	Importer->SetDrawing(MoveTemp(RoomCopy), TEXT("Room.dxf"), FString(), &Saved);
	TestTrue(TEXT("Older layout: its wall layers stay walls"), Importer->GetDrawingSettings().bHasLayerRoles
		&& SiteImport::GetLayerRole(Importer->GetDrawingSettings(), TEXT("A-FLOR")) == EDxfLayerRole::Walls);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportSlabs, "CrowdCrush.SiteImport.Dxf.Slabs", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportSlabs::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FDxfDrawing Drawing;
	FString Error;
	// mm: a rectangle turned 30 degrees, an L (64 m2), a round floor 10 m across (two half circles: bulge 1), a rectangle on
	// a layer that isn't a floor, and one outside the area
	TArray<FVector> Turned;
	for (const FVector2D& Corner : { FVector2D(0, 0), FVector2D(8000, 0), FVector2D(8000, 3000), FVector2D(0, 3000) }) {
		const FVector2D P = Corner.GetRotated(30.0);
		Turned.Emplace(P.X, P.Y, 0.0);
	}
	const FString Entities = DxfPolyline(TEXT("A-FLOR"), Turned, true)
		+ DxfPolyline(TEXT("A-FLOR"), { FVector(20000, 0, 0), FVector(30000, 0, 0), FVector(30000, 4000, 0), FVector(24000, 4000, 0),
			FVector(24000, 10000, 0), FVector(20000, 10000, 0) }, true)
		+ DxfPolyline(TEXT("A-FLOR"), { FVector(60000, 0, 1.0), FVector(70000, 0, 1.0) }, true)
		+ DxfPolyline(TEXT("A-EQPM"), { FVector(40000, 0, 0), FVector(42000, 0, 0), FVector(42000, 2000, 0), FVector(40000, 2000, 0) }, true)
		+ DxfPolyline(TEXT("A-FLOR"), { FVector(90000, 0, 0), FVector(92000, 0, 0), FVector(92000, 2000, 0), FVector(90000, 2000, 0) }, true);
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities), Drawing, Error))) return false;
	FDxfSettings Settings;
	Settings.bUseDrawingOrigin = true;
	SiteImport::InitLayerRoles(Drawing, Settings);
	Settings.KeepArea = FBox2D(FVector2D(-10000, -10000), FVector2D(75000, 20000));
	bool bTooMany = false;
	const TArray<FWallBox> Slabs = SiteImport::BuildSlabsFromDxf(Drawing, Settings, 1000, bTooMany);
	if (!TestFalse(TEXT("Not too many"), bTooMany)) return false;

	const FWallBox* TurnedSlab = Slabs.FindByPredicate([](const FWallBox& Slab) { return Slab.BottomCentre.Y < 10.0; });
	if (!TestNotNull(TEXT("The turned rectangle"), TurnedSlab)) return false;
	TestTrue(TEXT("...one slab its size"), FMath::IsNearlyEqual(TurnedSlab->Size.X, 8.0, 1e-3) && FMath::IsNearlyEqual(TurnedSlab->Size.Y, 3.0, 1e-3));
	// Its long side runs at 30 degrees from the drawing's X (world +Y): yaw 90 - 30
	TestTrue(TEXT("...turned with it"), HasYaw(*TurnedSlab, 60.0));
	const FVector2D Middle = FVector2D(4000, 1500).GetRotated(30.0) / 1000.0;
	TestTrue(TEXT("...where it's drawn"), FVector2D(TurnedSlab->BottomCentre.Y, TurnedSlab->BottomCentre.X).Equals(Middle, 1e-3));
	TestTrue(TEXT("...20 cm thick, on Z = 0"), FMath::IsNearlyEqual(TurnedSlab->Size.Z, SiteImport::SlabThicknessMetres) && TurnedSlab->BottomCentre.Z == 0.0);

	// The world's +Y is the drawing's X: each shape's slabs by where they are along it
	auto Cover = [&Slabs](double MinY, double MaxY, double& OutArea) {
		OutArea = 0.0;
		int32 Count = 0;
		for (const FWallBox& Slab : Slabs) {
			if (Slab.BottomCentre.Y > MinY && Slab.BottomCentre.Y < MaxY) {
				OutArea += Slab.Size.X * Slab.Size.Y;
				++Count;
			}
		}
		return Count;
	};
	double LShapeArea = 0.0, RoundArea = 0.0;
	const int32 LShapeSlabCount = Cover(19.0, 31.0, LShapeArea);
	const int32 RoundSlabCount = Cover(59.0, 71.0, RoundArea);
	TestTrue(TEXT("The L: a few rectangles covering it"), LShapeSlabCount >= 2 && LShapeSlabCount <= 3 && FMath::IsNearlyEqual(LShapeArea, 64.0, 0.5));
	// Filled row by row on 10 cm cells: within a cell's width of the 24-sided outline (77.6 m2) all round
	TestTrue(TEXT("The round floor: rectangles covering it"), RoundSlabCount > 3 && FMath::IsNearlyEqual(RoundArea, 77.6, 1.6));
	TestEqual(TEXT("Not the equipment, nor the one outside the area"), Slabs.Num(), 1 + LShapeSlabCount + RoundSlabCount);

	SiteImport::BuildSlabsFromDxf(Drawing, Settings, 1, bTooMany);
	TestTrue(TEXT("Over the most: says so"), bTooMany);

	// Without Floors layers: none
	FDxfSettings NoFloors = Settings;
	SiteImport::SetLayerRole(NoFloors, TEXT("A-FLOR"), EDxfLayerRole::Ignore);
	TestEqual(TEXT("No Floors layer: no slabs"), SiteImport::BuildSlabsFromDxf(Drawing, NoFloors, 100, bTooMany).Num(), 0);

	// Under walls: the box round them, in the frame of the longest
	TArray<FWallBox> Walls;
	for (const double Y : { -3.0, 3.0 }) {
		FWallBox Wall;
		Wall.BottomCentre = FVector(0.0, Y, 0.0);
		Wall.Size = FVector(10.0, 0.2, 3.0);
		Walls.Add(Wall);
	}
	const FWallBox SlabUnderWalls = SiteImport::MakeSlabUnderWalls(Walls);
	TestTrue(TEXT("Under the walls"), SlabUnderWalls.BottomCentre.Equals(FVector::ZeroVector, 1e-6) && FMath::IsNearlyEqual(SlabUnderWalls.Size.X, 10.0, 1e-6)
		&& FMath::IsNearlyEqual(SlabUnderWalls.Size.Y, 6.2, 1e-6) && FMath::IsNearlyEqual(SlabUnderWalls.Size.Z, SiteImport::SlabThicknessMetres));
	return true;
}

namespace CrowdCrushTests {
	/** A BLOCK definition (base point at 0, 0) holding the entities given as group lines */
	FString DxfBlock(const TCHAR* Name, const FString& Entities) {
		return FString::Printf(TEXT("0\nBLOCK\n8\n0\n2\n%s\n70\n0\n10\n0\n20\n0\n"), Name) + Entities + TEXT("0\nENDBLK\n8\n0\n");
	}

	/** An INSERT of the block at (X, Y), turned RotationDegrees; Extra: more group lines (an array's 70/71/44/45) */
	FString DxfInsert(const TCHAR* Layer, const TCHAR* Block, double X, double Y, double RotationDegrees = 0.0, const FString& Extra = FString()) {
		return FString::Printf(TEXT("0\nINSERT\n8\n%s\n2\n%s\n10\n%.6f\n20\n%.6f\n50\n%.6f\n"), Layer, Block, X, Y, RotationDegrees) + Extra;
	}

	FString DxfCircle(const TCHAR* Layer, double X, double Y, double Radius) {
		return FString::Printf(TEXT("0\nCIRCLE\n8\n%s\n10\n%.6f\n20\n%.6f\n40\n%.6f\n"), Layer, X, Y, Radius);
	}

	/** A closed rectangle from (X0, Y0) to (X1, Y1) */
	FString DxfRectangle(const TCHAR* Layer, double X0, double Y0, double X1, double Y1) {
		return DxfPolyline(Layer, { FVector(X0, Y0, 0), FVector(X1, Y0, 0), FVector(X1, Y1, 0), FVector(X0, Y1, 0) }, true);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfInserts, "CrowdCrush.SiteImport.Dxf.Inserts", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfInserts::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	// A round column (a circle on layer 0), a gantry (two cabinets, 1.5 x 1.6 m in all), two columns side by side in one block
	const FString Blocks = DxfBlock(TEXT("COL"), DxfCircle(TEXT("0"), 0, 0, 450))
		+ DxfBlock(TEXT("GATE"), DxfRectangle(TEXT("0"), 0, 0, 1500, 300) + DxfRectangle(TEXT("0"), 0, 1300, 1500, 1600))
		+ DxfBlock(TEXT("PAIRCOL"), DxfInsert(TEXT("0"), TEXT("COL"), 0, 0) + DxfInsert(TEXT("0"), TEXT("COL"), 2000, 0));
	const FString Entities = DxfInsert(TEXT("A-COLS"), TEXT("COL"), 10000, 0)
		+ DxfInsert(TEXT("A-GANTRY"), TEXT("GATE"), 0, 5000, 90.0)
		+ DxfInsert(TEXT("A-COLS"), TEXT("COL"), 0, 20000, 0.0, TEXT("70\n2\n44\n5000\n"))
		+ DxfInsert(TEXT("A-COLS"), TEXT("PAIRCOL"), 0, 40000)
		+ DxfCircle(TEXT("A-COLS"), 30000, 0, 300);
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities, 4, Blocks), Drawing, Error))) return false;

	// One per model-space insert, each array cell its own, a nested block inside one counted with it
	if (!TestEqual(TEXT("Five inserts"), Drawing.Inserts.Num(), 5)) return false;
	auto BlockName = [&Drawing](const FDxfInsert& Insert) { return Drawing.Blocks.IsValidIndex(Insert.Block) ? Drawing.Blocks[Insert.Block].Name : FString(); };
	auto LayerName = [&Drawing](int32 Layer) { return Drawing.Layers.IsValidIndex(Layer) ? Drawing.Layers[Layer].Name : FString(); };
	const FDxfInsert& Column = Drawing.Inserts[0];
	TestTrue(TEXT("A column: its block and layer"), BlockName(Column) == TEXT("COL") && LayerName(Column.Layer) == TEXT("A-COLS"));
	TestTrue(TEXT("...centred where inserted, as wide as the circle"), Column.Centre.Equals(FVector2D(10000, 0), 1e-6) && Column.Size.Equals(FVector2D(900, 900), 1e-6));
	const FDxfInsert& Gate = Drawing.Inserts[1];
	// Turned a quarter: its X along the drawing's +Y; its box's middle (750, 800) turned to (-800, 750)
	TestTrue(TEXT("A turned gantry: its rotation"), BlockName(Gate) == TEXT("GATE") && FMath::IsNearlyEqual(Gate.RotationDegrees, 90.0, 1e-6));
	TestTrue(TEXT("...its size along its own axes"), Gate.Size.Equals(FVector2D(1500, 1600), 1e-6));
	TestTrue(TEXT("...its middle"), Gate.Centre.Equals(FVector2D(-800, 5750), 1e-6));
	TestTrue(TEXT("An array: a cell each"), Drawing.Inserts[2].Centre.Equals(FVector2D(0, 20000), 1e-6) && Drawing.Inserts[3].Centre.Equals(FVector2D(5000, 20000), 1e-6));
	TestTrue(TEXT("Nested: one insert round both"), BlockName(Drawing.Inserts[4]) == TEXT("PAIRCOL") && Drawing.Inserts[4].Size.Equals(FVector2D(2900, 900), 1e-6)
		&& Drawing.Inserts[4].Centre.Equals(FVector2D(1000, 40000), 1e-6));
	const FDxfLayer* Cols = Drawing.Layers.FindByPredicate([](const FDxfLayer& Layer) { return Layer.Name == TEXT("A-COLS"); });
	TestTrue(TEXT("Inserts counted on their layer"), Cols && Cols->NumInserts == 4);

	// Shapes know the insert that drew them; a circle is a closed 24-cornered shape
	int32 InsertShapes = 0;
	const FDxfShape* Loose = nullptr;
	for (const FDxfShape& Shape : Drawing.Shapes) {
		InsertShapes += Shape.Insert != INDEX_NONE ? 1 : 0;
		Loose = Shape.Insert == INDEX_NONE ? &Shape : Loose;
	}
	TestEqual(TEXT("Shapes of inserts point to them (1 + 2 + 2 + 2)"), InsertShapes, 7);
	TestTrue(TEXT("A circle in model space: a shape of its own"), Loose && Loose->Points.Num() == SiteImport::CircleCorners
		&& FMath::IsNearlyEqual(FVector2D::Distance(Loose->Points[0], FVector2D(30000, 0)), 300.0, 1e-6));
	TestTrue(TEXT("...and lines"), Drawing.Layers.ContainsByPredicate([](const FDxfLayer& Layer) { return Layer.Name == TEXT("A-COLS") && Layer.NumSegments >= 24 * 6; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportObjectRoles, "CrowdCrush.SiteImport.Dxf.ObjectRoles", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportObjectRoles::RunTest(const FString& Parameters) {
	auto RoleOf = [](const TArray<FDxfLayerRole>& Roles, const TCHAR* Layer) {
		const FDxfLayerRole* Found = Roles.FindByPredicate([Layer](const FDxfLayerRole& Role) { return Role.Layer == Layer; });
		return Found ? Found->Role : EDxfLayerRole::Ignore;
	};
	// PunggolCoast.dxf's layers and a few more; X-STRUCT's lines are all a column block's, MIXED's only a few
	FDxfDrawing Drawing;
	for (const TCHAR* Name : { TEXT("A-WALL"), TEXT("A-WALL-BARRIER"), TEXT("A-COLS"), TEXT("A-EQPM"), TEXT("A-FLOR"), TEXT("S-COL"), TEXT("A-HANDRAIL"),
		TEXT("A-PSD"), TEXT("S-RAIL-TRACK"), TEXT("COLOUR-FILL"), TEXT("X-STRUCT"), TEXT("MIXED") }) {
		Drawing.Layers.Add({ Name, 10, 0, 0 });
	}
	Drawing.Blocks.Add({ TEXT("COLUMN_A"), 4, 12 });
	const int32 Structure = Drawing.Layers.Num() - 2;
	for (int32 Index = 0; Index < 10; ++Index) {
		Drawing.Segments.Add({ FVector2D(Index, 0), FVector2D(Index, 1), Structure, 1.0, 0 });
	}
	for (int32 Index = 0; Index < 2; ++Index) {
		Drawing.Segments.Add({ FVector2D(Index, 0), FVector2D(Index, 1), Structure + 1, 1.0, 0 });
	}
	const TArray<FDxfLayerRole> Guessed = SiteImport::GuessLayerRoles(Drawing);
	TestTrue(TEXT("A-WALL-BARRIER: barriers, not walls"), RoleOf(Guessed, TEXT("A-WALL-BARRIER")) == EDxfLayerRole::Barriers
		&& RoleOf(Guessed, TEXT("A-WALL")) == EDxfLayerRole::Walls);
	TestTrue(TEXT("Handrails and screen doors: barriers"), RoleOf(Guessed, TEXT("A-HANDRAIL")) == EDxfLayerRole::Barriers
		&& RoleOf(Guessed, TEXT("A-PSD")) == EDxfLayerRole::Barriers);
	TestTrue(TEXT("Columns: pillars"), RoleOf(Guessed, TEXT("A-COLS")) == EDxfLayerRole::Pillars && RoleOf(Guessed, TEXT("S-COL")) == EDxfLayerRole::Pillars);
	TestTrue(TEXT("Equipment: boxes"), RoleOf(Guessed, TEXT("A-EQPM")) == EDxfLayerRole::Boxes);
	TestTrue(TEXT("Floors still floors"), RoleOf(Guessed, TEXT("A-FLOR")) == EDxfLayerRole::Floors);
	TestTrue(TEXT("Not a track's rails nor COL inside a word"), RoleOf(Guessed, TEXT("S-RAIL-TRACK")) == EDxfLayerRole::Ignore
		&& RoleOf(Guessed, TEXT("COLOUR-FILL")) == EDxfLayerRole::Ignore);
	TestTrue(TEXT("A layer drawn by column blocks: pillars; a few of them: not"), RoleOf(Guessed, TEXT("X-STRUCT")) == EDxfLayerRole::Pillars
		&& RoleOf(Guessed, TEXT("MIXED")) == EDxfLayerRole::Ignore);
	TestEqual(TEXT("Names"), FString(SiteImport::GetLayerRoleName(EDxfLayerRole::Pillars)), FString(TEXT("Pillars")));

	// No WALL layer: the object and floor layers keep their roles, the rest are walls
	FDxfDrawing NoWalls;
	NoWalls.Layers = { { TEXT("0"), 1, 0, 0 }, { TEXT("A-COLS"), 1, 0, 0 }, { TEXT("A-FLOR"), 1, 0, 0 } };
	const TArray<FDxfLayerRole> NoWallGuess = SiteImport::GuessLayerRoles(NoWalls);
	TestTrue(TEXT("No WALL layer: the others are walls"), RoleOf(NoWallGuess, TEXT("0")) == EDxfLayerRole::Walls
		&& RoleOf(NoWallGuess, TEXT("A-COLS")) == EDxfLayerRole::Pillars && RoleOf(NoWallGuess, TEXT("A-FLOR")) == EDxfLayerRole::Floors);

	// An older layout's wall layers stay walls, A-WALL-BARRIER too; the other layers get the new guesses
	FDxfSettings Old;
	Old.WallLayers = { TEXT("A-WALL"), TEXT("A-WALL-BARRIER") };
	SiteImport::InitLayerRoles(Drawing, Old);
	TestTrue(TEXT("Old: its wall layers stay walls"), SiteImport::GetLayerRole(Old, TEXT("A-WALL-BARRIER")) == EDxfLayerRole::Walls);
	TestTrue(TEXT("Old: the others guessed"), SiteImport::GetLayerRole(Old, TEXT("A-COLS")) == EDxfLayerRole::Pillars
		&& SiteImport::GetLayerRole(Old, TEXT("A-EQPM")) == EDxfLayerRole::Boxes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportObjects, "CrowdCrush.SiteImport.Dxf.Objects", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportObjects::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	// mm, about the drawing's (0, 0): a barrier drawn as a thin rectangle, a box and a turned kiosk, a round and a square
	// column block, and a round column drawn as a circle
	// Then: a column block drawn on A-COLS but inserted on layer 0, a block of two columns, a dot too small to read, and a
	// plan inserted as one block (mostly walls, with a box drawn on A-EQPM in it)
	const FString Blocks = DxfBlock(TEXT("KIOSK"), DxfRectangle(TEXT("0"), -500, -300, 500, 300))
		+ DxfBlock(TEXT("COL"), DxfCircle(TEXT("0"), 0, 0, 450))
		+ DxfBlock(TEXT("SQCOL"), DxfRectangle(TEXT("0"), -300, -300, 300, 300))
		+ DxfBlock(TEXT("SCOL"), DxfCircle(TEXT("A-COLS"), 0, 0, 450))
		+ DxfBlock(TEXT("PAIRCOL"), DxfInsert(TEXT("0"), TEXT("COL"), 0, 0) + DxfInsert(TEXT("0"), TEXT("COL"), 2000, 0))
		+ DxfBlock(TEXT("PLAN"), DxfRectangle(TEXT("A-EQPM"), -500, -500, 500, 500) + DxfLine(TEXT("A-WALL"), -3000, 3000, 3000, 3000)
			+ DxfLine(TEXT("A-WALL"), -3000, 3500, 3000, 3500) + DxfLine(TEXT("A-WALL"), -3000, 4000, 3000, 4000) + DxfLine(TEXT("A-WALL"), -3000, 4500, 3000, 4500)
			+ DxfLine(TEXT("A-WALL"), -3000, 5000, 3000, 5000));
	const FString Entities = DxfRectangle(TEXT("A-WALL-BARRIER"), 0, 0, 8000, 100)
		+ DxfRectangle(TEXT("A-EQPM"), 20000, 0, 22000, 1000)
		+ DxfInsert(TEXT("A-EQPM"), TEXT("KIOSK"), 30000, 0, 30.0)
		+ DxfInsert(TEXT("A-COLS"), TEXT("COL"), 40000, 0)
		+ DxfInsert(TEXT("A-COLS"), TEXT("SQCOL"), 45000, 0)
		+ DxfCircle(TEXT("A-COLS"), 50000, 0, 800)
		+ DxfLine(TEXT("A-WALL"), 0, 10000, 60000, 10000)
		+ DxfInsert(TEXT("0"), TEXT("SCOL"), 60000, 0)
		+ DxfInsert(TEXT("A-COLS"), TEXT("PAIRCOL"), 70000, 0)
		+ DxfCircle(TEXT("A-COLS"), 80000, 0, 10)
		+ DxfInsert(TEXT("0"), TEXT("PLAN"), 90000, -20000);
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities, 4, Blocks), Drawing, Error))) return false;
	FDxfSettings Settings;
	Settings.bUseDrawingOrigin = true;
	SiteImport::InitLayerRoles(Drawing, Settings);
	FDxfObjectsResult Built = SiteImport::BuildObjectsFromDxf(Drawing, Settings, 5.8);
	if (!TestTrue(TEXT("Built"), !Built.bTooMany && !Built.bTooDense)) return false;
	auto Find = [&Built](EDxfLayerRole Role, double WorldY) {
		return Built.Objects.FindByPredicate([Role, WorldY](const FDxfObject& Object) {
			return Object.Role == Role && FMath::IsNearlyEqual(Object.Box.BottomCentre.Y, WorldY, 0.01);
		});
	};
	TestEqual(TEXT("Ten objects"), Built.Objects.Num(), 10);
	TestTrue(TEXT("A column block on layer 0, drawn on A-COLS: a pillar"), Find(EDxfLayerRole::Pillars, 60.0) && Find(EDxfLayerRole::Pillars, 60.0)->bRound);
	TestTrue(TEXT("A block of two columns: a pillar each"), Find(EDxfLayerRole::Pillars, 70.0) && Find(EDxfLayerRole::Pillars, 72.0)
		&& FMath::IsNearlyEqual(Find(EDxfLayerRole::Pillars, 72.0)->Box.Size.X, 0.9, 1e-3));
	TestFalse(TEXT("A 2 cm dot isn't read"), Find(EDxfLayerRole::Pillars, 80.0) != nullptr);
	TestTrue(TEXT("A box inside a plan inserted as one block"), Find(EDxfLayerRole::Boxes, 90.0) && Find(EDxfLayerRole::Boxes, 90.0)->Box.Size.Equals(FVector(1.0, 1.0, 1.0), 1e-3));
	// The world's X is the drawing's up, its Y the drawing's right
	const FDxfObject* Barrier = Find(EDxfLayerRole::Barriers, 4.0);
	if (!TestNotNull(TEXT("The barrier"), Barrier)) return false;
	TestTrue(TEXT("...one, as long and thick as drawn, 1.2 m high"), Barrier->Box.Size.Equals(FVector(8.0, 0.1, 1.2), 1e-3)
		&& Barrier->Box.BottomCentre.Equals(FVector(0.05, 4.0, 0.0), 1e-3) && HasYaw(Barrier->Box, 90.0));
	const FDxfObject* Box = Find(EDxfLayerRole::Boxes, 21.0);
	TestTrue(TEXT("A box: its rectangle, 1 m high"), Box && Box->Box.Size.Equals(FVector(2.0, 1.0, 1.0), 1e-3) && Box->Box.BottomCentre.Equals(FVector(0.5, 21.0, 0.0), 1e-3));
	const FDxfObject* Kiosk = Find(EDxfLayerRole::Boxes, 30.0);
	TestTrue(TEXT("A box from a block, turned with it"), Kiosk && Kiosk->Box.Size.Equals(FVector(1.0, 0.6, 1.0), 1e-3) && HasYaw(Kiosk->Box, 60.0));
	const FDxfObject* Round = Find(EDxfLayerRole::Pillars, 40.0);
	TestTrue(TEXT("A round column block: a pillar 0.9 m across, as high as asked"), Round && Round->bRound
		&& Round->Box.Size.Equals(FVector(0.9, 0.9, 5.8), 1e-3) && Round->Box.BottomCentre.Equals(FVector(0.0, 40.0, 0.0), 1e-3));
	const FDxfObject* Square = Find(EDxfLayerRole::Pillars, 45.0);
	TestTrue(TEXT("A square column: a box"), Square && !Square->bRound && Square->Box.Size.Equals(FVector(0.6, 0.6, 5.8), 1e-3));
	TestEqual(TEXT("...placed as a Box"), FString(USiteImportSubsystem::GetObjectTypeName(USiteImportSubsystem::GetObjectKind(*Square))), FString(TEXT("Box")));
	const FDxfObject* Circle = Find(EDxfLayerRole::Pillars, 50.0);
	TestTrue(TEXT("A circle: a pillar 1.6 m across"), Circle && Circle->bRound && FMath::IsNearlyEqual(Circle->Box.Size.X, 1.6, 1e-3)
		&& FMath::IsNearlyEqual(Circle->Box.Size.Y, 1.6, 1e-3));
	TestEqual(TEXT("...placed as a Pillar"), FString(Circle ? USiteImportSubsystem::GetObjectTypeName(USiteImportSubsystem::GetObjectKind(*Circle)) : TEXT("")), FString(TEXT("Pillar")));
	TestFalse(TEXT("The wall layer gives no object"), Built.Objects.ContainsByPredicate([](const FDxfObject& Object) { return Object.Box.BottomCentre.X > 5.0; }));
	// On the first floor whose box holds it: two floors over the same columns don't both get them
	FImportArea First, Second;
	First.Kind = Second.Kind = EImportAreaKind::Top;
	First.Box = FBox2D(FVector2D(35000, -5000), FVector2D(52000, 5000));
	Second.Box = FBox2D(FVector2D(38000, -5000), FVector2D(60000, 5000));
	const TArray<FImportArea> Overlapping = { First, Second };
	// Pillars only: barriers follow the keep area, as walls do
	auto CountOnFloor = [&](int32 Floor) {
		const FDxfObjectsResult OnFloor = SiteImport::BuildObjectsFromDxf(Drawing, Settings, 4.5, SiteImport::MaxObjectsPerFloor, SiteImport::MinObjectSizeMetres,
			[&](const FVector2D& Centre) { return SiteImport::FindFloorAt(Centre, Overlapping) == Floor; });
		return int32(Algo::CountIf(OnFloor.Objects, [](const FDxfObject& Object) { return Object.Role == EDxfLayerRole::Pillars; }));
	};
	TestTrue(TEXT("Overlapping floors: each column on one"), CountOnFloor(0) == 3 && CountOnFloor(1) == 1);

	// Heights set; an excluded block left out; only what's in the keep area; the most
	FDxfSettings Changed = Settings;
	Changed.BarrierHeight = 2.2;
	Changed.BoxHeight = 3.0;
	Changed.ExcludedBlocks = { TEXT("kiosk") };
	Built = SiteImport::BuildObjectsFromDxf(Drawing, Changed, 4.5);
	TestTrue(TEXT("Barrier height"), Find(EDxfLayerRole::Barriers, 4.0) && FMath::IsNearlyEqual(Find(EDxfLayerRole::Barriers, 4.0)->Box.Size.Z, 2.2));
	TestTrue(TEXT("Box height"), Find(EDxfLayerRole::Boxes, 21.0) && FMath::IsNearlyEqual(Find(EDxfLayerRole::Boxes, 21.0)->Box.Size.Z, 3.0));
	TestTrue(TEXT("Excluded block left out"), Built.Objects.Num() == 9 && !Find(EDxfLayerRole::Boxes, 30.0));
	Changed.KeepArea = FBox2D(FVector2D(35000, -5000), FVector2D(42000, 5000));
	Built = SiteImport::BuildObjectsFromDxf(Drawing, Changed, 4.5);
	TestTrue(TEXT("Keep area: only the column in it"), Built.Objects.Num() == 1 && Find(EDxfLayerRole::Pillars, 40.0));
	TestTrue(TEXT("Over the most: says so"), SiteImport::BuildObjectsFromDxf(Drawing, Settings, 4.5, 2).bTooMany);
	FDxfSettings NoRoles;
	NoRoles.WallLayers = { TEXT("A-WALL") };
	NoRoles.bUseDrawingOrigin = true;
	TestEqual(TEXT("Without layer roles: none"), SiteImport::BuildObjectsFromDxf(Drawing, NoRoles, 4.5).Objects.Num(), 0);

	// Pillars reach the next floor's slab; the top floor's (and no areas') are as tall as set
	TArray<FImportArea> Areas;
	for (const double Height : { 0.0, 6.0, 3.0 }) {
		FImportArea& Area = Areas.AddDefaulted_GetRef();
		Area.Kind = EImportAreaKind::Top;
		Area.FloorHeight = Height;
	}
	Areas.AddDefaulted_GetRef().Kind = EImportAreaKind::Side;
	Areas.Last().FloorHeight = 1.0;
	TestEqual(TEXT("Platform: up to the 3 m floor's slab"), SiteImport::GetPillarHeight(Areas, 0, 4.5), 2.8, 1e-9);
	TestEqual(TEXT("3 m: up to the 6 m floor's"), SiteImport::GetPillarHeight(Areas, 2, 4.5), 2.8, 1e-9);
	TestEqual(TEXT("Top floor: as set"), SiteImport::GetPillarHeight(Areas, 1, 4.5), 4.5, 1e-9);
	TestEqual(TEXT("No areas: as set"), SiteImport::GetPillarHeight(Areas, INDEX_NONE, 4.5), 4.5, 1e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportPlaceObjects, "CrowdCrush.SiteImport.Objects", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportPlaceObjects::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)
		|| !TestNotNull(TEXT("Site import exists"), Importer)) return false;
	SettleUndo(*UndoRedoSystem);

	// A 10 x 6 m room round the drawing's (0, 0) with a barrier, a box and a round column in it
	const FString Entities = DxfViewAt(-5000, -3000, 10000, 6000) + DxfRectangle(TEXT("A-WALL-BARRIER"), -3000, 0, 3000, 100)
		+ DxfRectangle(TEXT("A-EQPM"), 2000, -2000, 3000, -1000) + DxfInsert(TEXT("A-COLS"), TEXT("COL"), -2000, -1500);
	FDxfDrawing Drawing;
	FString Error, Message;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities, 4, DxfBlock(TEXT("COL"), DxfCircle(TEXT("0"), 0, 0, 450))), Drawing, Error))) return false;
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Objects.dxf"), FString());
	Importer->SetUseDrawingOrigin(true);
	Importer->UpdatePreview(true);
	if (!TestTrue(TEXT("Builds"), Importer->IsPreviewOk())) return false;
	TestTrue(TEXT("4 walls and 3 objects"), Importer->GetPreviewWallCount() == 4 && Importer->GetPreviewObjectCount() == 3);
	TestEqual(TEXT("Counted by kind"), Importer->GetPreviewCountsText(), FString(TEXT("4 walls, 1 barrier, 1 pillar and 1 box")));
	TestTrue(TEXT("Outlines for each"), Importer->GetPreviewObjectCorners().Num() == 12 && Importer->GetPreviewObjectOverviewCorners().Num() == 12);
	TestTrue(TEXT("...in the floor's description"), USiteImportSubsystem::DescribeFloor(Importer->GetPreviewFloors()[0]).Contains(TEXT("4 walls, 1 barrier, 1 pillar, 1 box")));

	// Placed as the layout's own Barrier, Pillar and Box, generated, at their sizes
	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	TestTrue(TEXT("...saying so"), Message.StartsWith(TEXT("Placed 4 walls, 1 barrier, 1 pillar and 1 box ")));
	TestEqual(TEXT("All generated"), Importer->GetGeneratedCount(), 7);
	auto CountOfType = [&](const TCHAR* Type, const FVector& Size) {
		int32 Count = 0;
		for (AActor* Actor : Importer->GetGeneratedActors()) {
			const bool bType = Layout->GetObjects()[Layout->FindObject(Actor)].TypeIndex == Layout->FindObjectType(Type);
			Count += bType && ULayoutEditorSystem::GetBlockSize(*CastChecked<AStaticMeshActor>(Actor)).Equals(Size, 1e-3) ? 1 : 0;
		}
		return Count;
	};
	TestEqual(TEXT("A 6 m barrier, 1.2 m high"), CountOfType(TEXT("Barrier"), FVector(6.0, 0.1, 1.2)), 1);
	TestEqual(TEXT("A pillar 0.9 m across, as tall as the top floor's"), CountOfType(TEXT("Pillar"), FVector(0.9, 0.9, 4.5)), 1);
	TestEqual(TEXT("A 1 m box"), CountOfType(TEXT("Box"), FVector(1.0, 1.0, 1.0)), 1);

	// One Ctrl+Z for walls and objects, redo makes them generated again, Clear takes them all
	SettleUndo(*UndoRedoSystem);
	TestTrue(TEXT("Undone"), UndoRedoSystem->Undo().bApplied);
	TestEqual(TEXT("...all gone"), Layout->GetPlacedObjectCount(), 0);
	TestTrue(TEXT("Redone"), UndoRedoSystem->Redo().bApplied);
	TestEqual(TEXT("...back, generated"), Importer->GetGeneratedCount(), 7);
	TestEqual(TEXT("Cleared"), Importer->ClearGenerated(), 7);
	TestEqual(TEXT("...nothing left"), Layout->GetPlacedObjectCount(), 0);

	// A floor with a column but no wall lines in it: built, just the pillar
	Importer->AddArea(FVector2D(-2600, -2100), FVector2D(-1400, -900), EImportAreaKind::Top, TEXT("Column"));
	Importer->UpdatePreview(true);
	TestTrue(TEXT("A floor of objects only builds"), Importer->IsPreviewOk() && Importer->GetPreviewWallCount() == 0 && Importer->GetPreviewObjectCount() == 1);
	TestTrue(TEXT("...and places"), Importer->Generate(Message) && Message.StartsWith(TEXT("Placed 1 pillar ")) && Importer->GetGeneratedCount() == 1);
	// A floor with neither: refused, saying there are no walls
	Importer->ClearAreas();
	Importer->AddArea(FVector2D(-4500, 1000), FVector2D(-3500, 2000), EImportAreaKind::Top, TEXT("Empty"));
	Importer->UpdatePreview(true);
	TestTrue(TEXT("A floor with nothing: refused"), !Importer->IsPreviewOk() && Importer->GetPreviewMessage().Contains(TEXT("No wall")));
	return true;
}

namespace CrowdCrushTests {
	/** A TEXT on a layer, turned RotationDegrees */
	FString DxfLayerText(const TCHAR* Layer, double X, double Y, const TCHAR* Text, double RotationDegrees = 0.0) {
		return FString::Printf(TEXT("0\nTEXT\n8\n%s\n10\n%.3f\n20\n%.3f\n40\n300\n50\n%.3f\n1\n%s\n"), Layer, X, Y, RotationDegrees, Text);
	}

	/** PunggolCoast.dxf's gantry blocks (mm): two 0.45 x 1.5 m cabinets either side of a 1 m (1.5 m) passage along the block's Y */
	FString PunggolGantryBlocks() {
		return DxfBlock(TEXT("GANTRY_1500x1000"), DxfRectangle(TEXT("0"), -950, -750, -500, 750) + DxfRectangle(TEXT("0"), 500, -750, 950, 750)
				+ DxfLine(TEXT("0"), 0, -750, 0, 750) + DxfLine(TEXT("0"), -500, -200, 500, -200))
			+ DxfBlock(TEXT("GANTRY_1500x1500"), DxfRectangle(TEXT("0"), -1200, -750, -750, 750) + DxfRectangle(TEXT("0"), 750, -750, 1200, 750)
				+ DxfLine(TEXT("0"), 0, -750, 0, 750) + DxfLine(TEXT("0"), -750, -200, 750, -200));
	}

	/** Its own X points Yaw (degrees), a way and not only a line */
	bool HasDirectedYaw(const FWallBox& Box, double Yaw) {
		return FMath::IsNearlyZero(FRotator::NormalizeAxis(Box.Yaw - Yaw), 0.01);
	}

	/** A box on world axes (metres) */
	FWallBox MakeWorldBox(const FVector& BottomCentre, const FVector& Size, double Yaw = 0.0) {
		FWallBox Box;
		Box.BottomCentre = BottomCentre;
		Box.Size = Size;
		Box.Yaw = Yaw;
		return Box;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportGantriesEscalators, "CrowdCrush.SiteImport.Dxf.GantriesAndEscalators", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportGantriesEscalators::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	auto RoleOf = [](const TArray<FDxfLayerRole>& Roles, const TCHAR* Layer) {
		const FDxfLayerRole* Found = Roles.FindByPredicate([Layer](const FDxfLayerRole& Role) { return Role.Layer == Layer; });
		return Found ? Found->Role : EDxfLayerRole::Ignore;
	};
	// Roles: by layer name, and a layer drawn by gantry blocks
	{
		FDxfDrawing Names;
		for (const TCHAR* Name : { TEXT("A-WALL"), TEXT("A-GANTRY"), TEXT("A-FARE"), TEXT("A-ESCL"), TEXT("A-ESC"), TEXT("ESCALATOR-1"), TEXT("A-ESCAPE"),
			TEXT("DESC-NOTES"), TEXT("A-EQPM-FARE"), TEXT("WELFARE-RM"), TEXT("X-GATES") }) {
			Names.Layers.Add({ Name, 10, 0, 0 });
		}
		Names.Blocks.Add({ TEXT("FAREGATE_A"), 2, 10 });
		for (int32 Index = 0; Index < 10; ++Index) {
			Names.Segments.Add({ FVector2D(Index, 0), FVector2D(Index, 1), Names.Layers.Num() - 1, 1.0, 0 });
		}
		const TArray<FDxfLayerRole> Guessed = SiteImport::GuessLayerRoles(Names);
		TestTrue(TEXT("Gantry and fare layers: gantries"), RoleOf(Guessed, TEXT("A-GANTRY")) == EDxfLayerRole::Gantries && RoleOf(Guessed, TEXT("A-FARE")) == EDxfLayerRole::Gantries);
		TestTrue(TEXT("Escalator layers: escalators"), RoleOf(Guessed, TEXT("A-ESCL")) == EDxfLayerRole::Escalators && RoleOf(Guessed, TEXT("A-ESC")) == EDxfLayerRole::Escalators
			&& RoleOf(Guessed, TEXT("ESCALATOR-1")) == EDxfLayerRole::Escalators);
		TestTrue(TEXT("Not ESC inside a word"), RoleOf(Guessed, TEXT("A-ESCAPE")) == EDxfLayerRole::Ignore && RoleOf(Guessed, TEXT("DESC-NOTES")) == EDxfLayerRole::Ignore);
		TestTrue(TEXT("Equipment named for fares: boxes; FARE inside a word: not gantries"), RoleOf(Guessed, TEXT("A-EQPM-FARE")) == EDxfLayerRole::Boxes
			&& RoleOf(Guessed, TEXT("WELFARE-RM")) == EDxfLayerRole::Ignore);
		TestTrue(TEXT("A layer drawn by fare gate blocks: gantries"), RoleOf(Guessed, TEXT("X-GATES")) == EDxfLayerRole::Gantries);
		TestEqual(TEXT("Names"), FString(SiteImport::GetLayerRoleName(EDxfLayerRole::Escalators)), FString(TEXT("Escalators")));
	}

	// Texts keep their layer and their way
	const FString MText = TEXT("0\nMTEXT\n8\nA-ANNO\n10\n0\n20\n0\n40\n300\n11\n0\n21\n1\n1\nUP\n");
	// Gantries as PunggolCoast.dxf has them, one mirrored; escalators: a rectangle with ESC DN beside it, a narrow one
	// with UP beside it (a DN text too far away), one too short, and a block
	const FString Blocks = PunggolGantryBlocks() + DxfBlock(TEXT("ESC_BLK"), DxfRectangle(TEXT("0"), 0, 0, 10500, 2000))
		+ DxfBlock(TEXT("BANK3"), DxfRectangle(TEXT("0"), -1925, -750, -1475, 750) + DxfRectangle(TEXT("0"), -475, -750, -25, 750)
			+ DxfRectangle(TEXT("0"), 975, -750, 1425, 750))
		+ DxfBlock(TEXT("READER"), DxfRectangle(TEXT("0"), -150, -150, 150, 150))
		// Cabinets with a panel drawn inside each; cabinets drawn as lines, only the paddles closed shapes
		+ DxfBlock(TEXT("PANELLED"), DxfRectangle(TEXT("0"), -950, -750, -500, 750) + DxfRectangle(TEXT("0"), 500, -750, 950, 750)
			+ DxfRectangle(TEXT("0"), -900, -700, -550, 700) + DxfRectangle(TEXT("0"), 550, -700, 900, 700))
		+ DxfBlock(TEXT("PADDLES"), DxfLine(TEXT("0"), -950, -750, -950, 750) + DxfLine(TEXT("0"), 950, -750, 950, 750)
			+ DxfRectangle(TEXT("0"), -450, -225, -50, -175) + DxfRectangle(TEXT("0"), 50, -225, 450, -175));
	const FString Entities = DxfInsert(TEXT("A-GANTRY"), TEXT("GANTRY_1500x1000"), 61848.628, 32213.593, 89.601)
		+ DxfInsert(TEXT("A-GANTRY"), TEXT("GANTRY_1500x1500"), 61815.040, 34550.835, -90.820)
		+ DxfInsert(TEXT("A-GANTRY"), TEXT("GANTRY_1500x1000"), 70000, 0, 90.0, TEXT("41\n-1\n"))
		+ DxfInsert(TEXT("A-GANTRY"), TEXT("BANK3"), 80000, 0) + DxfInsert(TEXT("A-GANTRY"), TEXT("READER"), 90000, 0)
		+ DxfInsert(TEXT("A-GANTRY"), TEXT("PANELLED"), 100000, 0) + DxfInsert(TEXT("A-GANTRY"), TEXT("PADDLES"), 110000, 0)
		+ DxfRectangle(TEXT("A-ESCL"), -1000, 40000, 1000, 50500) + DxfLayerText(TEXT("A-ANNO"), 1400, 45000, TEXT("ESC DN"), 30.0)
		+ DxfRectangle(TEXT("A-ESCL"), 10000, 40000, 11200, 50500) + DxfLayerText(TEXT("A-ANNO"), 11600, 45000, TEXT("ESC UP"))
		+ DxfLayerText(TEXT("A-ANNO"), 14300, 45000, TEXT("DN"))
		+ DxfRectangle(TEXT("A-ESCL"), 20000, 40000, 21000, 42000)
		+ DxfInsert(TEXT("A-ESCL"), TEXT("ESC_BLK"), 30000, 40000, 90.0)
		// Two side by side as PunggolCoast.dxf has them: each labelled 0.4 m to its right, so the first's label is 8.5 cm
		// from the second
		+ DxfRectangle(TEXT("A-ESCL"), -1086, 60000, 913, 70500) + DxfLayerText(TEXT("A-ANNO"), 1313, 65250, TEXT("ESC UP"))
		+ DxfRectangle(TEXT("A-ESCL"), 1398, 60000, 3398, 70500) + DxfLayerText(TEXT("A-ANNO"), 3798, 65250, TEXT("ESC DN"))
		+ MText;
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities, 4, Blocks), Drawing, Error))) return false;
	const FDxfText* Down = Drawing.Texts.FindByPredicate([](const FDxfText& Text) { return Text.Text == TEXT("ESC DN"); });
	TestTrue(TEXT("A text's layer and way"), Down && Down->Layer == TEXT("A-ANNO") && FMath::IsNearlyEqual(Down->RotationDegrees, 30.0, 1e-6));
	const FDxfText* Up = Drawing.Texts.FindByPredicate([](const FDxfText& Text) { return Text.Text == TEXT("UP"); });
	TestTrue(TEXT("An MTEXT's way from its direction"), Up && FMath::IsNearlyEqual(Up->RotationDegrees, 90.0, 1e-6));

	FDxfSettings Settings;
	Settings.bUseDrawingOrigin = true;
	SiteImport::InitLayerRoles(Drawing, Settings);
	const FDxfObjectsResult Built = SiteImport::BuildObjectsFromDxf(Drawing, Settings, 4.5);
	auto Find = [&Built](EDxfLayerRole Role, const FVector2D& WorldXY) {
		return Built.Objects.FindByPredicate([Role, WorldXY](const FDxfObject& Object) {
			return Object.Role == Role && FVector2D(Object.Box.BottomCentre.X, Object.Box.BottomCentre.Y).Equals(WorldXY, 0.01);
		});
	};
	TestEqual(TEXT("7 gantries and 5 escalators"), Built.Objects.Num(), 12);
	// The world's X is the drawing's up, its Y the drawing's right: PunggolCoast.json's gantries
	const FDxfObject* Gantry = Find(EDxfLayerRole::Gantries, FVector2D(32.213593, 61.848628));
	TestTrue(TEXT("A gantry: its passage, 1.5 m long and 1 m wide"), Gantry && Gantry->Box.Size.Equals(FVector(1.5, 1.0, 0.0), 1e-3) && !Gantry->bAccessible);
	TestTrue(TEXT("...through the way the block's Y points (as the station's: -89.6)"), Gantry && HasDirectedYaw(Gantry->Box, -89.601));
	const FDxfObject* Accessible = Find(EDxfLayerRole::Gantries, FVector2D(34.550835, 61.81504));
	TestTrue(TEXT("A 1.5 m passage: accessible, through at 90.8"), Accessible && Accessible->bAccessible
		&& Accessible->Box.Size.Equals(FVector(1.5, 1.5, 0.0), 1e-3) && HasDirectedYaw(Accessible->Box, 90.82));
	TestEqual(TEXT("...placed as one"), FString(Accessible ? USiteImportSubsystem::GetObjectTypeName(USiteImportSubsystem::GetObjectKind(*Accessible)) : TEXT("")),
		FString(TEXT("Gantry (accessible)")));
	// Mirrored and turned a quarter: its Y (through) points along the drawing's -X, the world's -Y
	const FDxfObject* Mirrored = Find(EDxfLayerRole::Gantries, FVector2D(0.0, 70.0));
	TestTrue(TEXT("A mirrored gantry: through its own Y"), Mirrored && HasDirectedYaw(Mirrored->Box, -90.0));
	// A bank of three cabinets drawn as one block: a gantry per passage, each 1 m wide between its two cabinets
	const FDxfObject* BankFirst = Find(EDxfLayerRole::Gantries, FVector2D(0.0, 79.025));
	const FDxfObject* BankSecond = Find(EDxfLayerRole::Gantries, FVector2D(0.0, 80.475));
	TestTrue(TEXT("A bank block: a gantry per passage"), BankFirst && BankSecond && BankFirst->Box.Size.Equals(FVector(1.5, 1.0, 0.0), 1e-3)
		&& HasDirectedYaw(BankFirst->Box, 0.0));
	TestFalse(TEXT("A card reader on the gantry layer: no passage, no gantry"), Built.Objects.ContainsByPredicate([](const FDxfObject& Object) {
		return Object.Role == EDxfLayerRole::Gantries && Object.Box.BottomCentre.Y > 85.0 && Object.Box.BottomCentre.Y < 95.0;
	}));
	const FDxfObject* Panelled = Find(EDxfLayerRole::Gantries, FVector2D(0.0, 100.0));
	TestTrue(TEXT("Panels inside the cabinets: the passage between the cabinets, not the panels"), Panelled
		&& FMath::IsNearlyEqual(Panelled->Box.Size.Y, 1.0, 1e-3) && !Panelled->bAccessible);
	const FDxfObject* Paddles = Find(EDxfLayerRole::Gantries, FVector2D(0.0, 110.0));
	TestTrue(TEXT("No passage between its shapes: its box less two cabinets"), Paddles && FMath::IsNearlyEqual(Paddles->Box.Size.Y, 1.0, 1e-3)
		&& FMath::IsNearlyEqual(Paddles->Box.Size.X, 1.5, 1e-3));

	const FDxfObject* Escalator = Find(EDxfLayerRole::Escalators, FVector2D(45.25, 0.0));
	TestTrue(TEXT("An escalator: its whole outline, along its length"), Escalator && Escalator->Box.Size.Equals(FVector(10.5, 2.0, 0.0), 1e-3)
		&& SameWallYaw(Escalator->Box.Yaw, 0.0));
	TestTrue(TEXT("...runs down: ESC DN beside it, read from it"), Escalator && Escalator->bRunsDown && Escalator->bRunsDownFromText);
	TestEqual(TEXT("...2 m: two lanes"), FString(Escalator ? USiteImportSubsystem::GetObjectTypeName(USiteImportSubsystem::GetObjectKind(*Escalator)) : TEXT("")),
		FString(TEXT("Escalator (2 lanes)")));
	const FDxfObject* Narrow = Find(EDxfLayerRole::Escalators, FVector2D(45.25, 10.6));
	TestTrue(TEXT("1.2 m wide: up (the DN text is too far)"), Narrow && !Narrow->bRunsDown);
	TestEqual(TEXT("...placed as one"), FString(Narrow ? USiteImportSubsystem::GetObjectTypeName(USiteImportSubsystem::GetObjectKind(*Narrow)) : TEXT("")),
		FString(TEXT("Escalator (1 lane)")));
	TestFalse(TEXT("Too short for landings and a run: none"), Find(EDxfLayerRole::Escalators, FVector2D(41.0, 20.5)) != nullptr);
	const FDxfObject* Left = Find(EDxfLayerRole::Escalators, FVector2D(65.25, -0.0865));
	const FDxfObject* Right = Find(EDxfLayerRole::Escalators, FVector2D(65.25, 2.398));
	TestTrue(TEXT("Side by side: each its own label, not the nearer one"), Left && Right && !Left->bRunsDown && Right->bRunsDown);
	const FDxfObject* FromBlock = Find(EDxfLayerRole::Escalators, FVector2D(45.25, 29.0));
	TestTrue(TEXT("An escalator block: its box"), FromBlock && FromBlock->Box.Size.Equals(FVector(10.5, 2.0, 0.0), 1e-3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportResolveEscalators, "CrowdCrush.SiteImport.Escalators", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportResolveEscalators::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	auto MakeEscalator = [](const FVector& Centre) {
		FDxfObject Escalator;
		Escalator.Role = EDxfLayerRole::Escalators;
		Escalator.Box = MakeWorldBox(Centre, FVector(10.5, 2.0, 0.0));
		return Escalator;
	};
	// World metres. A platform escalator (0 m) along +X from 40.25 to 50.75 whose top end meets another floor's 6 m landing
	// (x 50 - 53), as Punggol's; the same, its landing at its first end; one drawn only on the 6 m floor's plan, over its
	// well (its floor's slab ends at x 12); the first drawn on the 6 m floor's plan too; and one meeting nothing
	TArray<FDxfObject> Objects = { MakeEscalator(FVector(45.5, 0.0, 0.0)), MakeEscalator(FVector(45.5, 20.0, 0.0)), MakeEscalator(FVector(10.0, 20.0, 6.0)),
		MakeEscalator(FVector(45.6, 0.0, 6.0)), MakeEscalator(FVector(-80.0, 0.0, 0.0)) };
	FDxfObject Pillar;
	Pillar.Role = EDxfLayerRole::Pillars;
	Objects.Insert(Pillar, 2);	// not an escalator: left alone
	TArray<int32> AreaIndices = { 0, 0, 0, 1, 1, 0 };
	const TArray<FWallBox> Slabs = { MakeWorldBox(FVector(51.5, 0.0, 5.8), FVector(3.0, 12.9, 0.2)), MakeWorldBox(FVector(39.5, 20.0, 5.8), FVector(3.0, 12.9, 0.2)),
		MakeWorldBox(FVector(-1.75, 20.0, 5.8), FVector(27.5, 10.0, 0.2)) };
	const FEscalatorResolveCounts Counts = SiteImport::ResolveEscalators(Objects, AreaIndices, Slabs, { 0.0, 6.0 }, 4.5);
	TestTrue(TEXT("The copy on the upper plan left out"), Counts.CopiesLeftOut == 1 && Objects.Num() == 5 && AreaIndices.Num() == 5);
	TestEqual(TEXT("One with nothing at its ends"), Counts.DirectionGuesses, 1);
	if (Objects.Num() != 5) return false;
	TestTrue(TEXT("The pillar kept, in its place"), Objects[2].Role == EDxfLayerRole::Pillars && AreaIndices[2] == 0);
	const FWallBox& Up = Objects[0].Box;
	TestTrue(TEXT("Up to the landing at its second end: 6 m, the way its X pointed"), HasDirectedYaw(Up, 0.0) && FMath::IsNearlyEqual(Up.Size.Z, 6.0, 1e-6)
		&& FMath::IsNearlyZero(Up.BottomCentre.Z) && !Objects[0].bDirectionUnknown);
	const FEscalatorPlacement Placement = SiteImport::GetEscalatorPlacement(Up);
	TestTrue(TEXT("...its foot past the bottom landing, an 8.5 m run (as Punggol's: 41.25 m)"), Placement.FootMetres.Equals(FVector(41.25, 0.0, 0.0), 1e-6)
		&& FMath::IsNearlyEqual(Placement.RunMetres, 8.5, 1e-6));
	TestTrue(TEXT("Its landing at the first end: turned round"), HasDirectedYaw(Objects[1].Box, 180.0) && FMath::IsNearlyEqual(Objects[1].Box.Size.Z, 6.0, 1e-6));
	// Its own floor's edge at its first end, its well at the other: down there, to the platform
	const FWallBox& FromAbove = Objects[3].Box;
	TestTrue(TEXT("Drawn on the upper plan: its foot below, in the well"), HasDirectedYaw(FromAbove, 180.0) && FMath::IsNearlyZero(FromAbove.BottomCentre.Z)
		&& FMath::IsNearlyEqual(FromAbove.Size.Z, 6.0, 1e-6) && AreaIndices[3] == 1 && !Objects[3].bDirectionUnknown);
	TestTrue(TEXT("Nothing at its ends: up to the floor above, a guess"), Objects[4].bDirectionUnknown && HasDirectedYaw(Objects[4].Box, 0.0)
		&& FMath::IsNearlyEqual(Objects[4].Box.Size.Z, 6.0, 1e-6));

	// The top floor (no floor above): by the rise given
	TArray<FDxfObject> Alone = { MakeEscalator(FVector(0.0, 0.0, 0.0)) };
	TArray<int32> NoAreas = { INDEX_NONE };
	SiteImport::ResolveEscalators(Alone, NoAreas, {}, { 0.0 }, 4.5);
	TestTrue(TEXT("Top floor: the rise given"), Alone[0].bDirectionUnknown && FMath::IsNearlyEqual(Alone[0].Box.Size.Z, 4.5, 1e-6));

	// Stacked flights overlapping in plan, 0 -> 6 and 6 -> 12 m: two escalators, not one drawn twice
	{
		TArray<FDxfObject> Stacked = { MakeEscalator(FVector(45.5, 0.0, 0.0)), MakeEscalator(FVector(45.0, 0.0, 6.0)) };
		TArray<int32> StackedAreas = { 0, 1 };
		const TArray<FWallBox> StackedSlabs = { MakeWorldBox(FVector(51.5, 0.0, 5.8), FVector(3.0, 12.9, 0.2)),
			MakeWorldBox(FVector(30.0, 0.0, 5.8), FVector(20.0, 12.9, 0.2)), MakeWorldBox(FVector(51.0, 0.0, 11.8), FVector(3.0, 12.9, 0.2)) };
		const FEscalatorResolveCounts StackedCounts = SiteImport::ResolveEscalators(Stacked, StackedAreas, StackedSlabs, { 0.0, 6.0, 12.0 }, 4.5);
		TestTrue(TEXT("Stacked flights: both kept"), StackedCounts.CopiesLeftOut == 0 && Stacked.Num() == 2
			&& FMath::IsNearlyEqual(Stacked[1].Box.BottomCentre.Z, 6.0, 1e-6) && FMath::IsNearlyEqual(Stacked[1].Box.Size.Z, 6.0, 1e-6));
	}
	// A step band drawn inside the outline on the same floor: left out; a copy's label kept on the one kept
	{
		FDxfObject Band = MakeEscalator(FVector(45.5, 0.0, 0.0));
		Band.Box.Size = FVector(8.5, 1.2, 0.0);
		FDxfObject Copy = MakeEscalator(FVector(45.6, 0.0, 6.0));
		Copy.bRunsDown = Copy.bRunsDownFromText = true;
		TArray<FDxfObject> Drawn = { MakeEscalator(FVector(45.5, 0.0, 0.0)), Band, Copy };
		TArray<int32> DrawnAreas = { 0, 0, 1 };
		const TArray<FWallBox> Landing = { MakeWorldBox(FVector(51.5, 0.0, 5.8), FVector(3.0, 12.9, 0.2)) };
		const FEscalatorResolveCounts DrawnCounts = SiteImport::ResolveEscalators(Drawn, DrawnAreas, Landing, { 0.0, 6.0 }, 4.5);
		TestTrue(TEXT("The band inside left out, the copy too"), DrawnCounts.InnerOutlinesLeftOut == 1 && DrawnCounts.CopiesLeftOut == 1 && Drawn.Num() == 1);
		TestTrue(TEXT("...the copy's DN kept"), Drawn.Num() == 1 && Drawn[0].bRunsDown && Drawn[0].bRunsDownFromText);
	}
	// The upper floor over the foot too (its opening over the run only): the top is the end at the opening's edge
	{
		TArray<FDxfObject> UnderSlab = { MakeEscalator(FVector(45.5, 0.0, 0.0)) };
		TArray<int32> UnderSlabAreas = { 0 };
		const TArray<FWallBox> AroundOpening = { MakeWorldBox(FVector(36.0, 0.0, 5.8), FVector(12.0, 12.9, 0.2)),
			MakeWorldBox(FVector(55.0, 0.0, 5.8), FVector(10.0, 12.9, 0.2)) };
		const FEscalatorResolveCounts UnderCounts = SiteImport::ResolveEscalators(UnderSlab, UnderSlabAreas, AroundOpening, { 0.0, 6.0 }, 4.5);
		TestTrue(TEXT("Slab over the foot: up to the opening's far edge, known"), UnderCounts.DirectionGuesses == 0 && HasDirectedYaw(UnderSlab[0].Box, 0.0)
			&& FMath::IsNearlyEqual(UnderSlab[0].Box.Size.Z, 6.0, 1e-6));
	}
	// A floor below the level's: the level's floor isn't above both its ends
	{
		TArray<FDxfObject> Basement = { MakeEscalator(FVector(45.5, 0.0, -6.0)) };
		TArray<int32> BasementAreas = { 0 };
		const TArray<FWallBox> GroundLanding = { MakeWorldBox(FVector(51.5, 0.0, -0.2), FVector(3.0, 12.9, 0.2)) };
		SiteImport::ResolveEscalators(Basement, BasementAreas, GroundLanding, { -6.0, 0.0 }, 4.5);
		TestTrue(TEXT("From a basement: up to the landing at 0 m"), !Basement[0].bDirectionUnknown && HasDirectedYaw(Basement[0].Box, 0.0)
			&& FMath::IsNearlyEqual(Basement[0].Box.Size.Z, 6.0, 1e-6));
	}
	// The upper floor shifted a little off (5b): its landing slab starting some way past the top landing's middle (x 50.25)
	auto ResolveWithLandingFrom = [&](double LandingStartX, TArray<FDxfObject>& OutEscalators) {
		OutEscalators = { MakeEscalator(FVector(45.5, 0.0, 0.0)) };
		TArray<int32> Areas = { 0 };
		const TArray<FWallBox> Landing = { MakeWorldBox(FVector(LandingStartX + 1.5, 0.0, 5.8), FVector(3.0, 12.9, 0.2)) };
		return SiteImport::ResolveEscalators(OutEscalators, Areas, Landing, { 0.0, 6.0 }, 4.5);
	};
	{
		TArray<FDxfObject> Shifted;
		const FEscalatorResolveCounts ShiftedCounts = ResolveWithLandingFrom(50.85, Shifted);
		TestTrue(TEXT("0.6 m short of the floor above: settled up to it, not a guess"), ShiftedCounts.DirectionGuesses == 0 && !Shifted[0].bDirectionUnknown
			&& HasDirectedYaw(Shifted[0].Box, 0.0) && FMath::IsNearlyEqual(Shifted[0].Box.Size.Z, 6.0, 1e-6));
		TestTrue(TEXT("...the gap told"), FMath::IsNearlyEqual(Shifted[0].SettledGapMetres, 0.6, 1e-6) && ShiftedCounts.GapSlabIndices == TArray<int32>({ 0 })
			&& FMath::IsNearlyEqual(ShiftedCounts.MaxGapMetres, 0.6, 1e-6));
		TestTrue(TEXT("...and the escalator not moved"), FMath::IsNearlyEqual(Shifted[0].Box.BottomCentre.X, 45.5, 1e-6) && FMath::IsNearlyEqual(Shifted[0].Box.Size.X, 10.5, 1e-6));
		TArray<FDxfObject> Far;
		const FEscalatorResolveCounts FarCounts = ResolveWithLandingFrom(52.25, Far);
		TestTrue(TEXT("2 m short: still a guess"), FarCounts.DirectionGuesses == 1 && Far[0].bDirectionUnknown && FarCounts.GapSlabIndices.IsEmpty());
		TArray<FDxfObject> Near;
		const FEscalatorResolveCounts NearCounts = ResolveWithLandingFrom(50.4, Near);
		TestTrue(TEXT("Within the reach: met, no gap"), !Near[0].bDirectionUnknown && Near[0].SettledGapMetres == 0.0 && NearCounts.GapSlabIndices.IsEmpty()
			&& NearCounts.MaxGapMetres == 0.0);
	}
	// The floor above beside its run (round its well), not beyond its ends: no floor at its ends, a guess
	{
		TArray<FDxfObject> InWell = { MakeEscalator(FVector(45.5, 0.0, 0.0)) };
		TArray<int32> InWellAreas = { 0 };
		const TArray<FWallBox> Beside = { MakeWorldBox(FVector(45.5, 2.7, 5.8), FVector(12.0, 3.0, 0.2)), MakeWorldBox(FVector(45.5, -2.7, 5.8), FVector(12.0, 3.0, 0.2)) };
		const FEscalatorResolveCounts InWellCounts = SiteImport::ResolveEscalators(InWell, InWellAreas, Beside, { 0.0, 6.0 }, 4.5);
		TestTrue(TEXT("A floor beside the run doesn't settle it"), InWellCounts.DirectionGuesses == 1 && InWellCounts.GapSlabIndices.IsEmpty());
	}
	// A copy on the upper plan whose end only comes near a floor above it (12 m): still the same flight, left out before
	// that look (it would have gone 6 -> 12 m and been kept as a second escalator)
	{
		TArray<FDxfObject> Copied = { MakeEscalator(FVector(45.5, 0.0, 0.0)), MakeEscalator(FVector(45.6, 0.0, 6.0)) };
		TArray<int32> CopiedAreas = { 0, 1 };
		const TArray<FWallBox> High = { MakeWorldBox(FVector(50.95 + 1.5, 0.0, 11.8), FVector(3.0, 12.9, 0.2)) };
		const FEscalatorResolveCounts CopiedCounts = SiteImport::ResolveEscalators(Copied, CopiedAreas, High, { 0.0, 6.0, 12.0 }, 4.5);
		TestTrue(TEXT("Copy left out before the longer look"), CopiedCounts.CopiesLeftOut == 1 && Copied.Num() == 1 && CopiedAreas == TArray<int32>({ 0 }));
		TestTrue(TEXT("...the one kept settled by it, across its gap"), Copied.Num() == 1 && FMath::IsNearlyZero(Copied[0].Box.BottomCentre.Z)
			&& FMath::IsNearlyEqual(Copied[0].Box.Size.Z, 12.0, 1e-6) && CopiedCounts.GapSlabIndices == TArray<int32>({ 0 }));
	}
	// Lanes by width: one while two don't fit (UCrowdZoneSubsystem::MinWidthFor(2)), not widened past what's drawn
	auto KindAtWidth = [&](double Width) {
		FDxfObject Escalator = MakeEscalator(FVector::ZeroVector);
		Escalator.Box.Size.Y = Width;
		return FString(USiteImportSubsystem::GetObjectTypeName(USiteImportSubsystem::GetObjectKind(Escalator)));
	};
	TestEqual(TEXT("1.3 m (the 1-lane type's own): one lane"), KindAtWidth(1.3), FString(TEXT("Escalator (1 lane)")));
	TestEqual(TEXT("1.7 m: still one"), KindAtWidth(1.7), FString(TEXT("Escalator (1 lane)")));
	TestEqual(TEXT("2 m: two"), KindAtWidth(2.0), FString(TEXT("Escalator (2 lanes)")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportEscalatorWells, "CrowdCrush.SiteImport.EscalatorWells", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportEscalatorWells::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	// A settled escalator (as ResolveEscalators leaves it): 10.5 m along its yaw from Centre, 2 m wide, rising 6 m from its foot's height
	auto MakeSettled = [](const FVector& Centre, double Yaw) {
		FDxfObject Escalator;
		Escalator.Role = EDxfLayerRole::Escalators;
		Escalator.Box = MakeWorldBox(Centre, FVector(10.5, 2.0, 6.0), Yaw);
		return Escalator;
	};
	auto IsCovered = [](const TArray<FWallBox>& Slabs, const FVector2D& Point) {
		return Slabs.ContainsByPredicate([&Point](const FWallBox& Slab) { return Slab.IsOnFootprint(Point); });
	};
	auto GetArea = [](const TArray<FWallBox>& Slabs) {
		double Area = 0.0;
		for (const FWallBox& Slab : Slabs) {
			Area += Slab.Size.X * Slab.Size.Y;
		}
		return Area;
	};
	FDxfObject Pillar;
	Pillar.Role = EDxfLayerRole::Pillars;
	Pillar.Box = MakeWorldBox(FVector(30.0, 0.0, 0.0), FVector(1.0, 1.0, 6.0));	// not an escalator: cuts nothing
	const TArray<FDxfObject> Objects = { Pillar, MakeSettled(FVector(45.5, 0.0, 0.0), 0.0) };
	// A floor at 6 m over the whole escalator (a box slab under its walls); one at its foot's height; one far above; one just above its top
	const FWallBox TopFloorSlab = MakeWorldBox(FVector(45.0, 0.0, 5.8), FVector(40.0, 20.0, 0.2));
	const TArray<FWallBox> Slabs = { MakeWorldBox(FVector(45.0, 0.0, -0.2), FVector(40.0, 20.0, 0.2)), TopFloorSlab,
		MakeWorldBox(FVector(45.0, 0.0, 11.8), FVector(40.0, 20.0, 0.2)), MakeWorldBox(FVector(45.0, 0.0, 8.2), FVector(40.0, 20.0, 0.2)) };
	const FEscalatorWellsResult Cut = SiteImport::CutEscalatorWells(Slabs, Objects, 100);
	TestTrue(TEXT("The slabs over the run cut (at 6 m, just above its top), not those at its foot or far above"), Cut.SlabsCut == 2 && Cut.WellsCut == 1 && !Cut.bTooMany);
	TestTrue(TEXT("...each into four bands round the well"), Cut.Slabs.Num() == 1 + 4 + 1 + 4
		&& Cut.SourceSlabIndices == TArray<int32>({ 0, 1, 1, 1, 1, 2, 3, 3, 3, 3 }));
	TArray<FWallBox> AtSix;
	for (int32 Index = 0; Index < Cut.Slabs.Num(); ++Index) {
		if (Cut.SourceSlabIndices[Index] == 1) {
			AtSix.Add(Cut.Slabs[Index]);
		}
	}
	TestTrue(TEXT("...the run (8.5 m less 0.25 m each end: 8 m) 2.2 m wide (its side walls) taken out exactly"), FMath::IsNearlyEqual(GetArea(AtSix), 800.0 - 8.0 * 2.2, 1e-6));
	TestFalse(TEXT("...nothing over its run"), IsCovered(AtSix, FVector2D(45.5, 0.0)) || IsCovered(AtSix, FVector2D(41.6, 1.05)) || IsCovered(AtSix, FVector2D(49.4, -1.05)));
	TestTrue(TEXT("...its landings still under the floor (the top one laid over its edge)"), IsCovered(AtSix, FVector2D(50.25, 0.0)) && IsCovered(AtSix, FVector2D(40.75, 0.0)));
	TestTrue(TEXT("...the pieces as the slab: its height, thickness and yaw"), !AtSix.ContainsByPredicate([&TopFloorSlab](const FWallBox& Piece) {
		return Piece.BottomCentre.Z != TopFloorSlab.BottomCentre.Z || Piece.Size.Z != TopFloorSlab.Size.Z || Piece.Yaw != TopFloorSlab.Yaw;
	}));

	// The same whichever end is its top (a "direction?" guess turned round), and a slab turned a quarter cuts the same
	{
		const FEscalatorWellsResult Turned = SiteImport::CutEscalatorWells({ TopFloorSlab }, { MakeSettled(FVector(45.5, 0.0, 0.0), 180.0) }, 100);
		TestTrue(TEXT("Turned round: the same well"), Turned.Slabs.Num() == 4 && FMath::IsNearlyEqual(GetArea(Turned.Slabs), 800.0 - 8.0 * 2.2, 1e-6));
		FWallBox Quarter = MakeWorldBox(TopFloorSlab.BottomCentre, FVector(20.0, 40.0, 0.2), 90.0);
		const FEscalatorWellsResult QuarterCut = SiteImport::CutEscalatorWells({ Quarter }, { MakeSettled(FVector(45.5, 0.0, 0.0), 0.0) }, 100);
		TestTrue(TEXT("A slab turned a quarter: cut exactly too"), QuarterCut.Slabs.Num() == 4 && FMath::IsNearlyEqual(GetArea(QuarterCut.Slabs), 800.0 - 8.0 * 2.2, 1e-6)
			&& !IsCovered(QuarterCut.Slabs, FVector2D(45.5, 0.0)));
		// A degree off (as Punggol's): its box on the slab's axes, four bands, nothing over its run
		const FEscalatorWellsResult DegreeOff = SiteImport::CutEscalatorWells({ TopFloorSlab }, { MakeSettled(FVector(45.5, 0.0, 0.0), 179.0) }, 100);
		TestTrue(TEXT("A degree off: bands round its box"), DegreeOff.Slabs.Num() == 4 && !IsCovered(DegreeOff.Slabs, FVector2D(45.5, 0.0))
			&& GetArea(DegreeOff.Slabs) < 800.0 - 8.0 * 2.2 && GetArea(DegreeOff.Slabs) > 800.0 - 8.0 * 2.2 - 1.5);
	}
	// The top landing's slab drawn 6 cm over the run's end (Punggol's 16 m landing): not a well, not cut
	{
		const FWallBox Landing = MakeWorldBox(FVector(49.69 + 1.5, 0.0, 5.8), FVector(3.0, 12.9, 0.2));
		const FEscalatorWellsResult Touching = SiteImport::CutEscalatorWells({ Landing }, { MakeSettled(FVector(45.5, 0.0, 0.0), 0.0) }, 100);
		TestTrue(TEXT("A landing a few cm over the run: as drawn"), Touching.SlabsCut == 0 && Touching.Slabs.Num() == 1);
		// ...but 0.6 m over it (a floor shifted onto the run): cut back, its slivers beside the well dropped
		const FWallBox OverRun = MakeWorldBox(FVector(49.15 + 1.5, 0.0, 5.8), FVector(3.0, 12.9, 0.2));
		const FEscalatorWellsResult CutBack = SiteImport::CutEscalatorWells({ OverRun }, { MakeSettled(FVector(45.5, 0.0, 0.0), 0.0) }, 100);
		TestTrue(TEXT("0.6 m over the run: cut back to it"), CutBack.SlabsCut == 1 && !IsCovered(CutBack.Slabs, FVector2D(49.3, 0.0))
			&& IsCovered(CutBack.Slabs, FVector2D(50.25, 0.0)) && IsCovered(CutBack.Slabs, FVector2D(49.3, 3.0)));
	}
	// An escalator turned 30 degrees from its slab: the cells round it, none on its run, the rest of the slab kept
	{
		const FDxfObject Diagonal = MakeSettled(FVector(45.0, 0.0, 0.0), 30.0);
		const FEscalatorWellsResult DiagonalCut = SiteImport::CutEscalatorWells({ TopFloorSlab }, { Diagonal }, 1000);
		const FVector2D Along = Diagonal.Box.GetDirection();
		bool bRunClear = true;
		for (double Offset = -3.8; Offset <= 3.8; Offset += 0.2) {
			for (double Across = -0.9; Across <= 0.9; Across += 0.45) {
				bRunClear &= !IsCovered(DiagonalCut.Slabs, FVector2D(45.0, 0.0) + Along * Offset + FVector2D(-Along.Y, Along.X) * Across);
			}
		}
		TestTrue(TEXT("Turned: nothing over its run"), DiagonalCut.SlabsCut == 1 && bRunClear);
		TestTrue(TEXT("...the floor round it kept (within a cell of its edge)"), IsCovered(DiagonalCut.Slabs, FVector2D(45.0, 3.0)) && IsCovered(DiagonalCut.Slabs, FVector2D(30.0, 0.0))
			&& IsCovered(DiagonalCut.Slabs, FVector2D(45.0, 0.0) + FVector2D(-Along.Y, Along.X) * 1.6));
		const double WellArea = 8.0 * 2.2;
		TestTrue(TEXT("...its area less about the well's"), FMath::Abs(GetArea(DiagonalCut.Slabs) - (800.0 - WellArea)) < 4.0);
		// The slab, and so its pieces, on world axes: their boxes compared as such
		TestFalse(TEXT("...no pieces overlap"), [&]() {
			for (int32 A = 0; A < DiagonalCut.Slabs.Num(); ++A) {
				for (int32 B = A + 1; B < DiagonalCut.Slabs.Num(); ++B) {
					const FWallBox& First = DiagonalCut.Slabs[A];
					const FWallBox& Second = DiagonalCut.Slabs[B];
					const FVector2D Gap = (FVector2D(First.BottomCentre - Second.BottomCentre)).GetAbs() - (FVector2D(First.Size) + FVector2D(Second.Size)) * 0.5;
					if (Gap.X < -1e-6 && Gap.Y < -1e-6) {
						return true;
					}
				}
			}
			return false;
		}());
	}
	// No escalators: the slabs as they were; too many pieces: refused
	{
		const FEscalatorWellsResult None = SiteImport::CutEscalatorWells(Slabs, { Pillar }, 100);
		TestTrue(TEXT("No escalators: nothing cut"), None.SlabsCut == 0 && None.WellsCut == 0 && None.Slabs.Num() == Slabs.Num()
			&& None.SourceSlabIndices == TArray<int32>({ 0, 1, 2, 3 }));
		TestTrue(TEXT("More pieces than allowed: refused"), SiteImport::CutEscalatorWells(Slabs, Objects, 5).bTooMany);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportPlaceEscalatorWells, "CrowdCrush.SiteImport.EscalatorWellsPlaced", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportPlaceEscalatorWells::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)
		|| !TestNotNull(TEXT("Site import exists"), Importer)) return false;
	SettleUndo(*UndoRedoSystem);
	const int32 FloorType = Layout->FindObjectType(TEXT("Floor"));
	if (!TestTrue(TEXT("The layout has floors"), FloorType != INDEX_NONE)) return false;

	// Two plans side by side (mm): a 30 x 10 m platform round the drawing's (0, 0) with a 10.5 m escalator in its middle,
	// and a concourse of the same walls 50 m to its right with no floor drawn: one box slab under its walls, 6 m up over
	// the platform, roofing the escalator (whose ends so tell nothing: a guess, but the same well either way)
	const FString Entities = DxfViewAt(-15000, -5000, 30000, 10000, 0) + DxfViewAt(35000, -5000, 30000, 10000, 0)
		+ DxfRectangle(TEXT("A-ESCL"), -5250, -1000, 5250, 1000);
	FDxfDrawing Drawing;
	FString Error, Message;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities), Drawing, Error))) return false;
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Wells.dxf"), FString());
	Importer->SetUseDrawingOrigin(true);
	const int32 Platform = Importer->AddArea(FVector2D(-16000, -6000), FVector2D(16000, 6000), EImportAreaKind::Top, TEXT("Platform"));
	const int32 Concourse = Importer->AddArea(FVector2D(34000, -6000), FVector2D(66000, 6000), EImportAreaKind::Top, TEXT("Concourse"));
	TestTrue(TEXT("Concourse up and over the platform"), Importer->SetFloorHeight(Concourse, 6.0) && Importer->SetFloorShift(Concourse, FVector2D(-50.0, 0.0)));
	Importer->UpdatePreview(true);
	if (!TestTrue(TEXT("Builds"), Importer->IsPreviewOk())) return false;

	// The box slab in four bands round the well (a turned-the-same-way well), all the concourse's
	const int32 SlabCount = Importer->GetPreviewSlabCount();
	TestEqual(TEXT("The box slab cut into four"), SlabCount, 4);
	TestTrue(TEXT("...said"), Importer->GetPreviewMessage().Contains(TEXT("1 escalator's well cut out of the slabs over it")));
	const FSiteImportFloor* ConcourseFloor = Importer->GetPreviewFloors().FindByPredicate([Concourse](const FSiteImportFloor& Floor) { return Floor.AreaIndex == Concourse; });
	const FSiteImportFloor* PlatformFloor = Importer->GetPreviewFloors().FindByPredicate([Platform](const FSiteImportFloor& Floor) { return Floor.AreaIndex == Platform; });
	TestTrue(TEXT("...the pieces counted on the concourse"), ConcourseFloor && ConcourseFloor->SlabCount == 4 && PlatformFloor && PlatformFloor->SlabCount == 0);
	const TArray<FVector>& Corners = Importer->GetPreviewSlabCorners();
	bool bOverRun = false;
	bool bOverLanding = false;
	for (int32 SlabIndex = 0; SlabIndex * 4 + 3 < Corners.Num(); ++SlabIndex) {
		FBox2D Footprint(ForceInit);
		for (int32 Corner = 0; Corner < 4; ++Corner) {
			Footprint += FVector2D(Corners[SlabIndex * 4 + Corner]) / 100.0;
		}
		// The escalator runs along the world's Y (the drawing's X): its run there within 4 m of the middle, its landings past 4.25 m
		bOverRun |= Footprint.IsInside(FVector2D(0.0, 0.0)) || Footprint.IsInside(FVector2D(0.9, 3.9));
		bOverLanding |= Footprint.IsInside(FVector2D(0.0, 4.75));
	}
	TestTrue(TEXT("...nothing over the run, its landings still under the floor"), !bOverRun && bOverLanding);
	TestTrue(TEXT("The escalator still a guess, labelled"), Importer->GetPreviewObjectLabels().Num() == 1
		&& Importer->GetPreviewObjectLabels()[0].Text == TEXT("direction?"));

	// Placed as generated Floors, one undo step, and back on redo
	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	TestTrue(TEXT("...saying so"), Message.Contains(TEXT("well cut out of the slabs")));
	auto CountGeneratedFloors = [&]() {
		int32 Count = 0;
		for (AActor* Actor : Importer->GetGeneratedActors()) {
			const int32 ObjectIndex = Layout->FindObject(Actor);
			Count += ObjectIndex != INDEX_NONE && Layout->GetObjects()[ObjectIndex].TypeIndex == FloorType ? 1 : 0;
		}
		return Count;
	};
	TestEqual(TEXT("The pieces placed as Floors"), CountGeneratedFloors(), 4);
	SettleUndo(*UndoRedoSystem);
	TestTrue(TEXT("Undone"), UndoRedoSystem->Undo().bApplied);
	TestEqual(TEXT("...all gone in one step"), Layout->GetPlacedObjectCount(), 0);
	TestTrue(TEXT("Redone"), UndoRedoSystem->Redo().bApplied);
	TestEqual(TEXT("...the pieces back, generated"), CountGeneratedFloors(), 4);
	Importer->ClearGenerated();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportContracts, "CrowdCrush.SiteImport.Contracts", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportContracts::RunTest(const FString& Parameters) {
	// SiteImport can't see CrowdSim: its copies of the actors' sizes must agree with them
	TestEqual(TEXT("An escalator's landing as SiteImport takes it"), double(GetDefault<ACrowdEscalator>()->LandingLength), SiteImport::EscalatorLandingMetres * 100.0, 1e-3);
	TestEqual(TEXT("A gantry's cabinet as SiteImport takes it"), double(GetDefault<ACrowdGantry>()->CabinetWidth), SiteImport::GantryCabinetWidthMetres * 100.0, 1e-3);
	TestTrue(TEXT("A narrow passage is narrower than an accessible one"), SiteImport::MinGantryPassageMetres < SiteImport::MinAccessibleGantryWidthMetres);
	TestEqual(TEXT("A spawn area's most as SiteImport takes it"), SiteImport::MaxSpawnAreaMetres, double(ASpawnerWaypoint::MaxSpawnAreaSize), 1e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportMatching, "CrowdCrush.SiteImport.Matching", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportMatching::RunTest(const FString& Parameters) {
	auto Matched = [](const TArray<TArray<double>>& Costs) { return SiteImport::MatchByLeastCost(Costs); };
	TestEqual(TEXT("Nothing"), Matched({}).Num(), 0);
	TestTrue(TEXT("Least in all, not the cheapest first"), Matched({ { 1.0, 2.0 }, { 1.0, 100.0 } }) == TArray<int32>{ 1, 0 });
	TestTrue(TEXT("The most pairs before the least cost"), Matched({ { 0.1, 5.0 }, { 0.2, -1.0 } }) == TArray<int32>{ 1, 0 });
	TestTrue(TEXT("More rows than columns: one unpaired"), Matched({ { 1.0 }, { 2.0 } }) == TArray<int32>{ 0, INDEX_NONE });
	TestTrue(TEXT("More columns than rows"), Matched({ { 3.0, 1.0, 2.0 } }) == TArray<int32>{ 1 });
	TestTrue(TEXT("A row that can't be paired"), Matched({ { -1.0, -1.0 }, { 0.5, -1.0 } }) == TArray<int32>{ INDEX_NONE, 0 });
	// Over the most matched exactly: each row its cheapest
	TArray<TArray<double>> Large;
	Large.Init({ 1.0, 0.5 }, SiteImport::MaxExactMatchSize + 1);
	const TArray<int32> LargeMatched = Matched(Large);
	TestTrue(TEXT("Over the most: each row its cheapest"), LargeMatched.Num() == Large.Num() && !LargeMatched.ContainsByPredicate([](int32 Column) { return Column != 1; }));
	// In groups: two apart, each least in all; a row with no candidate unpaired; many rows in small groups matched exactly
	TestTrue(TEXT("Grouped: least in all per group"), SiteImport::MatchByLeastCostInGroups(5, 4, { { 0, 0, 1.0 }, { 0, 1, 2.0 }, { 1, 0, 1.0 }, { 3, 2, 0.5 },
		{ 4, 2, 0.1 }, { 4, 3, 0.9 } }) == TArray<int32>({ 1, 0, INDEX_NONE, 2, 3 }));
	TArray<SiteImport::FMatchCandidate> Pairs;
	for (int32 Row = 0; Row < SiteImport::MaxExactMatchSize * 2; Row += 2) {
		Pairs.Append({ { Row, Row, 1.0 }, { Row, Row + 1, 2.0 }, { Row + 1, Row, 1.0 } });
	}
	const TArray<int32> PairsMatched = SiteImport::MatchByLeastCostInGroups(SiteImport::MaxExactMatchSize * 2, SiteImport::MaxExactMatchSize * 2, Pairs);
	bool bExact = true;
	for (int32 Row = 0; Row < PairsMatched.Num(); Row += 2) {
		bExact &= PairsMatched[Row] == Row + 1 && PairsMatched[Row + 1] == Row;
	}
	TestTrue(TEXT("Grouped: many rows, each small group exact"), bExact);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportPlaceGantriesEscalators, "CrowdCrush.SiteImport.GantriesAndEscalators", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportPlaceGantriesEscalators::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)
		|| !TestNotNull(TEXT("Site import exists"), Importer)) return false;
	SettleUndo(*UndoRedoSystem);

	// A 10 x 6 m room round the drawing's (0, 0), a gantry in it turned a quarter, and an escalator beside it with ESC DN:
	// one floor, so the escalator's direction is a guess
	const FString Entities = DxfViewAt(-5000, -3000, 10000, 6000) + DxfInsert(TEXT("A-GANTRY"), TEXT("GANTRY_1500x1000"), -2000, 0, 90.0)
		+ DxfRectangle(TEXT("A-ESCL"), 6000, -5250, 8000, 5250) + DxfLayerText(TEXT("A-ANNO"), 8400, 0, TEXT("ESC DN"));
	FDxfDrawing Drawing;
	FString Error, Message;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities, 4, PunggolGantryBlocks()), Drawing, Error))) return false;
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Gantries.dxf"), FString());
	Importer->SetUseDrawingOrigin(true);
	Importer->UpdatePreview(true);
	if (!TestTrue(TEXT("Builds"), Importer->IsPreviewOk())) return false;
	TestEqual(TEXT("Counted by kind"), Importer->GetPreviewCountsText(), FString(TEXT("4 walls, 1 gantry and 1 escalator")));
	TestTrue(TEXT("The guess said, and labelled"), Importer->GetPreviewMessage().Contains(TEXT("direction?")) && Importer->GetPreviewObjectLabels().Num() == 1);

	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	TestTrue(TEXT("...saying so"), Message.StartsWith(TEXT("Placed 4 walls, 1 gantry and 1 escalator ")) && Message.Contains(TEXT("direction?")));
	TestEqual(TEXT("All generated"), Importer->GetGeneratedCount(), 6);
	auto FindGenerated = [&](UClass* Class) -> AActor* {
		for (AActor* Actor : Importer->GetGeneratedActors()) {
			if (Actor->IsA(Class)) {
				return Actor;
			}
		}
		return nullptr;
	};
	auto CheckPlaced = [&](const TCHAR* When) {
		ACrowdGantry* Gantry = Cast<ACrowdGantry>(FindGenerated(ACrowdGantry::StaticClass()));
		TestTrue(FString::Printf(TEXT("%s: a Gantry, not an accessible one"), When), Gantry && !Gantry->IsA<ACrowdAccessibleGantry>()
			&& Layout->GetObjects()[Layout->FindObject(Gantry)].TypeIndex == Layout->FindObjectType(TEXT("Gantry")));
		TestTrue(FString::Printf(TEXT("%s: ...its passage as its scale, through to the world's -Y"), When), Gantry
			&& Gantry->GetActorScale3D().Equals(FVector(1.5, 1.0, 0.2), 1e-3) && FMath::IsNearlyEqual(FRotator::NormalizeAxis(Gantry->GetActorRotation().Yaw), -90.0, 0.01)
			&& FVector2D(Gantry->GetActorLocation()).Equals(FVector2D(0.0, -200.0), 0.1));
		const ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(FindGenerated(ACrowdEscalator::StaticClass()));
		TestTrue(FString::Printf(TEXT("%s: an Escalator (2 lanes) running down"), When), Escalator && !Escalator->IsA<ACrowdSingleLaneEscalator>() && Escalator->bRunsDown);
		TestTrue(FString::Printf(TEXT("%s: ...its run, width and rise as its scale, its foot past the landing"), When), Escalator
			&& Escalator->GetActorScale3D().Equals(FVector(8.5, 2.0, 4.5), 1e-3) && Escalator->GetActorLocation().Equals(FVector(-425.0, 700.0, 0.0), 0.1)
			&& FMath::IsNearlyZero(FRotator::NormalizeAxis(Escalator->GetActorRotation().Yaw), 0.01));
	};
	CheckPlaced(TEXT("Placed"));

	// One Ctrl+Z; redo makes them again as they were (scale, running down, generated)
	SettleUndo(*UndoRedoSystem);
	TestTrue(TEXT("Undone"), UndoRedoSystem->Undo().bApplied);
	TestEqual(TEXT("...all gone"), Layout->GetPlacedObjectCount(), 0);
	TestTrue(TEXT("Redone"), UndoRedoSystem->Redo().bApplied);
	TestEqual(TEXT("...back, generated"), Importer->GetGeneratedCount(), 6);
	CheckPlaced(TEXT("Redone"));
	TestEqual(TEXT("Cleared"), Importer->ClearGenerated(), 6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportFloors, "CrowdCrush.SiteImport.Floors", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportFloors::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)
		|| !TestNotNull(TEXT("Site import exists"), Importer)) return false;
	SettleUndo(*UndoRedoSystem);
	const int32 FloorType = Layout->FindObjectType(TEXT("Floor"));
	if (!TestTrue(TEXT("The layout has floors"), FloorType != INDEX_NONE)) return false;

	// Two floors side by side as PunggolCoast.dxf has them (mm): the lower round the drawing's (0, 0), the upper 40 m to
	// its right with its floor drawn on A-FLOR; a section box between them in the area list
	FDxfDrawing Drawing;
	FString Error, Message;
	const FString UpperFloor = DxfPolyline(TEXT("A-FLOR"), { FVector(35000, -3000, 0), FVector(45000, -3000, 0), FVector(45000, 3000, 0), FVector(35000, 3000, 0) }, true);
	SiteImport::ParseDxf(DxfDocument(DxfViewAt(-5000, -3000, 10000, 6000) + DxfViewAt(35000, -3000, 10000, 6000) + UpperFloor), Drawing, Error);
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Floors.dxf"), FString());
	TestTrue(TEXT("Roles guessed"), SiteImport::GetLayerRole(Importer->GetDrawingSettings(), TEXT("A-WALL")) == EDxfLayerRole::Walls
		&& SiteImport::GetLayerRole(Importer->GetDrawingSettings(), TEXT("A-FLOR")) == EDxfLayerRole::Floors
		&& SiteImport::GetLayerRole(Importer->GetDrawingSettings(), TEXT("A-STAIR")) == EDxfLayerRole::Stairs);	// its lines (DxfViewAt) are no rectangles: no stairs
	Importer->SetUseDrawingOrigin(true);
	const int32 PlatformAreaIndex = Importer->AddArea(FVector2D(-6000, -4000), FVector2D(6000, 4000), EImportAreaKind::Top, TEXT("Platform"));
	const int32 SectionAreaIndex = Importer->AddArea(FVector2D(60000, -4000), FVector2D(70000, 4000), EImportAreaKind::Side, TEXT("Section"));
	int32 ConcourseAreaIndex = Importer->AddArea(FVector2D(34000, -4000), FVector2D(46000, 4000), EImportAreaKind::Top, TEXT("Concourse"));
	if (!TestTrue(TEXT("Two floors and a section, the platform the main floor"), PlatformAreaIndex == 0 && SectionAreaIndex == 1
		&& ConcourseAreaIndex == 2 && Importer->GetImportArea() == PlatformAreaIndex)) return false;

	// Both at 0 m, unshifted: walls from both plans, where they're drawn, and the upper one's drawn floor at 0 m (the
	// level's own floor may carry no navmesh)
	Importer->UpdatePreview(true);
	TestTrue(TEXT("Both plans build"), Importer->IsPreviewOk() && Importer->GetPreviewWallCount() == 8 && Importer->GetPreviewSlabCount() == 1);
	TestEqual(TEXT("Two floors"), Importer->GetPreviewFloors().Num(), 2);
	TestEqual(TEXT("A picture for the other floor"), Importer->GetFloorUnderlays().Num(), 1);

	// The concourse 6 m up and 40 m back to the left: on top of the platform, on a slab from its drawn floor
	TestTrue(TEXT("Height set"), Importer->SetFloorHeight(ConcourseAreaIndex, 6.0));
	TestTrue(TEXT("A floor's height makes the preview due"), Importer->IsPreviewPending());
	TestTrue(TEXT("Shift set"), Importer->SetFloorShift(ConcourseAreaIndex, FVector2D(-40.0, 0.0)));
	FImportArea Renamed = Importer->GetAreas()[ConcourseAreaIndex];
	Importer->UpdatePreview(true);
	Renamed.Name = TEXT("Upper concourse");
	Importer->SetArea(ConcourseAreaIndex, Renamed);
	TestFalse(TEXT("Renaming a floor: not due"), Importer->IsPreviewPending());
	Importer->UpdatePreview(true);
	if (!TestTrue(TEXT("Builds"), Importer->IsPreviewOk())) return false;
	TestTrue(TEXT("8 walls and the drawn slab"), Importer->GetPreviewWallCount() == 8 && Importer->GetPreviewSlabCount() == 1);
	TestTrue(TEXT("Says so per floor"), Importer->GetPreviewFloors().Num() == 2 && Importer->GetPreviewFloors()[1].SlabCount == 1
		&& Importer->GetPreviewFloors()[1].bSlabsFromDrawing && Importer->GetPreviewFloors()[1].FloorHeight == 6.0);
	// Its name as built (renaming doesn't rebuild): the panel takes the area's name now through its index
	TestEqual(TEXT("...as one line"), USiteImportSubsystem::DescribeFloor(Importer->GetPreviewFloors()[1]),
		FString(TEXT("Concourse 6 m: 4 walls, 1 slab (Floors layers)")));
	TestEqual(TEXT("...with its area"), Importer->GetPreviewFloors()[1].AreaIndex, ConcourseAreaIndex);
	TestTrue(TEXT("...and in the message"), Importer->GetPreviewMessage().Contains(TEXT("on 2 floors")));
	TestEqual(TEXT("Slab outlines"), Importer->GetPreviewSlabCorners().Num(), 4);
	// The overview shows each floor's walls on the plan they're drawn on
	auto IsOnItsPlan = [Importer](const TArray<FVector2D>& Overview) {
		bool bOnTheirPlans = true;
		for (const FVector2D& Corner : Overview) {
			const FVector2D Source = Importer->OverviewToSource(Corner);
			bOnTheirPlans &= (Source.X > -6000.0 && Source.X < 6000.0) || (Source.X > 34000.0 && Source.X < 46000.0);
		}
		return bOnTheirPlans;
	};
	TestTrue(TEXT("Previewed on their own plans"), IsOnItsPlan(Importer->GetPreviewOverviewCorners()) && Importer->GetPreviewOverviewCorners().Num() == 32);
	const TArray<AFloorplanUnderlay*> FloorPictures = Importer->GetFloorUnderlays();
	TestTrue(TEXT("The concourse's picture over the platform, 6 m up"), FloorPictures.Num() == 1
		&& FloorPictures[0]->GetActorLocation().Equals(FVector(0.0, 0.0, 600.0), 1.0));

	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	TestTrue(TEXT("...saying so"), Message.StartsWith(TEXT("Placed 8 walls and 1 slab ")));
	TestEqual(TEXT("Walls and slab generated"), Importer->GetGeneratedCount(), 9);
	// Where each is, and whether it fills underneath for the navmesh: not on the upper floor, or the platform below goes
	auto CheckGenerated = [&](const TCHAR* When) {
		int32 PlatformWallCount = 0, ConcourseWallCount = 0, SlabsUnderConcourse = 0, FillingAbove = 0, NotFillingBelow = 0;
		for (AActor* Actor : Importer->GetGeneratedActors()) {
			const FVector Location = Actor->GetActorLocation();
			const double Bottom = Location.Z - ULayoutEditorSystem::GetPivotHeightAboveBase(*Actor);
			const bool bFills = CastChecked<AStaticMeshActor>(Actor)->GetStaticMeshComponent()->bFillCollisionUnderneathForNavmesh;
			FillingAbove += Bottom > 100.0 && bFills ? 1 : 0;
			NotFillingBelow += Bottom < 1.0 && !bFills ? 1 : 0;
			if (Layout->GetObjects()[Layout->FindObject(Actor)].TypeIndex == FloorType) {
				const FVector Size = ULayoutEditorSystem::GetBlockSize(*CastChecked<AStaticMeshActor>(Actor));
				const bool bUnder = FMath::IsNearlyEqual(Bottom + Size.Z * 100.0, 600.0, 0.5) && FVector2D(Location.X, Location.Y).Equals(FVector2D::ZeroVector, 1.0)
					&& ((FMath::IsNearlyEqual(Size.X, 10.0, 0.01) && FMath::IsNearlyEqual(Size.Y, 6.0, 0.01)) || (FMath::IsNearlyEqual(Size.X, 6.0, 0.01) && FMath::IsNearlyEqual(Size.Y, 10.0, 0.01)));
				SlabsUnderConcourse += bUnder ? 1 : 0;
				continue;
			}
			// Every wall over the platform's room (the drawing's right is world +Y)
			const bool bOverPlatform = FMath::Abs(Location.Y) < 600.0 && FMath::Abs(Location.X) < 400.0;
			PlatformWallCount += bOverPlatform && FMath::IsNearlyZero(Bottom, 0.5) ? 1 : 0;
			ConcourseWallCount += bOverPlatform && FMath::IsNearlyEqual(Bottom, 600.0, 0.5) ? 1 : 0;
		}
		TestTrue(FString::Printf(TEXT("%s: 4 walls on the platform, 4 on the concourse over it, the slab under the concourse's walls"), When),
			PlatformWallCount == 4 && ConcourseWallCount == 4 && SlabsUnderConcourse == 1);
		TestTrue(FString::Printf(TEXT("%s: only the platform's walls fill underneath for the navmesh"), When), FillingAbove == 0 && NotFillingBelow == 0);
	};
	CheckGenerated(TEXT("Generated"));

	// One Ctrl+Z for all of it
	SettleUndo(*UndoRedoSystem);
	TestTrue(TEXT("Undone"), UndoRedoSystem->Undo().bApplied);
	TestEqual(TEXT("...walls and slab gone"), Layout->GetPlacedObjectCount(), 0);
	TestTrue(TEXT("Redone"), UndoRedoSystem->Redo().bApplied);
	TestEqual(TEXT("...back, generated"), Importer->GetGeneratedCount(), 9);
	CheckGenerated(TEXT("Redone"));
	TestTrue(TEXT("Generates again"), Importer->Generate(Message));
	TestTrue(TEXT("...replacing them"), Importer->GetGeneratedCount() == 9 && Layout->GetPlacedObjectCount() == 9 && Message.Contains(TEXT("replacing 9")));

	// Removing the section before the concourse: its picture still follows its floor (the area indices moved)
	Importer->RemoveArea(SectionAreaIndex);
	ConcourseAreaIndex = 1;
	TestTrue(TEXT("Section removed"), Importer->GetAreas().Num() == 2 && Importer->GetAreas()[ConcourseAreaIndex].FloorHeight == 6.0);
	TestTrue(TEXT("...the concourse's picture still 6 m up over the platform"), Importer->GetFloorUnderlays().Num() == 1
		&& Importer->GetFloorUnderlays()[0]->GetActorLocation().Equals(FVector(0.0, 0.0, 600.0), 1.0));
	Importer->SetFloorHeight(ConcourseAreaIndex, 7.0);
	TestTrue(TEXT("...and moves with it"), Importer->GetFloorUnderlays()[0]->GetActorLocation().Equals(FVector(0.0, 0.0, 700.0), 1.0));
	Importer->SetFloorHeight(ConcourseAreaIndex, 6.0);

	// No floor drawn: one slab under its walls; at 0 m: none
	FDxfSettings Settings = Importer->GetDrawingSettings();
	SiteImport::SetLayerRole(Settings, TEXT("A-FLOR"), EDxfLayerRole::Ignore);
	Importer->SetDrawingSettings(Settings);
	Importer->UpdatePreview(true);
	TestTrue(TEXT("Without the Floors layer: one slab under the walls"), Importer->IsPreviewOk() && Importer->GetPreviewSlabCount() == 1
		&& !Importer->GetPreviewFloors()[1].bSlabsFromDrawing);
	Importer->SetFloorHeight(ConcourseAreaIndex, 0.0);
	Importer->UpdatePreview(true);
	TestEqual(TEXT("At 0 m: on the level's floor, no slab"), Importer->GetPreviewSlabCount(), 0);
	Importer->SetFloorHeight(ConcourseAreaIndex, 6.0);

	// The main floor raised and shifted: its picture, the floor clicks and the keep area outline go with it
	Importer->SetFloorHeight(PlatformAreaIndex, 2.0);
	Importer->SetFloorShift(PlatformAreaIndex, FVector2D(10.0, 0.0));
	TestEqual(TEXT("Floor clicks land on the main floor"), Importer->GetMainPictureZ(), 200.0 + AFloorplanUnderlay::HeightAboveGround);
	TestTrue(TEXT("Its picture is there"), Importer->GetUnderlay()->GetActorLocation().Equals(FVector(0.0, 1000.0, 200.0), 1.0));
	TArray<FVector> KeepCorners;
	FBox KeepBox(ForceInit);
	if (Importer->GetKeepAreaWorldCorners(KeepCorners)) {
		for (const FVector& Corner : KeepCorners) {
			KeepBox += Corner;
		}
	}
	TestTrue(TEXT("Its area's outline too"), KeepBox.IsValid && KeepBox.Min.Equals(FVector(-400.0, 400.0, 202.0), 1.0) && KeepBox.Max.Equals(FVector(400.0, 1600.0, 202.0), 1.0));
	Importer->UpdatePreview(true);
	TestTrue(TEXT("...its walls previewed on its own plan"), Importer->IsPreviewOk() && IsOnItsPlan(Importer->GetPreviewOverviewCorners()));
	Importer->SetFloorShift(PlatformAreaIndex, FVector2D::ZeroVector);
	Importer->SetFloorHeight(PlatformAreaIndex, 0.0);

	// A floor with nothing in it refuses the whole Generate, naming it, and keeps what there is
	const int32 MezzanineAreaIndex = Importer->AddArea(FVector2D(100000, 0), FVector2D(110000, 5000), EImportAreaKind::Top, TEXT("Mezzanine"));
	TestTrue(TEXT("A third floor"), MezzanineAreaIndex == 2);
	Importer->UpdatePreview(true);
	TestFalse(TEXT("...that has no walls: not OK"), Importer->IsPreviewOk());
	TestTrue(TEXT("...naming it"), Importer->GetPreviewMessage().StartsWith(TEXT("Mezzanine:")));
	TestFalse(TEXT("Generate refuses"), Importer->Generate(Message));
	TestEqual(TEXT("...keeping the walls and slab there are"), Importer->GetGeneratedCount(), 9);
	Importer->RemoveArea(MezzanineAreaIndex);

	TestTrue(TEXT("Clear takes the slab too"), Importer->ClearGenerated() == 9 && Layout->GetPlacedObjectCount() == 0);

	// Heights and shifts are clamped, and saved with the settings
	TArray<FImportArea> Odd = { { TEXT("Odd"), FBox2D(FVector2D(0, 0), FVector2D(10, 10)), EImportAreaKind::Top } };
	Odd[0].FloorHeight = FMath::Sqrt(-1.0);	// not a number
	Odd[0].Shift = FVector2D(1e9, -1e9);
	int32 ImportArea = 0;
	FBox2D Keep(ForceInit);
	SiteImport::SanitizeImportAreas(Odd, ImportArea, Keep);
	TestTrue(TEXT("Not a number: 0; huge: the most"), Odd[0].FloorHeight == 0.0
		&& Odd[0].Shift.Equals(FVector2D(SiteImport::MaxFloorShiftMetres, -SiteImport::MaxFloorShiftMetres)));
	FString Json;
	FJsonObjectConverter::UStructToJsonObjectString(Importer->GetDrawingSettings(), Json);
	FDxfSettings Read;
	TestTrue(TEXT("Reads back"), FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Read));
	TestTrue(TEXT("Heights and shifts kept"), Read.Areas.Num() == 2 && Read.Areas[1].FloorHeight == 6.0 && Read.Areas[1].Shift == FVector2D(-40.0, 0.0));

	// A picture: each top area a floor as well, the upper one on a slab under its walls
	Importer->SetFloorplan(RoomImage(200, 100, 8, 40), TEXT("Room.png"));
	Importer->UpdatePreview(true);
	const int32 OneFloorWallCount = Importer->GetPreviewWallCount();
	Importer->AddArea(FVector2D(0, 0), FVector2D(1, 1), EImportAreaKind::Top);
	Importer->AddArea(FVector2D(0, 0), FVector2D(1, 1), EImportAreaKind::Top);
	Importer->SetFloorHeight(1, 4.0);
	Importer->UpdatePreview(true);
	TestTrue(TEXT("A picture's two floors: twice the walls, one slab"), Importer->IsPreviewOk() && Importer->GetPreviewWallCount() == 2 * OneFloorWallCount
		&& Importer->GetPreviewSlabCount() == 1);
	TestEqual(TEXT("...and its part shown for the other floor"), Importer->GetFloorUnderlays().Num(), 1);
	Importer->ClearFloorplan();
	TestEqual(TEXT("No floorplan: no floors' pictures"), Importer->GetFloorUnderlays().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportFloorAlignmentMaths, "CrowdCrush.SiteImport.FloorAlignment.ShiftMaths", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportFloorAlignmentMaths::RunTest(const FString& Parameters) {
	// A drawing in mm: X right, Y up, a thousandth of a metre each
	const FVector2D Millimetres = SiteImport::GetDrawingMetresPerSourceUnit(0.001);
	TestTrue(TEXT("A drawing's units both ways"), Millimetres.Equals(FVector2D(0.001, 0.001), 1e-12));
	// A column drawn at (38, -1.5) m on the concourse plan is at (-2, -1.5) m on the platform's: 40 m back to the left
	TestTrue(TEXT("A plan drawn 40 m right: -40, 0"),
		SiteImport::GetAlignedShift(FVector2D::ZeroVector, FVector2D(38000, -1500), FVector2D(-2000, -1500), Millimetres).Equals(FVector2D(-40.0, 0.0), 1e-9));
	TestTrue(TEXT("The reference floor's own shift added"),
		SiteImport::GetAlignedShift(FVector2D(1.0, 2.0), FVector2D(38000, -1500), FVector2D(-2000, -1500), Millimetres).Equals(FVector2D(-39.0, 2.0), 1e-9));

	// A picture 50 m wide (world Y) and 20 m high (world X), its fractions' Y down: up is -Y
	const FVector2D Picture = SiteImport::GetPictureMetresPerSourceUnit(FVector2D(20.0, 50.0));
	TestTrue(TEXT("A picture's fractions: its width right, its height up (Y down)"), Picture.Equals(FVector2D(50.0, -20.0), 1e-12));
	// The reference's point half the width to the left and a quarter of the height lower: left 25 m, down 5 m
	TestTrue(TEXT("A picture's shift"), SiteImport::GetAlignedShift(FVector2D::ZeroVector, FVector2D(0.75, 0.25), FVector2D(0.25, 0.5), Picture)
		.Equals(FVector2D(-25.0, -5.0), 1e-9));

	// The ghost: the floor's lines moved by it lie over the reference's
	const FVector2D Offset = SiteImport::GetShiftOffsetInSourceUnits(FVector2D(-40.0, 0.0), FVector2D::ZeroVector, Millimetres);
	TestTrue(TEXT("The ghost 40 m to the left, in mm"), Offset.Equals(FVector2D(-40000.0, 0.0), 1e-6));
	TestTrue(TEXT("...the column on the platform's"), (FVector2D(38000, -1500) + Offset).Equals(FVector2D(-2000, -1500), 1e-6));
	TestTrue(TEXT("A picture's ghost undoes its shift"), (FVector2D(0.75, 0.25)
		+ SiteImport::GetShiftOffsetInSourceUnits(FVector2D(-25.0, -5.0), FVector2D::ZeroVector, Picture)).Equals(FVector2D(0.25, 0.5), 1e-9));
	TestTrue(TEXT("No units: no ghost"), SiteImport::GetShiftOffsetInSourceUnits(FVector2D(-40.0, 0.0), FVector2D::ZeroVector, FVector2D::ZeroVector).IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportFloorAlignmentSnap, "CrowdCrush.SiteImport.FloorAlignment.Snap", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportFloorAlignmentSnap::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	// A 10 x 6 m room (mm) with a column, two grid lines crossing at (0, 0) and a 3 x 2 m floor outline (not a column)
	const FString Entities = DxfViewAt(-5000, -3000, 10000, 6000) + DxfCircle(TEXT("A-COLS"), -2000, -1500, 450)
		+ DxfLine(TEXT("S-GRID"), -4000, 0, 4000, 0) + DxfLine(TEXT("S-GRID"), 0, -2500, 0, 2500) + DxfRectangle(TEXT("A-FLOR"), 1000, 500, 4000, 2500)
		+ DxfViewAt(35000, -3000, 10000, 6000);
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities), Drawing, Error))) return false;
	const FBox2D Platform(FVector2D(-6000, -4000), FVector2D(6000, 4000));
	const FFloorAlignmentGeometry Geometry = SiteImport::FindAlignmentGeometry(Drawing, Platform, 0.001);
	TestTrue(TEXT("The box kept"), SiteImport::IsSameBox(Geometry.Box, Platform));
	TestTrue(TEXT("The platform's lines only"), !Geometry.SegmentIndices.IsEmpty() && Geometry.SegmentIndices.Num() < Drawing.Segments.Num());
	TestTrue(TEXT("No point found off the platform"), !Geometry.SnapPoints.ContainsByPredicate([&Platform](const FVector2D& Point) { return !Platform.IsInsideOrOn(Point); }));

	auto Snap = [&](const FVector2D& Click, double Tolerance) {
		FVector2D Out(-1.0, -1.0);
		return SiteImport::SnapToAlignmentPoint(Drawing, Geometry, Click, Tolerance, Out) ? TOptional<FVector2D>(Out) : TOptional<FVector2D>();
	};
	const TOptional<FVector2D> Corner = Snap(FVector2D(-4990, -2990), 50.0);
	TestTrue(TEXT("A wall's end: the room's corner"), Corner.IsSet() && Corner->Equals(FVector2D(-5000, -3000), 1e-6));
	const TOptional<FVector2D> Column = Snap(FVector2D(-2010, -1490), 50.0);
	TestTrue(TEXT("A column's middle"), Column.IsSet() && Column->Equals(FVector2D(-2000, -1500), 1e-3));
	const TOptional<FVector2D> Crossing = Snap(FVector2D(10, -10), 50.0);
	TestTrue(TEXT("Grid lines' crossing"), Crossing.IsSet() && Crossing->Equals(FVector2D(0, 0), 1e-6));
	TestFalse(TEXT("A floor outline's middle isn't a point (wider than a column)"), Snap(FVector2D(2500, 1500), 50.0).IsSet());
	TestFalse(TEXT("Nothing near: none"), Snap(FVector2D(-4900, -2900), 50.0).IsSet());
	TestFalse(TEXT("Another plan's corner isn't this one's"), Snap(FVector2D(35000, -3000), 50.0).IsSet());
	TestFalse(TEXT("No tolerance: none"), Snap(FVector2D(-5000, -3000), 0.0).IsSet());
	TestTrue(TEXT("No box: no points"), SiteImport::FindAlignmentGeometry(Drawing, FBox2D(ForceInit), 0.001).SnapPoints.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportAlignFloor, "CrowdCrush.SiteImport.FloorAlignment.AlignFloor", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportAlignFloor::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;

	// Two plans side by side as PunggolCoast.dxf has them (mm), each with a column at the same place in it
	const FString Entities = DxfViewAt(-5000, -3000, 10000, 6000) + DxfCircle(TEXT("A-COLS"), -2000, -1500, 450)
		+ DxfViewAt(35000, -3000, 10000, 6000) + DxfCircle(TEXT("A-COLS"), 38000, -1500, 450);
	FDxfDrawing Drawing;
	FString Error, Message;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities), Drawing, Error))) return false;
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Align.dxf"), FString());
	Importer->SetUseDrawingOrigin(true);
	const int32 Platform = Importer->AddArea(FVector2D(-6000, -4000), FVector2D(6000, 4000), EImportAreaKind::Top, TEXT("Platform"));
	const int32 Section = Importer->AddArea(FVector2D(60000, -4000), FVector2D(70000, 4000), EImportAreaKind::Side, TEXT("Section"));
	const int32 Concourse = Importer->AddArea(FVector2D(34000, -4000), FVector2D(46000, 4000), EImportAreaKind::Top, TEXT("Concourse"));
	if (!TestTrue(TEXT("Two floors and a section"), Platform == 0 && Section == 1 && Concourse == 2)) return false;
	TestTrue(TEXT("Metres per mm"), Importer->GetPlanMetresPerSourceUnit().Equals(FVector2D(0.001, 0.001), 1e-12));
	TestFalse(TEXT("A floor's points"), Importer->GetAlignmentGeometry(Concourse).SnapPoints.IsEmpty());
	TestTrue(TEXT("...a side view has none"), Importer->GetAlignmentGeometry(Section).SnapPoints.IsEmpty());
	FVector2D Snapped;
	TestTrue(TEXT("Snaps to the concourse's column"), Importer->SnapToAlignmentPoint(Concourse, FVector2D(38010, -1490), 50.0, Snapped)
		&& Snapped.Equals(FVector2D(38000, -1500), 1e-3));

	// Refused, changing nothing: the same floor, a side view, a point off its floor, a shift past the most
	auto Shifts = [Importer, Platform, Concourse]() { return TArray<FVector2D>{ Importer->GetAreas()[Platform].Shift, Importer->GetAreas()[Concourse].Shift }; };
	const TArray<FVector2D> Before = Shifts();
	TestFalse(TEXT("Same floor: refused"), Importer->AlignFloor(Concourse, FVector2D(38000, -1500), Concourse, FVector2D(39000, -1500), Message));
	TestTrue(TEXT("...saying so"), Message.Contains(TEXT("another floor")));
	TestFalse(TEXT("A side view: refused"), Importer->AlignFloor(Concourse, FVector2D(38000, -1500), Section, FVector2D(65000, 0), Message));
	TestFalse(TEXT("A point off its floor: refused"), Importer->AlignFloor(Concourse, FVector2D(0, 0), Platform, FVector2D(-2000, -1500), Message));
	TestTrue(TEXT("...nothing changed"), Shifts() == Before);

	// The concourse's column on the platform's: 40 m back to the left, its picture over the platform
	TestTrue(TEXT("Aligned"), Importer->AlignFloor(Concourse, FVector2D(38000, -1500), Platform, FVector2D(-2000, -1500), Message));
	TestTrue(TEXT("...to -40, 0"), Importer->GetAreas()[Concourse].Shift.Equals(FVector2D(-40.0, 0.0), 1e-9));
	TestTrue(TEXT("...the platform unmoved"), Importer->GetAreas()[Platform].Shift.IsZero());
	TestTrue(TEXT("...saying so"), Message.StartsWith(TEXT("Concourse shifted -40.00, 0.00 m (was 0.00, 0.00): lined up with Platform")));
	TestTrue(TEXT("Its ghost 40 m left on the platform's plan"), Importer->GetFloorOffsetOntoPlan(Concourse, Platform).Equals(FVector2D(-40000.0, 0.0), 1e-6));
	TestTrue(TEXT("...none for a side view"), Importer->GetFloorOffsetOntoPlan(Concourse, Section).IsZero());
	const TArray<AFloorplanUnderlay*> FloorPictures = Importer->GetFloorUnderlays();
	TestTrue(TEXT("The concourse's picture over the platform"), FloorPictures.Num() == 1 && FloorPictures[0]->GetActorLocation().Equals(FVector::ZeroVector, 1.0));

	// Past the most: the platform lined up with a concourse 1990 m away would be 2030 m out
	TestTrue(TEXT("Concourse moved far"), Importer->SetFloorShift(Concourse, FVector2D(1990.0, 0.0)));
	TestFalse(TEXT("Past the most: refused"), Importer->AlignFloor(Platform, FVector2D(-2000, -1500), Concourse, FVector2D(38000, -1500), Message));
	TestTrue(TEXT("...the platform unmoved"), Importer->GetAreas()[Platform].Shift.IsZero());

	// The points follow the box: the concourse's box moved off its column snaps to it no more; with the platform removed,
	// the concourse (now index 1) snaps to its own points
	FImportArea Smaller = Importer->GetAreas()[Concourse];
	Smaller.Box = FBox2D(FVector2D(34000, 0), FVector2D(46000, 4000));
	TestTrue(TEXT("Box made smaller"), Importer->SetArea(Concourse, Smaller));
	TestFalse(TEXT("...its column left out"), Importer->SnapToAlignmentPoint(Concourse, FVector2D(38010, -1490), 50.0, Snapped));
	Importer->RemoveArea(Platform);
	const int32 MovedConcourse = Concourse - 1;
	TestTrue(TEXT("Removed: the concourse's corner at its new index"), Importer->SnapToAlignmentPoint(MovedConcourse, FVector2D(35010, 2990), 50.0, Snapped)
		&& Snapped.Equals(FVector2D(35000, 3000), 1e-6));
	const int32 MovedSection = Section - 1;
	TestFalse(TEXT("...the platform's index now the section's: no points there"), Importer->SnapToAlignmentPoint(MovedSection, FVector2D(-2010, -1490), 50.0, Snapped));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportAlignPictureFloor, "CrowdCrush.SiteImport.FloorAlignment.Picture", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportAlignPictureFloor::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;

	// A picture 10 m wide and 5 m high (200 x 100 px at 5 cm), its left and right halves two floors
	FFloorplanSettings Settings;
	Settings.MetresPerPixel = 0.05;
	Importer->SetSettings(Settings);
	Importer->SetFloorplan(CrowdCrushTests::RoomImage(200, 100, 8, 40), TEXT("Room.png"));
	const int32 Left = Importer->AddArea(FVector2D(0.0, 0.0), FVector2D(0.5, 1.0), EImportAreaKind::Top, TEXT("Left"));
	const int32 Right = Importer->AddArea(FVector2D(0.5, 0.0), FVector2D(1.0, 1.0), EImportAreaKind::Top, TEXT("Right"));
	if (!TestTrue(TEXT("Two floors, the left the main one"), Left == 0 && Right == 1 && Importer->GetImportArea() == Left)) return false;
	TestTrue(TEXT("Metres per fraction: the width right, the height up (Y down)"), Importer->GetPlanMetresPerSourceUnit().Equals(FVector2D(10.0, -5.0), 1e-9));
	TestTrue(TEXT("A picture has no points to snap to"), Importer->GetAlignmentGeometry(Right).SnapPoints.IsEmpty());

	// The right half's middle onto the left half's: 5 m back to the left, its picture over the left half's
	FString Message;
	TestTrue(TEXT("Aligned"), Importer->AlignFloor(Right, FVector2D(0.75, 0.5), Left, FVector2D(0.25, 0.5), Message));
	TestTrue(TEXT("...5 m to the left"), Importer->GetAreas()[Right].Shift.Equals(FVector2D(-5.0, 0.0), 1e-9));
	auto RightPictureAt = [Importer](const FVector2D& WorldXYCm) {
		const TArray<AFloorplanUnderlay*> Pictures = Importer->GetFloorUnderlays();
		return Pictures.Num() == 1 && FVector2D(Pictures[0]->GetActorLocation()).Equals(WorldXYCm, 1.0);
	};
	TestTrue(TEXT("...its picture on the left half's middle"), RightPictureAt(FVector2D(0.0, -250.0)));

	// A point higher up on the right onto one lower on the left: down 2.5 m too (the picture's Y runs down, the plan's up)
	TestTrue(TEXT("Aligned again"), Importer->AlignFloor(Right, FVector2D(0.75, 0.25), Left, FVector2D(0.25, 0.75), Message));
	TestTrue(TEXT("...5 m left and 2.5 m down"), Importer->GetAreas()[Right].Shift.Equals(FVector2D(-5.0, -2.5), 1e-9));
	TestTrue(TEXT("...its picture moved down (world -X) with it"), RightPictureAt(FVector2D(-250.0, -250.0)));
	TestTrue(TEXT("Its offset onto the left half's plan undoes it"), (FVector2D(0.75, 0.25) + Importer->GetFloorOffsetOntoPlan(Right, Left))
		.Equals(FVector2D(0.25, 0.75), 1e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportSectionLevels, "CrowdCrush.SiteImport.Dxf.SectionLevels", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportSectionLevels::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	// A section in mm as PunggolCoast.dxf draws one: floors as 20 cm slabs, a wall's outline, a gantry's line on the upper
	// floor, an escalator's slope, and a line outside the side view
	const FString Section = DxfPolyline(TEXT("A-SECT"), { FVector(0, -200, 0), FVector(20000, -200, 0), FVector(20000, 0, 0), FVector(0, 0, 0) }, true)
		+ DxfPolyline(TEXT("A-SECT"), { FVector(2000, 5800, 0), FVector(18000, 5800, 0), FVector(18000, 6000, 0), FVector(2000, 6000, 0) }, true)
		+ DxfPolyline(TEXT("A-SECT"), { FVector(0, 0, 0), FVector(20000, 0, 0), FVector(20000, 3000, 0), FVector(0, 3000, 0) }, true)
		+ DxfLine(TEXT("A-SECT"), 8000, 6100, 9000, 6100)
		+ DxfLine(TEXT("A-SECT"), 0, 0, 10000, 6000)
		+ DxfLine(TEXT("A-SECT"), 0, 20000, 10000, 20000);
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Section), Drawing, Error))) return false;
	const FBox2D SideBox(FVector2D(-500, -1000), FVector2D(20500, 8000));
	const TArray<FSectionLine> Lines = SiteImport::FindSectionLines(Drawing, SideBox);
	TestEqual(TEXT("Horizontal lines inside the side view only (not the slope, not the line outside)"), Lines.Num(), 7);
	TestTrue(TEXT("Nothing without a box"), SiteImport::FindSectionLines(Drawing, FBox2D(ForceInit)).IsEmpty());
	// A box round part of the section: the floors' lines that run through it kept, cut to it
	const TArray<FSectionLine> PartLines = SiteImport::FindSectionLines(Drawing, FBox2D(FVector2D(15000, -1000), FVector2D(17000, 8000)));
	TestTrue(TEXT("A box round part of it keeps the lines through it, cut to it"), PartLines.Num() == 6
		&& PartLines.ContainsByPredicate([](const FSectionLine& Line) { return Line.Y == 6000.0 && Line.MinX == 15000.0 && Line.MaxX == 17000.0; }));

	constexpr double MetresPerUnit = 0.001;
	auto Snap = [&](double X, double Y, double Tolerance = 100.0) {
		double Snapped = -1.0;
		return SiteImport::SnapToSectionLine(Lines, FVector2D(X, Y), Tolerance, MetresPerUnit, Snapped) ? Snapped : -1.0;
	};
	TestEqual(TEXT("A slab's bottom line gives its top"), Snap(10000, -190), 0.0);
	TestEqual(TEXT("...the upper slab's too"), Snap(10000, 5810), 6000.0);
	TestEqual(TEXT("Its top is its top"), Snap(10000, 6040), 6000.0);
	TestEqual(TEXT("A wall's top isn't pulled up to anything"), Snap(10000, 3010), 3000.0);
	TestEqual(TEXT("A short line over a long slab is a line of its own"), Snap(8500, 6090), 6100.0);
	TestEqual(TEXT("Nothing near"), Snap(10000, 4500), -1.0);
	TestEqual(TEXT("...or beyond a line's end"), Snap(19000, 6000), -1.0);

	// Section levels: added, heights from the datum, links followed through removals and sanitising
	TArray<FImportArea> Areas;
	Areas.Add({ TEXT("Platform"), FBox2D(FVector2D(0, 0), FVector2D(10, 10)), EImportAreaKind::Top });
	Areas.Add({ TEXT("Section"), FBox2D(FVector2D(20, 0), FVector2D(30, 10)), EImportAreaKind::Side });
	Areas.Add({ TEXT("Concourse"), FBox2D(FVector2D(40, 0), FVector2D(50, 10)), EImportAreaKind::Top });
	TestEqual(TEXT("Not on a top view"), SiteImport::AddSectionLevel(Areas[0], 0.0, MetresPerUnit), INDEX_NONE);
	TestTrue(TEXT("Three levels"), SiteImport::AddSectionLevel(Areas[1], 0.0, MetresPerUnit) == 0 && SiteImport::AddSectionLevel(Areas[1], 6000.0, MetresPerUnit) == 1
		&& SiteImport::AddSectionLevel(Areas[1], 11000.0, MetresPerUnit) == 2);
	TestEqual(TEXT("Not one within a centimetre of another"), SiteImport::AddSectionLevel(Areas[1], 6005.0, MetresPerUnit), INDEX_NONE);
	TestEqual(TEXT("Not one that isn't a number"), SiteImport::AddSectionLevel(Areas[1], FMath::Sqrt(-1.0), MetresPerUnit), INDEX_NONE);
	Areas[2].HeightFrom.SideAreaIndex = 1;
	Areas[2].HeightFrom.LevelIndex = 1;
	TestEqual(TEXT("A level's height"), SiteImport::GetSectionLevelHeight(Areas[1], 2, MetresPerUnit), 11.0);
	TestEqual(TEXT("...a line's at any height"), SiteImport::GetSectionHeightAtY(Areas[1], 3000.0, MetresPerUnit), 3.0);
	SiteImport::ApplySectionLevelHeights(Areas, MetresPerUnit);
	TestEqual(TEXT("A linked floor takes it"), Areas[2].FloorHeight, 6.0);
	Areas[1].DatumLevelIndex = 1;
	Areas[1].DatumHeight = 7.0;
	SiteImport::ApplySectionLevelHeights(Areas, MetresPerUnit);
	TestTrue(TEXT("Another datum: the others follow"), Areas[2].FloorHeight == 7.0 && SiteImport::GetSectionLevelHeight(Areas[1], 0, MetresPerUnit) == 1.0);
	SiteImport::RemoveSectionLevel(Areas, 1, 1, MetresPerUnit);
	TestTrue(TEXT("Removing the datum: the first level left is, at its height"), Areas[1].SectionLevels.Num() == 2 && Areas[1].DatumLevelIndex == 0
		&& Areas[1].DatumHeight == 1.0 && SiteImport::GetSectionLevelHeight(Areas[1], 1, MetresPerUnit) == 12.0);
	TestTrue(TEXT("...the floor given it keeps its height, typed"), !Areas[2].IsHeightFromLevel() && Areas[2].FloorHeight == 7.0);
	Areas[2].HeightFrom.SideAreaIndex = 1;
	Areas[2].HeightFrom.LevelIndex = 1;
	SiteImport::RemoveSectionLevel(Areas, 1, 0, MetresPerUnit);
	TestTrue(TEXT("Removing a level before a floor's: the link follows"), Areas[2].HeightFrom.LevelIndex == 0
		&& SiteImport::GetSectionLevelHeight(Areas[1], 0, MetresPerUnit) == 12.0);
	// Every level removed, then picked again: the first is the datum at 0 m, not at the height the last one had
	SiteImport::RemoveSectionLevel(Areas, 1, 0, MetresPerUnit);
	TestTrue(TEXT("No levels left"), Areas[1].SectionLevels.IsEmpty() && !Areas[2].IsHeightFromLevel());
	TestEqual(TEXT("...a line pointed at would be 0 m, as it's added"), SiteImport::GetSectionHeightAtY(Areas[1], 6000.0, MetresPerUnit), 0.0);
	TestEqual(TEXT("...picked again"), SiteImport::AddSectionLevel(Areas[1], 6000.0, MetresPerUnit), 0);
	TestEqual(TEXT("...the first is the datum at 0 m"), SiteImport::GetSectionLevelHeight(Areas[1], 0, MetresPerUnit), 0.0);
	Areas[2].HeightFrom.SideAreaIndex = 1;
	Areas[2].HeightFrom.LevelIndex = 0;
	int32 ImportArea = 0;
	SiteImport::RemoveImportArea(Areas, 0, ImportArea);
	TestTrue(TEXT("Removing an area before the section: the link follows"), Areas.Num() == 2 && Areas[1].HeightFrom.SideAreaIndex == 0 && ImportArea == INDEX_NONE);
	SiteImport::RemoveImportArea(Areas, 0, ImportArea);
	TestTrue(TEXT("Removing the section: the floor keeps its height, typed"), Areas.Num() == 1 && !Areas[0].IsHeightFromLevel() && Areas[0].FloorHeight == 7.0);

	// Sanitising: a dropped area or level before the linked ones, links to what isn't a side view's level, levels that aren't numbers
	TArray<FImportArea> Odd;
	Odd.Add({ TEXT("Not an area"), FBox2D(ForceInit), EImportAreaKind::Top });
	FImportArea& OddSection = Odd.Add_GetRef({ TEXT("Section"), FBox2D(FVector2D(20, 0), FVector2D(30, 10)), EImportAreaKind::Side });
	OddSection.SectionLevels = { { FMath::Sqrt(-1.0) }, { 6000.0 } };
	OddSection.DatumLevelIndex = 5;
	FImportArea& Linked = Odd.Add_GetRef({ TEXT("Linked"), FBox2D(FVector2D(0, 0), FVector2D(10, 10)), EImportAreaKind::Top });
	Linked.HeightFrom.SideAreaIndex = 1;
	Linked.HeightFrom.LevelIndex = 1;
	Linked.SectionLevels = { { 0.0 } };	// a top view with a level (left from when it was a side view): still not one to link to
	FImportArea& ToTop = Odd.Add_GetRef({ TEXT("To a top view"), FBox2D(FVector2D(0, 0), FVector2D(10, 10)), EImportAreaKind::Top });
	ToTop.HeightFrom.SideAreaIndex = 2;
	ToTop.HeightFrom.LevelIndex = 0;
	FImportArea& FromSide = Odd.Add_GetRef({ TEXT("A side view linked"), FBox2D(FVector2D(0, 0), FVector2D(10, 10)), EImportAreaKind::Side });
	FromSide.HeightFrom.SideAreaIndex = 1;
	FromSide.HeightFrom.LevelIndex = 1;
	FBox2D Keep(ForceInit);
	ImportArea = 2;
	SiteImport::SanitizeImportAreas(Odd, ImportArea, Keep);
	TestTrue(TEXT("The bad area and level dropped, the datum one of the levels"), Odd.Num() == 4 && Odd[0].SectionLevels.Num() == 1 && Odd[0].DatumLevelIndex == 0);
	TestTrue(TEXT("...the link follows both"), Odd[1].HeightFrom.SideAreaIndex == 0 && Odd[1].HeightFrom.LevelIndex == 0);
	TestTrue(TEXT("...links to a top view or from a side view undone"), !Odd[2].IsHeightFromLevel() && !Odd[3].IsHeightFromLevel());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportSectionHeights, "CrowdCrush.SiteImport.SectionHeights", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportSectionHeights::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;

	// The Floors test's two plans, and a section beside them: slabs at 0 and 6 m (mm)
	const FString UpperFloor = DxfPolyline(TEXT("A-FLOR"), { FVector(35000, -3000, 0), FVector(45000, -3000, 0), FVector(45000, 3000, 0), FVector(35000, 3000, 0) }, true);
	const FString Section = DxfPolyline(TEXT("A-SECT"), { FVector(60000, -200, 0), FVector(70000, -200, 0), FVector(70000, 0, 0), FVector(60000, 0, 0) }, true)
		+ DxfPolyline(TEXT("A-SECT"), { FVector(61000, 5800, 0), FVector(69000, 5800, 0), FVector(69000, 6000, 0), FVector(61000, 6000, 0) }, true);
	FDxfDrawing Drawing;
	FString Error;
	SiteImport::ParseDxf(DxfDocument(DxfViewAt(-5000, -3000, 10000, 6000) + DxfViewAt(35000, -3000, 10000, 6000) + UpperFloor + Section), Drawing, Error);
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Levels.dxf"), FString());
	Importer->SetUseDrawingOrigin(true);
	int32 Platform = Importer->AddArea(FVector2D(-6000, -4000), FVector2D(6000, 4000), EImportAreaKind::Top, TEXT("Platform"));
	int32 SectionArea = Importer->AddArea(FVector2D(59000, -1000), FVector2D(71000, 8000), EImportAreaKind::Side, TEXT("Section"));
	int32 Concourse = Importer->AddArea(FVector2D(34000, -4000), FVector2D(46000, 4000), EImportAreaKind::Top, TEXT("Concourse"));
	if (!TestTrue(TEXT("Areas"), Platform == 0 && SectionArea == 1 && Concourse == 2)) return false;
	Importer->SetFloorShift(Concourse, FVector2D(-40.0, 0.0));

	// Picking: the section's lines, a slab's bottom giving its top
	TestEqual(TEXT("The section's horizontal lines"), Importer->GetSectionLines(SectionArea).Num(), 4);
	TestTrue(TEXT("...none for a plan"), Importer->GetSectionLines(Platform).IsEmpty());
	double Y = -1.0;
	TestTrue(TEXT("A click near the lower slab's bottom"), Importer->SnapToSectionLine(SectionArea, FVector2D(65000, -180), 100.0, Y) && Y == 0.0);
	TestEqual(TEXT("...is a level, the datum at 0 m"), Importer->AddSectionLevel(SectionArea, Y), 0);
	TestTrue(TEXT("The upper slab"), Importer->SnapToSectionLine(SectionArea, FVector2D(65000, 5820), 100.0, Y) && Y == 6000.0);
	TestEqual(TEXT("...is the second"), Importer->AddSectionLevel(SectionArea, Y), 1);
	TestEqual(TEXT("...6 m up"), Importer->GetSectionLevelHeight(SectionArea, 1), 6.0);
	TestEqual(TEXT("The same level twice: refused"), Importer->AddSectionLevel(SectionArea, 6005.0), INDEX_NONE);
	TestEqual(TEXT("A level on a plan: refused"), Importer->AddSectionLevel(Platform, 0.0), INDEX_NONE);
	TestFalse(TEXT("A floor's height from a plan's 'level': refused"), Importer->SetFloorHeightFromLevel(Concourse, Platform, 0));
	TestFalse(TEXT("A section's height from a level: refused"), Importer->SetFloorHeightFromLevel(SectionArea, SectionArea, 1));

	// The concourse's height from the 6 m level: built as if typed
	Importer->UpdatePreview(true);
	TestTrue(TEXT("From the level"), Importer->SetFloorHeightFromLevel(Concourse, SectionArea, 1));
	TestTrue(TEXT("...its height the level's"), Importer->GetAreas()[Concourse].FloorHeight == 6.0 && Importer->GetAreas()[Concourse].IsHeightFromLevel());
	TestTrue(TEXT("...the preview due"), Importer->IsPreviewPending());
	Importer->UpdatePreview(true);
	TestTrue(TEXT("...and built at 6 m on its slab"), Importer->IsPreviewOk() && Importer->GetPreviewFloors().Num() == 2
		&& Importer->GetPreviewFloors()[1].FloorHeight == 6.0 && Importer->GetPreviewSlabCount() == 1);
	// Since 6b-2 a level can give Floors shapes their heights, whether or not a floor has it
	TestTrue(TEXT("Adding a level no floor has: due all the same"), Importer->AddSectionLevel(SectionArea, 3000.0) == 2 && Importer->IsPreviewPending());

	// The datum and the units move it
	TestTrue(TEXT("Datum at 1 m"), Importer->SetSectionDatum(SectionArea, 0, 1.0));
	TestEqual(TEXT("...the concourse follows"), Importer->GetAreas()[Concourse].FloorHeight, 7.0);
	TestTrue(TEXT("The 6 m line the datum at 6 m"), Importer->SetSectionDatum(SectionArea, 1, 6.0));
	TestTrue(TEXT("...the concourse at 6, the bottom line at 0"), Importer->GetAreas()[Concourse].FloorHeight == 6.0 && Importer->GetSectionLevelHeight(SectionArea, 0) == 0.0);
	FDxfSettings Settings = Importer->GetDrawingSettings();
	Settings.Units = 5;	// cm
	Importer->SetDrawingSettings(Settings);
	TestEqual(TEXT("Read as cm: the concourse is the datum, still 6 m"), Importer->GetAreas()[Concourse].FloorHeight, 6.0);
	TestTrue(TEXT("...the bottom line 60 m below it"), FMath::IsNearlyEqual(Importer->GetSectionLevelHeight(SectionArea, 0), -54.0, 1e-9));
	Settings.Units = -1;
	Importer->SetDrawingSettings(Settings);
	Importer->SetSectionDatum(SectionArea, 0, 0.0);
	TestEqual(TEXT("Back to mm, the datum at the bottom"), Importer->GetAreas()[Concourse].FloorHeight, 6.0);

	// Saved with the settings
	FString Json;
	FJsonObjectConverter::UStructToJsonObjectString(Importer->GetDrawingSettings(), Json);
	FDxfSettings Read;
	TestTrue(TEXT("Reads back"), FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Read));
	TestTrue(TEXT("Levels and links kept"), Read.Areas.Num() == 3 && Read.Areas[SectionArea].SectionLevels.Num() == 3
		&& Read.Areas[SectionArea].SectionLevels[1].Y == 6000.0 && Read.Areas[Concourse].HeightFrom.SideAreaIndex == SectionArea
		&& Read.Areas[Concourse].HeightFrom.LevelIndex == 1 && Read.Areas[Concourse].FloorHeight == 6.0);

	// Typing a height, choosing Typed, removing the level or the section: the floor keeps its height, typed
	TestTrue(TEXT("Typed"), Importer->SetFloorHeight(Concourse, 5.0) && !Importer->GetAreas()[Concourse].IsHeightFromLevel());
	Importer->SetFloorHeightFromLevel(Concourse, SectionArea, 1);
	TestTrue(TEXT("Typed again (the combo)"), Importer->SetFloorHeightFromLevel(Concourse, INDEX_NONE, INDEX_NONE)
		&& !Importer->GetAreas()[Concourse].IsHeightFromLevel() && Importer->GetAreas()[Concourse].FloorHeight == 6.0);
	Importer->SetFloorHeightFromLevel(Concourse, SectionArea, 1);
	// The section turned into a top view: no longer a section, so its floor is typed again at the height it had
	FImportArea Turned = Importer->GetAreas()[SectionArea];
	Turned.Kind = EImportAreaKind::Top;
	Importer->SetArea(SectionArea, Turned);
	TestTrue(TEXT("A section turned into a top view: the floor typed, 6 m"), !Importer->GetAreas()[Concourse].IsHeightFromLevel()
		&& Importer->GetAreas()[Concourse].FloorHeight == 6.0);
	Turned.Kind = EImportAreaKind::Side;
	Importer->SetArea(SectionArea, Turned);
	Importer->SetFloorHeightFromLevel(Concourse, SectionArea, 1);
	Importer->RemoveSectionLevel(SectionArea, 0);
	TestTrue(TEXT("A level before its own removed: still linked, still 6 m"), Importer->GetAreas()[Concourse].HeightFrom.LevelIndex == 0
		&& Importer->GetAreas()[Concourse].FloorHeight == 6.0);
	Importer->RemoveSectionLevel(SectionArea, 0);
	TestTrue(TEXT("Its level removed: typed, 6 m"), !Importer->GetAreas()[Concourse].IsHeightFromLevel() && Importer->GetAreas()[Concourse].FloorHeight == 6.0);
	const int32 Again = Importer->AddSectionLevel(SectionArea, 6000.0);
	Importer->SetFloorHeightFromLevel(Concourse, SectionArea, Again);
	Importer->RemoveArea(Platform);
	SectionArea = 0;
	Concourse = 1;
	TestTrue(TEXT("A plan before the section removed: still linked"), Importer->GetAreas()[Concourse].HeightFrom.SideAreaIndex == SectionArea);
	Importer->RemoveArea(SectionArea);
	TestTrue(TEXT("The section removed: typed, at the height it had"), Importer->GetAreas().Num() == 1
		&& !Importer->GetAreas()[0].IsHeightFromLevel() && Importer->GetAreas()[0].FloorHeight == 6.0);

	// A picture has no lines: no levels
	Importer->SetFloorplan(RoomImage(200, 100, 8, 40), TEXT("Room.png"));
	const int32 PictureSide = Importer->AddArea(FVector2D(0, 0), FVector2D(1, 1), EImportAreaKind::Side);
	TestTrue(TEXT("A picture's side view: no lines, no levels"), Importer->GetSectionLines(PictureSide).IsEmpty() && Importer->AddSectionLevel(PictureSide, 0.5) == INDEX_NONE);
	return true;
}

namespace CrowdCrushTests {
	/** A closed rectangle (drawing units) on a layer */
	FString DxfRect(const TCHAR* Layer, double X0, double Y0, double X1, double Y1) {
		return DxfPolyline(Layer, { FVector(X0, Y0, 0), FVector(X1, Y0, 0), FVector(X1, Y1, 0), FVector(X0, Y1, 0) }, true);
	}

	/** A slab 20 cm thick in a section (mm) whose top is at TopY, from X0 to X1 */
	FString DxfSectionSlab(double X0, double X1, double TopY) {
		return DxfRect(TEXT("A-SECT"), X0, TopY - 200.0, X1, TopY);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportSectionFit, "CrowdCrush.SiteImport.Dxf.SectionFit", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportSectionFit::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	// mm. A plan: a floor 100 m long along the plan's up, landings 4 m (at 3 m) and 8 m (at 6 m). A section beside it drawn
	// along the plan's up, 170 m to the right of it (section X = plan Y + 170000)
	const FString Plan = DxfRect(TEXT("A-FLOR"), -10000, -50000, 10000, 50000) + DxfRect(TEXT("A-FLOR"), -2000, 3000, 2000, 7000)
		+ DxfRect(TEXT("A-FLOR"), -2000, -40000, 2000, -32000);
	auto SectionOf = [](bool bMirrored) {
		auto X = [bMirrored](double PlanY) { return (bMirrored ? -PlanY : PlanY) + 170000.0; };
		return DxfSectionSlab(X(-50000), X(50000), 0) + DxfSectionSlab(FMath::Min(X(3000), X(7000)), FMath::Max(X(3000), X(7000)), 3000)
			+ DxfSectionSlab(FMath::Min(X(-40000), X(-32000)), FMath::Max(X(-40000), X(-32000)), 6000);
	};
	auto ParseAndFit = [](const FString& Section, FDxfSettings& OutSettings, FDxfDrawing& OutDrawing, int32 Units = 4) {
		FString Error;
		SiteImport::ParseDxf(DxfDocument(Section, Units), OutDrawing, Error);
		OutSettings = FDxfSettings();
		OutSettings.bUseDrawingOrigin = true;
		SiteImport::InitLayerRoles(OutDrawing, OutSettings);
		OutSettings.Areas.Add({ TEXT("Plan"), FBox2D(FVector2D(-20000, -60000), FVector2D(20000, 60000)), EImportAreaKind::Top });
		FImportArea& Side = OutSettings.Areas.Add_GetRef({ TEXT("Section"), FBox2D(FVector2D(100000, -1000), FVector2D(240000, 8000)), EImportAreaKind::Side });
		for (const double Y : { 0.0, 3000.0, 6000.0 }) {
			SiteImport::AddSectionLevel(Side, Y, 0.001);
		}
		OutSettings.Sanitize();
		return SiteImport::FitSectionDirection(OutDrawing, OutSettings, 1, SiteImport::FindSectionLines(OutDrawing, OutSettings.Areas[1].Box));
	};
	FDxfSettings Settings;
	FDxfDrawing Drawing;
	const FSectionFit Up = ParseAndFit(Plan + SectionOf(false), Settings, Drawing);
	TestTrue(TEXT("Along the plan's up, 170 m on, every shape meeting a level"), Up.Direction == ESectionDirection::Up
		&& FMath::IsNearlyEqual(Up.Offset, 170000.0, 1.0) && Up.NumShapes == 3 && Up.NumMatched == 3 && !Up.bAmbiguous && !Up.bTooManyPairs);

	// Each shape's levels and heights; the floor's own first; the largest shape's level for a floor with none
	const TArray<FSectionLine> Lines = SiteImport::FindSectionLines(Drawing, Settings.Areas[1].Box);
	const FShapeLevelMatches Matches = SiteImport::MatchShapesToLevels(Drawing, Settings, [&Lines](int32) { return TConstArrayView<FSectionLine>(Lines); });
	auto HeightOf = [&Matches](int32 ShapeIndex) {
		const TArray<FShapeLevelMatch>* Found = Matches.Find(ShapeIndex);
		return Found && Found->Num() == 1 ? (*Found)[0].Height : -1.0;
	};
	TestTrue(TEXT("The floor at 0 m, the landings at 3 and 6 m"), FMath::IsNearlyEqual(HeightOf(0), 0.0, 1e-6) && FMath::IsNearlyEqual(HeightOf(1), 3.0, 1e-6)
		&& FMath::IsNearlyEqual(HeightOf(2), 6.0, 1e-6));
	const FSectionLevelLink Largest = SiteImport::FindLargestShapeLevel(Drawing, Settings, Matches, 0);
	TestTrue(TEXT("The plan's largest shape: the 0 m level"), Largest.SideAreaIndex == 1 && Largest.LevelIndex == 0);
	TestFalse(TEXT("...none for a side view"), SiteImport::FindLargestShapeLevel(Drawing, Settings, Matches, 1).IsSet());
	TestFalse(TEXT("...none if another floor has that level"), SiteImport::FindLargestShapeLevel(Drawing, Settings, Matches, 0, { Largest }).IsSet());
	TestFalse(TEXT("...or is at its height"), SiteImport::FindLargestShapeLevel(Drawing, Settings, Matches, 0, {}, { 0.0 }).IsSet());
	const TArray<FShapeLevelMatch> Two = { { FSectionLevelLink(), 0.0 }, { FSectionLevelLink(), 6.0 } };
	TestTrue(TEXT("Of two levels, the one nearest the floor"), SiteImport::PickShapeLevel(Two, 5.0)->Height == 6.0 && SiteImport::PickShapeLevel(Two, 1.0)->Height == 0.0);
	TestNull(TEXT("...none of none"), SiteImport::PickShapeLevel(TArray<FShapeLevelMatch>(), 0.0));
	TestNull(TEXT("Never another floor's level: the floor keeps its own height"), SiteImport::PickShapeLevel({ Two[0] }, 6.0, { 0.0 }));
	TestTrue(TEXT("...unless it's this floor's too"), SiteImport::PickShapeLevel({ Two[0] }, 0.0, { 0.0 }) != nullptr);

	// Drawn mirrored: along the plan's down
	FDxfSettings MirroredSettings;
	FDxfDrawing MirroredDrawing;
	const FSectionFit Down = ParseAndFit(Plan + SectionOf(true), MirroredSettings, MirroredDrawing);
	TestTrue(TEXT("Mirrored: along the plan's down"), Down.Direction == ESectionDirection::Down && Down.NumMatched == 3
		&& FMath::IsNearlyEqual(Down.Offset, 170000.0, 1.0));

	// Chosen by hand: only that direction (along the plan's right only the two 4 m wide landings meet the 4 m line)
	Settings.Areas[1].SectionDirection = ESectionDirection::Right;
	const FSectionFit Right = SiteImport::FitSectionDirection(Drawing, Settings, 1, Lines);
	TestTrue(TEXT("Right, chosen: fewer shapes"), Right.Direction == ESectionDirection::Right && Right.NumMatched == 2);
	Settings.Areas[1].SectionDirection = ESectionDirection::Auto;

	// The plan's floor moved 10 m up: its true place is fitted, 10 m less on
	Settings.Areas[0].Shift = FVector2D(0.0, 10.0);
	const FSectionFit Shifted = SiteImport::FitSectionDirection(Drawing, Settings, 1, Lines);
	TestTrue(TEXT("A shifted floor: its true place"), Shifted.Direction == ESectionDirection::Up && Shifted.NumMatched == 3
		&& FMath::IsNearlyEqual(Shifted.Offset, 160000.0, 1.0));
	Settings.Areas[0].Shift = FVector2D::ZeroVector;

	// A slab's top drawn in two pieces still meets the floor's span
	FDxfSettings PiecesSettings;
	FDxfDrawing PiecesDrawing;
	const FString Pieces = Plan + DxfLine(TEXT("A-SECT"), 120000, 0, 170000, 0) + DxfLine(TEXT("A-SECT"), 170000, 0, 220000, 0);
	const FSectionFit PiecesFit = ParseAndFit(Pieces, PiecesSettings, PiecesDrawing);
	TestTrue(TEXT("A level line in pieces: joined"), PiecesFit.IsFound() && PiecesFit.NumMatched == 1);
	TestTrue(TEXT("...one shape of three: not certain"), PiecesFit.bAmbiguous);

	// Nothing meets a level: not found; no levels: not found
	Settings.Areas[1].SectionLevels.Reset();
	const FSectionFit NoLevels = SiteImport::FitSectionDirection(Drawing, Settings, 1, Lines);
	TestTrue(TEXT("No levels: not found, the shapes counted"), !NoLevels.IsFound() && NoLevels.NumShapes == 3);
	TestFalse(TEXT("Not a side view: not found"), SiteImport::FitSectionDirection(Drawing, Settings, 0, Lines).IsFound());

	// Saved by name; an unknown value read from a file is Auto
	TArray<FImportArea> Odd = { { TEXT("Section"), FBox2D(FVector2D(0, 0), FVector2D(10, 10)), EImportAreaKind::Side } };
	Odd[0].SectionDirection = static_cast<ESectionDirection>(42);
	int32 ImportArea = INDEX_NONE;
	FBox2D Keep(ForceInit);
	SiteImport::SanitizeImportAreas(Odd, ImportArea, Keep);
	TestTrue(TEXT("An unknown direction: Auto"), Odd[0].SectionDirection == ESectionDirection::Auto);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportShapeHeights, "CrowdCrush.SiteImport.ShapeHeights", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportShapeHeights::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;

	// As PunggolCoast.dxf (mm): a platform plan (floor 100 m along the plan's up, a 4 m landing at 3 m), a concourse plan
	// drawn 100 m to the right (floor 90 m long, an 8 m exit landing at 11 m, a 3 m shape no section line meets), and a
	// section below them drawn along the plan's up (section X = plan Y), its floors 100 m below its heights
	const FString Platform = DxfViewAt(-15000, -55000, 30000, 110000, 0) + DxfRect(TEXT("A-FLOR"), -10000, -50000, 10000, 50000)
		+ DxfRect(TEXT("A-FLOR"), -2000, 3000, 2000, 7000);
	const FString Concourse = DxfViewAt(85000, -55000, 30000, 110000, 0) + DxfRect(TEXT("A-FLOR"), 90000, -45000, 110000, 45000)
		+ DxfRect(TEXT("A-FLOR"), 98000, 50000, 102000, 58000) + DxfRect(TEXT("A-FLOR"), 112000, -20000, 114000, -17000);
	const FString Section = DxfSectionSlab(-50000, 50000, -100000) + DxfSectionSlab(3000, 7000, -97000) + DxfSectionSlab(-45000, 45000, -94000)
		+ DxfSectionSlab(50000, 58000, -89000);
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Platform + Concourse + Section), Drawing, Error))) return false;
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Landings.dxf"), FString());
	Importer->SetUseDrawingOrigin(true);
	const int32 PlatformArea = Importer->AddArea(FVector2D(-20000, -60000), FVector2D(20000, 60000), EImportAreaKind::Top, TEXT("Platform"));
	const int32 ConcourseArea = Importer->AddArea(FVector2D(80000, -60000), FVector2D(120000, 60000), EImportAreaKind::Top, TEXT("Concourse"));
	const int32 SectionArea = Importer->AddArea(FVector2D(-60000, -102000), FVector2D(70000, -85000), EImportAreaKind::Side, TEXT("Section"));
	if (!TestTrue(TEXT("Areas"), PlatformArea == 0 && ConcourseArea == 1 && SectionArea == 2)) return false;
	Importer->SetFloorShift(ConcourseArea, FVector2D(-100.0, 0.0));
	TestTrue(TEXT("Floors layers guessed"), SiteImport::GetLayerRole(Importer->GetDrawingSettings(), TEXT("A-FLOR")) == EDxfLayerRole::Floors);

	// Picking the levels: a floor with no height gets its largest shape's; a typed one keeps its own
	Importer->AddSectionLevel(SectionArea, -100000.0);
	TestTrue(TEXT("The 0 m level: the platform given it"), Importer->GetAreas()[PlatformArea].HeightFrom.LevelIndex == 0
		&& Importer->GetAreas()[PlatformArea].HeightFrom.SideAreaIndex == SectionArea);
	TestFalse(TEXT("...not the concourse (its floor isn't 100 m long)"), Importer->GetAreas()[ConcourseArea].IsHeightFromLevel());
	Importer->AddSectionLevel(SectionArea, -97000.0);
	Importer->SetFloorHeight(ConcourseArea, 4.0);
	Importer->AddSectionLevel(SectionArea, -94000.0);
	TestTrue(TEXT("The 6 m level: a typed concourse kept"), !Importer->GetAreas()[ConcourseArea].IsHeightFromLevel() && Importer->GetAreas()[ConcourseArea].FloorHeight == 4.0);
	Importer->SetFloorHeight(ConcourseArea, 0.0);
	Importer->SetSectionDirection(SectionArea, ESectionDirection::Auto);
	TestTrue(TEXT("At 0 m again, the direction chosen: given 6 m"), Importer->GetAreas()[ConcourseArea].HeightFrom.LevelIndex == 2
		&& FMath::IsNearlyEqual(Importer->GetAreas()[ConcourseArea].FloorHeight, 6.0, 1e-6));
	Importer->AddSectionLevel(SectionArea, -89000.0);
	const FSectionFit Fit = Importer->GetSectionFit(SectionArea);
	TestTrue(TEXT("Along the plans' up, 4 of 5 shapes"), Fit.Direction == ESectionDirection::Up && FMath::IsNearlyEqual(Fit.Offset, 0.0, 1.0)
		&& Fit.NumShapes == 5 && Fit.NumMatched == 4);

	// The slabs at their shapes' heights: the platform's floor at 0 m and landing at 3 m, the concourse at
	// 6 m with its exit landing at 11 m, the shape no line meets at the concourse's
	Importer->UpdatePreview(true);
	if (!TestTrue(TEXT("Builds"), Importer->IsPreviewOk() && Importer->GetPreviewFloors().Num() == 2)) return false;
	const FSiteImportFloor& PlatformFloor = Importer->GetPreviewFloors()[0];
	const FSiteImportFloor& ConcourseFloor = Importer->GetPreviewFloors()[1];
	TestTrue(TEXT("The platform: its floor at 0 m and one at 3 m"), PlatformFloor.SlabCount == 2 && PlatformFloor.OtherHeightSlabCount == 1
		&& PlatformFloor.OtherSlabHeights.Num() == 1 && FMath::IsNearlyEqual(PlatformFloor.OtherSlabHeights[0], 3.0, 1e-6));
	TestTrue(TEXT("The concourse: three, one at 11 m"), ConcourseFloor.SlabCount == 3 && ConcourseFloor.OtherHeightSlabCount == 1 && !ConcourseFloor.bSlabUnderWalls
		&& ConcourseFloor.OtherSlabHeights.Num() == 1 && FMath::IsNearlyEqual(ConcourseFloor.OtherSlabHeights[0], 11.0, 1e-6));
	// Each slab's top (its outline is just above it) and where it is: world +X is the plan's up
	const TArray<FVector>& Corners = Importer->GetPreviewSlabCorners();
	auto HasSlab = [&Corners](double Top, double X) {
		for (int32 Index = 0; Index + 3 < Corners.Num(); Index += 4) {
			const FVector Centre = (Corners[Index] + Corners[Index + 1] + Corners[Index + 2] + Corners[Index + 3]) / 4.0 / 100.0;
			if (FMath::IsNearlyEqual(Centre.Z, Top, 0.05) && FMath::IsNearlyEqual(Centre.X, X, 0.01) && FMath::IsNearlyZero(Centre.Y, 0.01)) {
				return true;
			}
		}
		return false;
	};
	TestTrue(TEXT("The landing at 3 m where it's drawn"), HasSlab(3.0, 5.0));
	TestTrue(TEXT("The concourse at 6 m, moved by its shift"), HasSlab(6.0, 0.0));
	TestTrue(TEXT("The exit landing at 11 m"), HasSlab(11.0, 54.0));
	TestEqual(TEXT("The landings labelled in the picker"), Importer->GetPreviewSlabLabels().Num(), 2);
	TestTrue(TEXT("...the summary says so"), USiteImportSubsystem::DescribeFloor(ConcourseFloor).Contains(TEXT("1 at 11 m")));

	// Adding a level (none meets it) still rebuilds the preview: shapes' heights depend on levels
	Importer->AddSectionLevel(SectionArea, -92000.0);
	TestTrue(TEXT("Adding a level: the preview due"), Importer->IsPreviewPending());

	// Chosen by hand: along the plans' right only the two 4 m wide landings meet the 4 m line
	TestTrue(TEXT("Right chosen"), Importer->SetSectionDirection(SectionArea, ESectionDirection::Right));
	TestTrue(TEXT("...fewer shapes meet a level"), Importer->GetSectionFit(SectionArea).Direction == ESectionDirection::Right
		&& Importer->GetSectionFit(SectionArea).NumMatched == 2);
	TestFalse(TEXT("A direction for a plan: refused"), Importer->SetSectionDirection(PlatformArea, ESectionDirection::Up));

	// Saved with the settings
	Importer->SetSectionDirection(SectionArea, ESectionDirection::Up);
	FString Json;
	FJsonObjectConverter::UStructToJsonObjectString(Importer->GetDrawingSettings(), Json);
	FDxfSettings Read;
	TestTrue(TEXT("Reads back"), FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Read));
	TestTrue(TEXT("The direction kept"), Read.Areas.Num() == 3 && Read.Areas[SectionArea].SectionDirection == ESectionDirection::Up);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportShapeHeightsOtherFloors, "CrowdCrush.SiteImport.OtherFloorLevels", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportShapeHeightsOtherFloors::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;

	// Stacked floors spanning the same walls (mm): a platform and a concourse outline both 100 m along the plan's up, the
	// concourse's 6 m line in the section broken by a 10 m void (so its outline meets only the platform's 0 m line), and a
	// mezzanine plan with only an 8 m landing (at 11 m), no floor of its own drawn
	const FString Platform = DxfViewAt(-15000, -55000, 30000, 110000, 0) + DxfRect(TEXT("A-FLOR"), -10000, -50000, 10000, 50000);
	const FString Concourse = DxfViewAt(85000, -55000, 30000, 110000, 0) + DxfRect(TEXT("A-FLOR"), 90000, -50000, 110000, 50000);
	const FString Mezzanine = DxfViewAt(185000, -55000, 30000, 110000, 0) + DxfRect(TEXT("A-FLOR"), 198000, 10000, 202000, 18000);
	const FString Section = DxfSectionSlab(-50000, 50000, -100000) + DxfSectionSlab(-50000, -5000, -94000) + DxfSectionSlab(5000, 50000, -94000)
		+ DxfSectionSlab(10000, 18000, -89000);
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Platform + Concourse + Mezzanine + Section), Drawing, Error))) return false;
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Stacked.dxf"), FString());
	Importer->SetUseDrawingOrigin(true);
	const int32 PlatformArea = Importer->AddArea(FVector2D(-20000, -60000), FVector2D(20000, 60000), EImportAreaKind::Top, TEXT("Platform"));
	const int32 ConcourseArea = Importer->AddArea(FVector2D(80000, -60000), FVector2D(120000, 60000), EImportAreaKind::Top, TEXT("Concourse"));
	const int32 MezzanineArea = Importer->AddArea(FVector2D(180000, -60000), FVector2D(220000, 60000), EImportAreaKind::Top, TEXT("Mezzanine"));
	const int32 SectionArea = Importer->AddArea(FVector2D(-60000, -102000), FVector2D(70000, -85000), EImportAreaKind::Side, TEXT("Section"));
	if (!TestTrue(TEXT("Areas"), PlatformArea == 0 && ConcourseArea == 1 && MezzanineArea == 2 && SectionArea == 3)) return false;
	Importer->SetFloorShift(ConcourseArea, FVector2D(-100.0, 0.0));
	Importer->SetFloorShift(MezzanineArea, FVector2D(-200.0, 0.0));

	// The 0 m level: the platform takes it; the concourse's outline meets it too, but the platform has it
	TArray<int32> Linked;
	Importer->AddSectionLevel(SectionArea, -100000.0, &Linked);
	TestTrue(TEXT("The platform given 0 m, and said so"), Linked == TArray<int32>{ PlatformArea } && Importer->GetAreas()[PlatformArea].IsHeightFromLevel());
	TestFalse(TEXT("...not the concourse: another floor has that level"), Importer->GetAreas()[ConcourseArea].IsHeightFromLevel());
	Importer->AddSectionLevel(SectionArea, -94000.0);
	Importer->SetFloorHeight(ConcourseArea, 6.0);
	Importer->SetFloorHeight(MezzanineArea, 6.0);
	Importer->AddSectionLevel(SectionArea, -89000.0, &Linked);
	TestTrue(TEXT("Typed floors not given levels"), Linked.IsEmpty() && !Importer->GetAreas()[MezzanineArea].IsHeightFromLevel());

	Importer->UpdatePreview(true);
	if (!TestTrue(TEXT("Builds"), Importer->IsPreviewOk() && Importer->GetPreviewFloors().Num() == 3)) return false;
	const FSiteImportFloor& PlatformFloor = Importer->GetPreviewFloors()[0];
	const FSiteImportFloor& ConcourseFloor = Importer->GetPreviewFloors()[1];
	const FSiteImportFloor& MezzanineFloor = Importer->GetPreviewFloors()[2];
	TestTrue(TEXT("The platform at 0 m: its drawn outline, at its height"), PlatformFloor.SlabCount == 1 && PlatformFloor.OtherHeightSlabCount == 0);
	// Its outline meets only the platform's level: it stays at its own floor's 6 m, drawn (not a box under its walls)
	TestTrue(TEXT("The concourse's outline kept at 6 m"), ConcourseFloor.SlabCount == 1 && ConcourseFloor.OtherHeightSlabCount == 0
		&& ConcourseFloor.bSlabsFromDrawing && !ConcourseFloor.bSlabUnderWalls);
	// Its only drawn slab is the 11 m landing: one under its walls at 6 m too, and the summary says both
	TestTrue(TEXT("The mezzanine: its landing at 11 m and a slab under its walls"), MezzanineFloor.SlabCount == 2 && MezzanineFloor.OtherHeightSlabCount == 1
		&& MezzanineFloor.bSlabsFromDrawing && MezzanineFloor.bSlabUnderWalls);
	TestTrue(TEXT("...the summary says so"), USiteImportSubsystem::DescribeFloor(MezzanineFloor).Contains(TEXT("Floors layers and under its walls, 1 at 11 m")));
	TestEqual(TEXT("Only the landing labelled"), Importer->GetPreviewSlabLabels().Num(), 1);
	return true;
}

// Labels (Phase 6d): texts on Labels layers to Spawners and Waypoints

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportLabelText, "CrowdCrush.SiteImport.LabelText", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportLabelText::RunTest(const FString& Parameters) {
	FString Name;
	bool bSpawner = false;
	TestTrue(TEXT("A spawner, its name's words kept"), SiteImport::ParseLabelText(TEXT("  SPAWN   Train A\n"), Name, bSpawner) && bSpawner && Name == TEXT("Train A"));
	TestTrue(TEXT("Case and a colon ignored"), SiteImport::ParseLabelText(TEXT("spawn: Exit_In"), Name, bSpawner) && bSpawner && Name == TEXT("Exit_In"));
	TestTrue(TEXT("SPAWN alone: a spawner with no name"), SiteImport::ParseLabelText(TEXT("SPAWN"), Name, bSpawner) && bSpawner && Name.IsEmpty());
	TestTrue(TEXT("Any other text: a waypoint, lines joined"), SiteImport::ParseLabelText(TEXT("Door\n5"), Name, bSpawner) && !bSpawner && Name == TEXT("Door 5"));
	TestTrue(TEXT("SPAWNER isn't SPAWN"), SiteImport::ParseLabelText(TEXT("SPAWNER X"), Name, bSpawner) && !bSpawner && Name == TEXT("SPAWNER X"));
	TestFalse(TEXT("No words: none"), SiteImport::ParseLabelText(TEXT("  \n "), Name, bSpawner));

	auto MakeLabel = [](const TCHAR* LabelName, bool bIsSpawner) {
		FDxfLabelPoint Label;
		Label.Name = LabelName;
		Label.bSpawner = bIsSpawner;
		return Label;
	};
	const TArray<FDxfLabelPoint> Labels = { MakeLabel(TEXT("Door"), false), MakeLabel(TEXT("door"), false), MakeLabel(TEXT("X"), false),
		MakeLabel(TEXT("X"), true), MakeLabel(TEXT(""), true), MakeLabel(TEXT(""), true) };
	TestEqual(TEXT("A name two waypoints share, case ignored; a spawner and a waypoint may share one; no name isn't one"),
		SiteImport::FindDuplicateLabelNames(Labels).Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfLabels, "CrowdCrush.SiteImport.Dxf.Labels", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfLabels::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	auto Cross = [](double X, double Y) {
		return DxfLine(TEXT("A-ANNO"), X - 300, Y, X + 300, Y) + DxfLine(TEXT("A-ANNO"), X, Y - 300, X, Y + 300);
	};
	// mm, as PunggolCoast.dxf: two crosses 1.2 m apart whose labels sit up-right of them, the first nearer the second's
	// cross; a circle with a label beside it; a label with nothing near; spawners above their rectangles (one 60 m long),
	// SPAWN alone; an escalator's text, a view's title, a label off this floor, a note on another layer
	const FString Entities = Cross(0, 0) + Cross(1200, 0) + DxfLayerText(TEXT("A-ANNO"), 800, 150, TEXT("A"))
		+ DxfLayerText(TEXT("A-ANNO"), 1300, 150, TEXT("B"))
		+ DxfCircle(TEXT("A-ANNO"), 3000, 2000, 150) + DxfLayerText(TEXT("A-ANNO"), 3200, 2100, TEXT("Kiosk"))
		+ DxfLayerText(TEXT("A-ANNO"), -3000, 2000, TEXT("Plain"))
		+ DxfRectangle(TEXT("A-ANNO"), 4100, -20000, 5100, -10000) + DxfLayerText(TEXT("A-ANNO"), 4200, -20400, TEXT("SPAWN TrainA"))
		+ DxfRectangle(TEXT("A-ANNO"), 0, 30000, 60000, 31000) + DxfLayerText(TEXT("A-ANNO"), 100, 29600, TEXT("SPAWN Long"))
		+ DxfLayerText(TEXT("A-ANNO"), -20000, 0, TEXT("SPAWN"))
		+ DxfLayerText(TEXT("A-ANNO"), -1000, -2000, TEXT("ESC UP")) + DxfLayerText(TEXT("A-ANNO"), 0, -2500, TEXT("PLATFORM PLAN"))
		+ DxfLayerText(TEXT("A-ANNO"), 90000, 90000, TEXT("Elsewhere")) + DxfLayerText(TEXT("NOTES"), 500, 500, TEXT("Note"))
		+ Cross(20000, 20000) + DxfLayerText(TEXT("A-ANNO"), 20150, 20150, TEXT("Platform Plan"))
		+ Cross(-20000, 20000) + DxfLayerText(TEXT("A-ANNO"), -19400, 20150, TEXT("Gate")) + DxfLayerText(TEXT("A-ANNO"), -20300, 20000, TEXT("Platform Plan"));
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities), Drawing, Error))) return false;
	const FDxfLayer* Notes = Drawing.Layers.FindByPredicate([](const FDxfLayer& Layer) { return Layer.Name == TEXT("NOTES"); });
	TestTrue(TEXT("A layer of texts only is listed, its texts counted"), Notes && Notes->NumSegments == 0 && Notes->NumTexts == 1);
	const FDxfLayer* Anno = Drawing.Layers.FindByPredicate([](const FDxfLayer& Layer) { return Layer.Name == TEXT("A-ANNO"); });
	TestTrue(TEXT("...and a layer with lines too"), Anno && Anno->NumTexts == 13);
	TestEqual(TEXT("A layer with SPAWN texts and few lines: guessed Labels"), SiteImport::GuessLayerRoles(Drawing).FindByPredicate(
		[](const FDxfLayerRole& Role) { return Role.Layer == TEXT("A-ANNO"); })->Role, EDxfLayerRole::Labels);

	FDxfSettings Settings;
	Settings.bUseDrawingOrigin = true;
	SiteImport::SetLayerRole(Settings, TEXT("A-ANNO"), EDxfLayerRole::Labels);
	FImportArea Platform;
	Platform.Name = TEXT("Platform plan");
	Platform.Box = FBox2D(FVector2D(-80000, -80000), FVector2D(80000, 80000));
	Settings.Areas.Add(Platform);
	const int32 EscText = Drawing.Texts.IndexOfByPredicate([](const FDxfText& Text) { return Text.Text == TEXT("ESC UP"); });
	const FDxfLabelPointsResult Result = SiteImport::BuildLabelPointsFromDxf(Drawing, Settings,
		[](const FVector2D& Position) { return FMath::Abs(Position.X) < 80000.0 && FMath::Abs(Position.Y) < 80000.0; }, { EscText });
	auto Find = [&Result](const TCHAR* Name, bool bSpawner) {
		return Result.Points.FindByPredicate([Name, bSpawner](const FDxfLabelPoint& Label) { return Label.Name == Name && Label.bSpawner == bSpawner; });
	};
	TestEqual(TEXT("Nine: not the escalator's text, the titles, the one off the floor, nor the note"), Result.Points.Num(), 9);
	TestEqual(TEXT("The titles counted"), Result.TitlesLeftOut, 2);
	const FDxfLabelPoint* Gate = Find(TEXT("Gate"), false);
	TestTrue(TEXT("A title nearer a label's cross doesn't take it"), Gate && Gate->bOnMark && Gate->Location.Equals(FVector(20.0, -20.0, 0.0), 1e-6));
	TestTrue(TEXT("A waypoint named like the area, on its cross: kept"), Find(TEXT("Platform Plan"), false) && Find(TEXT("Platform Plan"), false)->bOnMark);
	const FDxfLabelPoint* A = Find(TEXT("A"), false);
	const FDxfLabelPoint* B = Find(TEXT("B"), false);
	TestTrue(TEXT("Each on its own cross, though A is nearer B's (least distance in all, world axes)"), A && B && A->bOnMark && B->bOnMark
		&& A->Location.Equals(FVector::ZeroVector, 1e-6) && B->Location.Equals(FVector(0.0, 1.2, 0.0), 1e-6));
	const FDxfLabelPoint* Kiosk = Find(TEXT("Kiosk"), false);
	TestTrue(TEXT("On the circle beside it"), Kiosk && Kiosk->bOnMark && Kiosk->Location.Equals(FVector(2.0, 3.0, 0.0), 1e-3));
	const FDxfLabelPoint* Plain = Find(TEXT("Plain"), false);
	TestTrue(TEXT("Nothing near: at its text"), Plain && !Plain->bOnMark && Plain->Location.Equals(FVector(2.0, -3.0, 0.0), 1e-6) && !Plain->HasSpawnArea());
	const FDxfLabelPoint* Train = Find(TEXT("TrainA"), true);
	TestTrue(TEXT("A spawner on its rectangle: its middle, its spawn area along its longer side"), Train && Train->Location.Equals(FVector(-15.0, 4.6, 0.0), 1e-6)
		&& Train->SpawnArea.Equals(FVector2D(10.0, 1.0), 1e-6) && SameWallYaw(Train->Yaw, 0.0) && !Train->bSpawnAreaCut);
	const FDxfLabelPoint* Long = Find(TEXT("Long"), true);
	TestTrue(TEXT("A spawn area too long: cut to the most, flagged"), Long && Long->SpawnArea.Equals(FVector2D(SiteImport::MaxSpawnAreaMetres, 1.0), 1e-6)
		&& Long->bSpawnAreaCut && SameWallYaw(Long->Yaw, 90.0));
	const FDxfLabelPoint* Unnamed = Find(TEXT(""), true);
	TestTrue(TEXT("SPAWN alone: a spawner with no name, at its text"), Unnamed && Unnamed->Location.Equals(FVector(0.0, -20.0, 0.0), 1e-6));
	TestEqual(TEXT("Over the most: refused"), SiteImport::BuildLabelPointsFromDxf(Drawing, Settings, nullptr, {}, 3).bTooMany, true);

	// Not Labels: annotation layers without SPAWN texts (a real drawing's notes), and a layer of the whole plan with one
	FDxfDrawing Plan;
	FString PlanEntities = DxfLayerText(TEXT("A-ANNO-NOTE"), 0, 0, TEXT("Ticket office")) + DxfLayerText(TEXT("0"), 0, 0, TEXT("SPAWN Here"))
		+ DxfLayerText(TEXT("WAYPOINTS"), 0, 0, TEXT("Exit"));
	for (int32 Index = 0; Index < 20; ++Index) {
		PlanEntities += DxfLine(TEXT("0"), Index * 1000.0, 0, Index * 1000.0, 5000);
	}
	if (!TestTrue(TEXT("Plan parses"), SiteImport::ParseDxf(DxfDocument(PlanEntities), Plan, Error))) return false;
	const TArray<FDxfLayerRole> PlanRoles = SiteImport::GuessLayerRoles(Plan);
	auto RoleOf = [&PlanRoles](const TCHAR* Layer) {
		const FDxfLayerRole* Found = PlanRoles.FindByPredicate([Layer](const FDxfLayerRole& Role) { return Role.Layer == Layer; });
		return Found ? Found->Role : EDxfLayerRole::Ignore;
	};
	TestTrue(TEXT("Notes aren't labels; the plan's layer stays walls; a layer named for waypoints is"), RoleOf(TEXT("A-ANNO-NOTE")) == EDxfLayerRole::Ignore
		&& RoleOf(TEXT("0")) == EDxfLayerRole::Walls && RoleOf(TEXT("WAYPOINTS")) == EDxfLayerRole::Labels);
	TestEqual(TEXT("Named"), FString(SiteImport::GetLayerRoleName(EDxfLayerRole::Labels)), FString(TEXT("Labels")));

	// A layer of wall tags (texts only, WALL in its name) doesn't take the walls from the layer they're drawn on
	FDxfDrawing Tagged;
	if (!TestTrue(TEXT("Tagged parses"), SiteImport::ParseDxf(DxfDocument(DxfLine(TEXT("0"), 0, 0, 5000, 0) + DxfLayerText(TEXT("A-WALL-IDEN"), 0, 0, TEXT("W1"))),
		Tagged, Error))) return false;
	TestTrue(TEXT("Walls guessed on the layer with lines"), SiteImport::GuessWallLayers(Tagged) == TArray<FString>{ TEXT("0") });

	// Standing on the slab under a point nearest its floor's height, its own floor's only
	const TArray<FWallBox> Slabs = { MakeWorldBox(FVector(0.0, 0.0, 5.8), FVector(10.0, 10.0, 0.2)), MakeWorldBox(FVector(0.0, 0.0, 10.8), FVector(4.0, 4.0, 0.2)),
		MakeWorldBox(FVector(20.0, 0.0, 10.8), FVector(4.0, 4.0, 0.2)), MakeWorldBox(FVector(40.0, 0.0, 2.8), FVector(4.0, 4.0, 0.2)) };
	const TArray<int32> SlabAreas = { 0, 0, 0, 1 };
	TestEqual(TEXT("Two slabs under it: the one at the floor's height"), SiteImport::GetStandingHeight(Slabs, SlabAreas, FVector2D(1.0, 1.0), 0, 6.0), 6.0, 1e-9);
	TestEqual(TEXT("Only a landing: on it"), SiteImport::GetStandingHeight(Slabs, SlabAreas, FVector2D(21.0, 0.0), 0, 6.0), 11.0, 1e-9);
	TestEqual(TEXT("On its edge line: on it"), SiteImport::GetStandingHeight(Slabs, SlabAreas, FVector2D(22.04, 0.0), 0, 6.0), 11.0, 1e-9);
	TestEqual(TEXT("Another floor's slab: not"), SiteImport::GetStandingHeight(Slabs, SlabAreas, FVector2D(40.0, 0.0), 0, 6.0), 6.0, 1e-9);
	TestEqual(TEXT("Nothing under it: the floor's height"), SiteImport::GetStandingHeight(Slabs, SlabAreas, FVector2D(30.0, 0.0), 0, 6.0), 6.0, 1e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportPlaceLabels, "CrowdCrush.SiteImport.Labels", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportPlaceLabels::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTempLayoutFiles Files;
	FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* UndoRedoSystem = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo system exists"), UndoRedoSystem)
		|| !TestNotNull(TEXT("Site import exists"), Importer)) return false;
	SettleUndo(*UndoRedoSystem);

	// A hand-placed waypoint named Taken already there
	AActor* HandPlaced = Layout->SpawnObject(Layout->GetWaypointType(), FVector(1000.0, 1000.0, 0.0), 0.f, FVector::OneVector,
		[](AActor& New) { CastChecked<ABaseWaypoint>(&New)->WaypointName = TEXT("Taken"); });
	if (!TestNotNull(TEXT("Hand-placed waypoint"), HandPlaced)) return false;

	// A 10 x 6 m room round the drawing's (0, 0); on A-ANNO a door's cross, a spawner's 2 x 1 m rectangle, a label named
	// Taken, and ESC DN beside an escalator (its way, not a waypoint)
	const FString Entities = DxfViewAt(-5000, -3000, 10000, 6000)
		+ DxfLine(TEXT("A-ANNO"), -300, 1000, 300, 1000) + DxfLine(TEXT("A-ANNO"), 0, 700, 0, 1300) + DxfLayerText(TEXT("A-ANNO"), 150, 1150, TEXT("Door"))
		+ DxfRectangle(TEXT("A-ANNO"), -4000, -2000, -2000, -1000) + DxfLayerText(TEXT("A-ANNO"), -3900, -2400, TEXT("SPAWN Entry"))
		+ DxfLayerText(TEXT("A-ANNO"), 2000, -1000, TEXT("Taken"))
		+ DxfRectangle(TEXT("A-ESCL"), 6000, -5250, 8000, 5250) + DxfLayerText(TEXT("A-ANNO"), 8400, 0, TEXT("ESC DN"));
	const FString Directory = FPaths::AutomationTransientDir() / (TEXT("CrowdCrushLabels_") + FGuid::NewGuid().ToString());
	const FString DrawingFile = Directory / TEXT("Labels.dxf");
	FFileHelper::SaveStringToFile(DxfDocument(Entities), *DrawingFile);
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	FString Message;
	if (!TestTrue(TEXT("Opens"), Importer->LoadFloorplan(DrawingFile, Message))) return false;
	TestEqual(TEXT("A-ANNO guessed Labels"), SiteImport::GetLayerRole(Importer->GetDrawingSettings(), TEXT("A-ANNO")), EDxfLayerRole::Labels);
	Importer->SetUseDrawingOrigin(true);
	Importer->UpdatePreview(true);
	if (!TestTrue(TEXT("Builds"), Importer->IsPreviewOk())) return false;
	TestEqual(TEXT("Counted, the escalator's text not a waypoint"), Importer->GetPreviewCountsText(),
		FString(TEXT("4 walls, 1 escalator, 1 spawner and 2 waypoints")));
	TestEqual(TEXT("Outlined: four corners each"), Importer->GetPreviewLabelPointCorners().Num(), 12);

	if (!TestTrue(TEXT("Generates"), Importer->Generate(Message))) return false;
	TestTrue(TEXT("...saying what, the name taken and the spawner without steps"), Message.StartsWith(TEXT("Placed 4 walls, 1 escalator, 1 spawner and 2 waypoints "))
		&& Message.Contains(TEXT("Names already taken: Taken (now ")) && Message.Contains(TEXT("1 spawner has no steps yet")));
	TestEqual(TEXT("All generated"), Importer->GetGeneratedCount(), 8);
	auto FindNamed = [&](const TCHAR* Name, bool bSpawner) -> ABaseWaypoint* {
		for (AActor* Actor : Importer->GetGeneratedActors()) {
			ABaseWaypoint* Point = Cast<ABaseWaypoint>(Actor);
			if (Point && Point->GetWaypointName() == Name && Point->IsA<ASpawnerWaypoint>() == bSpawner) {
				return Point;
			}
		}
		return nullptr;
	};
	ASpawnerWaypoint* Entry = Cast<ASpawnerWaypoint>(FindNamed(TEXT("Entry"), true));
	ABaseWaypoint* Door = FindNamed(TEXT("Door"), false);
	auto CheckEntry = [&](const TCHAR* When) {
		TestTrue(FString::Printf(TEXT("%s: the spawner on its rectangle, its spawn area from it"), When), Entry
			&& FVector2D(Entry->GetActorLocation()).Equals(FVector2D(-150.0, -300.0), 0.1) && SameWallYaw(Entry->GetActorRotation().Yaw, 90.0)
			&& FMath::IsNearlyEqual(Entry->spawnLength, 2.f, 1e-3f) && FMath::IsNearlyEqual(Entry->spawnWidth, 1.f, 1e-3f));
		TestTrue(FString::Printf(TEXT("%s: the door on its cross, on the floor"), When), Door
			&& Door->GetActorLocation().Equals(FVector(100.0, 0.0, 0.0), 0.1));
	};
	CheckEntry(TEXT("Placed"));
	if (!Entry || !Door) return false;
	TestTrue(TEXT("The hand-placed one keeps its name"), CastChecked<ABaseWaypoint>(HandPlaced)->GetWaypointName() == TEXT("Taken"));

	// The user gives the spawner steps and the door a set: Generate again keeps them, by name
	FControllerEntry Walk;
	Walk.Fragment.InitializeAs<FControllerFloorFragment>();
	Walk.ActorClass = AWaypoint::StaticClass();
	Walk.Mode = EControllerNameMode::NAME;
	Walk.Name = TEXT("Door");
	FControllerEntry End;
	End.Fragment.InitializeAs<FControllerEndFragment>();
	Entry->controllers = { Walk, End };
	Entry->batchCount = 7;
	Door->SetWaypointSets({ TEXT("Doors") });
	if (!TestTrue(TEXT("Generates again"), Importer->Generate(Message))) return false;
	TestTrue(TEXT("...saying the settings were kept, no spawner without steps"), Message.Contains(TEXT("2 spawners and waypoints kept"))
		&& !Message.Contains(TEXT("no steps")));
	TestEqual(TEXT("Replaced, not added"), Importer->GetGeneratedCount(), 8);
	Entry = Cast<ASpawnerWaypoint>(FindNamed(TEXT("Entry"), true));
	Door = FindNamed(TEXT("Door"), false);
	CheckEntry(TEXT("Again"));
	TestTrue(TEXT("Its steps and batch kept"), Entry && Entry->controllers.Num() == 2 && Entry->batchCount == 7);
	TestTrue(TEXT("The door's set kept"), Door && Door->WaypointSets.Contains(TEXT("Doors")));

	// Ctrl+Z takes the second Generate back: the first's spawner and door come back with their own names (made again only
	// once the new ones holding them are gone), and Ctrl+Y the same
	SettleUndo(*UndoRedoSystem);
	auto CheckNames = [&](const TCHAR* When) {
		Entry = Cast<ASpawnerWaypoint>(FindNamed(TEXT("Entry"), true));
		Door = FindNamed(TEXT("Door"), false);
		TestTrue(FString::Printf(TEXT("%s: Entry and Door by their names, the spawner's steps targeting the door"), When), Entry && Door
			&& Entry->controllers.Num() == 2 && Importer->GetGeneratedCount() == 8);
	};
	TestTrue(TEXT("Undone"), UndoRedoSystem->Undo().bApplied);
	CheckNames(TEXT("Undone"));
	TestTrue(TEXT("Redone"), UndoRedoSystem->Redo().bApplied);
	CheckNames(TEXT("Redone"));

	// Saved and opened again: the spawner with its name, area, steps, still generated
	const FString Name = Files.Reserve(TEXT("LabelsTest"));
	if (!TestTrue(TEXT("Saved"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;
	FString Json;
	FFileHelper::LoadFileToString(Json, *FLayoutSaveLoad::GetLayoutFilePath(Name));
	FLayoutSaveFile SavedFile;
	if (!TestTrue(TEXT("File reads back"), FJsonObjectConverter::JsonObjectStringToUStruct(Json, &SavedFile))) return false;
	const FLayoutSaveObject* SavedEntry = SavedFile.Objects.FindByPredicate([](const FLayoutSaveObject& Object) { return Object.WaypointName == TEXT("Entry"); });
	TestTrue(TEXT("In the file: the spawner, its area, its steps, generated"), SavedEntry && SavedEntry->bFromFloorplan
		&& SavedEntry->SpawnArea.Equals(FVector2D(2.0, 1.0), 1e-3) && SavedEntry->Steps.Num() == 2);
	TestTrue(TEXT("Loaded"), FLayoutSaveLoad::Load(*Layout, Name, Message));
	TestEqual(TEXT("Loaded ones count as generated"), Importer->GetGeneratedCount(), 8);
	Entry = Cast<ASpawnerWaypoint>(FindNamed(TEXT("Entry"), true));
	TestTrue(TEXT("...the spawner back with its steps"), Entry && Entry->controllers.Num() == 2 && FMath::IsNearlyEqual(Entry->spawnLength, 2.f, 1e-3f));
	TestTrue(TEXT("Generates after loading, keeping them"), Importer->Generate(Message) && Message.Contains(TEXT("kept")));
	Entry = Cast<ASpawnerWaypoint>(FindNamed(TEXT("Entry"), true));
	TestTrue(TEXT("...still its steps"), Entry && Entry->controllers.Num() == 2);

	// On a floor 6 m up (a slab under its walls): the labels stand on it
	const int32 Floor = Importer->AddArea(FVector2D(-5500, -3500), FVector2D(5500, 3500), EImportAreaKind::Top, TEXT("Concourse"));
	TestTrue(TEXT("Height set"), Importer->SetFloorHeight(Floor, 6.0));
	Importer->UpdatePreview(true);
	const TArray<FDxfLabelPoint>& Labels = Importer->GetPreviewLabelPoints();
	TestTrue(TEXT("Labels in the room on the 6 m slab"), Importer->IsPreviewOk() && Labels.Num() == 3
		&& Algo::AllOf(Labels, [](const FDxfLabelPoint& Label) { return FMath::IsNearlyEqual(Label.Location.Z, 6.0, 1e-6); }));

	// The area renamed as the unmarked label in it: the preview follows (the name now leaves that text out as a title)
	FImportArea Renamed = Importer->GetAreas()[Floor];
	Renamed.Name = TEXT("Taken");
	TestTrue(TEXT("Renamed"), Importer->SetArea(Floor, Renamed));
	TestTrue(TEXT("...the preview due"), Importer->IsPreviewPending());
	Importer->UpdatePreview(true);
	TestTrue(TEXT("...that text left out as a title, said"), Importer->GetPreviewLabelPoints().Num() == 2
		&& Importer->GetPreviewMessage().Contains(TEXT("1 text left out as views' titles")));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Crowd replay (CrowdReplay plugin, layout track in LayoutEditor)
// ---------------------------------------------------------------------------------------------------------------------

namespace CrowdCrushTests {
	/** A recorded agent spawned in the current sample of Track, at Location, on step StepIndex */
	int32 AddReplayAgent(FReplayAgentTrack& Track, FMassEntityHandle Handle, const FVector& Location, double Time, int32 StepIndex = 0) {
		const int32 Index = Track.AddAgent(FReplayAgent(), Handle);
		Track.AddPose(Index, FReplayPose::Encode(Location, 90.0, Track.GetOrigin()));
		FReplayAgentState State;
		State.Time = Time;
		State.StepIndex = StepIndex;
		Track.AddState(Index, State);
		return Index;
	}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayPose, "CrowdCrush.Replay.PoseRoundTrip", CC_TEST_FLAGS)
bool FCrowdCrushReplayPose::RunTest(const FString& Parameters) {
	const FVector Origin(1000.0, -2000.0, 50.0);
	const FVector Location(1234.5, -1987.6, 151.0);
	const FReplayPose Pose = FReplayPose::Encode(Location, 123.4, Origin);
	TestTrue(TEXT("Location within 1 cm"), Pose.GetLocation(Origin).Equals(Location, 1.0));
	TestEqual(TEXT("Yaw within 0.01 degree"), Pose.GetYaw(), 123.4, 0.01);
	TestEqual(TEXT("Negative yaw wraps to 0..360"), FReplayPose::Encode(Location, -90.0, Origin).GetYaw(), 270.0, 0.01);

	// Beyond +-655 m it's clamped, not wrapped round
	const FReplayPose Far = FReplayPose::Encode(Origin + FVector(100000.0, 0.0, 0.0), 0.0, Origin);
	TestTrue(TEXT("Far away clamps to the edge"), Far.GetLocation(Origin).X > Origin.X + 60000.0);

	// Interpolation turns the short way round (350 -> 10 passes through 0, not 180)
	FVector Mid;
	double MidYaw = 0.0;
	FReplayPose::Lerp(FReplayPose::Encode(Origin, 350.0, Origin), FReplayPose::Encode(Origin + FVector(200, 0, 0), 10.0, Origin), 0.5, Origin, Mid, MidYaw);
	TestTrue(TEXT("Halfway"), Mid.Equals(Origin + FVector(100, 0, 0), 1.0));
	TestTrue(TEXT("Short way round"), FMath::IsNearlyEqual(MidYaw, 0.0, 0.1) || FMath::IsNearlyEqual(MidYaw, 360.0, 0.1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplaySeek, "CrowdCrush.Replay.AgentTrack.Seek", CC_TEST_FLAGS)
bool FCrowdCrushReplaySeek::RunTest(const FString& Parameters) {
	FReplayAgentTrack Track;
	const FMassEntityHandle A(1, 1), B(2, 1), C(3, 1);

	// Sample 0 at 0 s: A and B. Sample 1 at 1 s: A has walked 1 m, B has despawned, C has spawned
	Track.BeginSample(0.0);
	const int32 AgentA = CrowdCrushTests::AddReplayAgent(Track, A, FVector(0, 0, 0), 0.0);
	CrowdCrushTests::AddReplayAgent(Track, B, FVector(500, 0, 0), 0.0);
	Track.FinishSample();
	Track.BeginSample(1.0);
	Track.AddPose(AgentA, FReplayPose::Encode(FVector(100, 0, 0), 90.0, Track.GetOrigin()));
	CrowdCrushTests::AddReplayAgent(Track, C, FVector(0, 300, 0), 1.0);
	Track.FinishSample();

	TestEqual(TEXT("B is no longer live"), Track.FindLiveAgent(B), int32(INDEX_NONE));
	TestEqual(TEXT("A is still live"), Track.FindLiveAgent(A), AgentA);

	TArray<FReplayAgentAtTime> At;
	Track.GetAgentsAt(0.5, At);
	TestEqual(TEXT("Halfway: only A (B gone, C not yet)"), At.Num(), 1);
	if (At.Num() == 1) {
		TestTrue(TEXT("A halfway along"), At[0].Location.Equals(FVector(50, 0, 0), 1.0));
		TestNotNull(TEXT("A's state"), At[0].State);
	}

	Track.GetAgentsAt(1.0, At);
	TestEqual(TEXT("At the last sample: A and C"), At.Num(), 2);
	Track.GetAgentsAt(5.0, At);
	TestEqual(TEXT("After the end: as at the end"), At.Num(), 2);
	Track.GetAgentsAt(-1.0, At);
	TestEqual(TEXT("Before the start: nobody"), At.Num(), 0);

	TArray<FVector> Positions;
	Track.GetPositionsAtSample(0, Positions);
	TestEqual(TEXT("Both agents of sample 0 for the heatmap"), Positions.Num(), 2);

	// The one-pass walk gives the same agents per sample
	TArray<int32> Counts;
	Track.ForEachSamplePositions(0, 1, [](int32) { return true; }, [&Counts](int32, TConstArrayView<FVector> SamplePositions) {
		Counts.Add(SamplePositions.Num());
	});
	TestEqual(TEXT("Every sample visited"), Counts.Num(), 2);
	if (Counts.Num() == 2) {
		TestEqual(TEXT("Sample 0: A and B"), Counts[0], 2);
		TestEqual(TEXT("Sample 1: A and C"), Counts[1], 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayTruncate, "CrowdCrush.Replay.AgentTrack.TruncateAndResume", CC_TEST_FLAGS)
bool FCrowdCrushReplayTruncate::RunTest(const FString& Parameters) {
	FReplayAgentTrack Track;
	const FMassEntityHandle A(1, 1), B(2, 1);
	int32 AgentA = INDEX_NONE;
	for (int32 Sample = 0; Sample < 3; ++Sample) {
		Track.BeginSample(Sample);
		if (Sample == 0) {
			AgentA = CrowdCrushTests::AddReplayAgent(Track, A, FVector::ZeroVector, 0.0);
		} else {
			Track.AddPose(AgentA, FReplayPose::Encode(FVector(100.0 * Sample, 0, 0), 0.0, Track.GetOrigin()));
			FReplayAgentState State;
			State.Time = Sample;
			State.StepIndex = Sample;
			Track.AddState(AgentA, State);
		}
		if (Sample == 2) {
			CrowdCrushTests::AddReplayAgent(Track, B, FVector(0, 100, 0), 2.0);
		}
		Track.FinishSample();
	}

	// Resume at 1.5 s: A goes on as a new entity, B (spawned at 2 s) never happened
	TArray<FReplayAgentAtTime> Resumed;
	Track.GetAgentsAt(1.5, Resumed);
	TestEqual(TEXT("Only A alive at 1.5 s"), Resumed.Num(), 1);
	if (Resumed.Num() != 1) return false;
	TestEqual(TEXT("A's step at 1.5 s"), Resumed[0].State->StepIndex, 1);

	Track.Truncate(1.5);
	TestEqual(TEXT("Samples after 1.5 s dropped"), Track.GetSampleTimes().Num(), 2);
	TestEqual(TEXT("B dropped"), Track.GetAgents().Num(), 1);
	TestEqual(TEXT("A's later state dropped"), Track.GetAgents()[0].States.Last().StepIndex, 1);

	const FMassEntityHandle NewA(7, 1);
	Track.RestoreAt(1.5, Resumed, { NewA });
	TestEqual(TEXT("A sample at the resumed moment"), Track.GetEndTime(), 1.5);
	TestEqual(TEXT("A has a pose there"), Track.GetAgents()[0].Poses.Num(), 3);
	TestEqual(TEXT("A recorded from its new entity"), Track.FindLiveAgent(NewA), 0);

	// Recording goes on with the new entity
	Track.BeginSample(2.0);
	Track.AddPose(0, FReplayPose::Encode(FVector(200, 0, 0), 0.0, Track.GetOrigin()));
	Track.FinishSample();
	TestEqual(TEXT("Still live after the next sample"), Track.FindLiveAgent(NewA), 0);
	TestEqual(TEXT("Poses carry on"), Track.GetAgents()[0].Poses.Num(), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayTrim, "CrowdCrush.Replay.AgentTrack.Trim", CC_TEST_FLAGS)
bool FCrowdCrushReplayTrim::RunTest(const FString& Parameters) {
	FReplayAgentTrack Track;
	const FMassEntityHandle A(1, 1), B(2, 1);
	int32 AgentA = INDEX_NONE, AgentB = INDEX_NONE;
	for (int32 Sample = 0; Sample < 10; ++Sample) {
		Track.BeginSample(Sample);
		if (Sample == 0) {
			AgentA = CrowdCrushTests::AddReplayAgent(Track, A, FVector::ZeroVector, 0.0);
			AgentB = CrowdCrushTests::AddReplayAgent(Track, B, FVector(0, 100, 0), 0.0);
		} else {
			Track.AddPose(AgentA, FReplayPose::Encode(FVector(10.0 * Sample, 0, 0), 0.0, Track.GetOrigin()));
			if (Sample <= 3) {
				Track.AddPose(AgentB, FReplayPose::Encode(FVector(0, 100, 0), 0.0, Track.GetOrigin()));
			}
		}
		Track.FinishSample();
	}

	Track.TrimBefore(5.0);
	TestEqual(TEXT("Oldest kept sample"), Track.GetStartTime(), 5.0);
	TestEqual(TEXT("Absolute numbering kept"), Track.GetBaseSample(), 5);
	TestEqual(TEXT("B, gone by then, dropped"), Track.GetAgents().Num(), 1);
	TestEqual(TEXT("A starts at the cut"), Track.GetAgents()[0].FirstSample, 5);
	TestEqual(TEXT("A still live"), Track.FindLiveAgent(A), 0);

	TArray<FReplayAgentAtTime> At;
	Track.GetAgentsAt(6.5, At);
	TestEqual(TEXT("A found after trimming"), At.Num(), 1);
	if (At.Num() == 1) {
		TestTrue(TEXT("A where it was"), At[0].Location.Equals(FVector(65, 0, 0), 1.0));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplaySerialize, "CrowdCrush.Replay.AgentTrack.Serialize", CC_TEST_FLAGS)
bool FCrowdCrushReplaySerialize::RunTest(const FString& Parameters) {
	FReplayAgentTrack Track;
	Track.SetOriginIfUnset(FVector(100, 200, 0));

	// A Walk to step and a Despawn step, as a spawner gives them
	TArray<FControllerEntry> Entries;
	FControllerEntry& Walk = Entries.AddDefaulted_GetRef();
	Walk.Fragment.InitializeAs<FControllerFloorFragment>();
	Walk.ActorClass = AWaypoint::StaticClass();
	Walk.Mode = EControllerNameMode::SET;
	Walk.Name = TEXT("Gates");
	Entries.AddDefaulted_GetRef().Fragment.InitializeAs<FControllerEndFragment>();

	Track.BeginSample(0.0);
	FReplayAgent Agent;
	Agent.StepListRef = Track.AddStepList(FReplayStepList::FromEntries(Entries));
	Agent.ConfigRef = Track.AddString(TEXT("/Game/Mass/Config/DA_CrowdAgent.DA_CrowdAgent"));
	Agent.SpawnerRef = Track.AddPoint(TEXT("/Script/CrowdSim.SpawnerWaypoint"), TEXT("Entrance"));
	Agent.Personality.WalkSpeed = 142.f;
	Agent.ProfileRef = Track.AddString(TEXT("6F9619FF-8B86-D011-B42D-00C04FC964FF"));
	Agent.ProfileNameRef = Track.AddString(TEXT("Office worker"));
	Agent.ProfileColor = FColor(10, 20, 30, 255);
	Agent.Personality.bDisabled = true;
	Agent.Personality.BlockedZones = uint8(ECrowdZoneKind::Escalator);
	const int32 Index = Track.AddAgent(MoveTemp(Agent), FMassEntityHandle(1, 1));
	Track.AddPose(Index, FReplayPose::Encode(FVector(150, 250, 0), 45.0, Track.GetOrigin()));
	FReplayAgentState State;
	State.StepIndex = 1;
	State.WaypointRef = Track.AddPoint(TEXT("/Script/CrowdSim.Waypoint"), TEXT("Gate A"));
	State.Destination = FVector3f(10, 20, 30);
	State.bWander = true;
	State.DecisionSeed = -123456;
	Track.AddState(Index, State);
	const int32 SpawnerRef = Track.GetAgents()[Index].SpawnerRef;
	Track.AddSpawnerTimer({ 0.0, SpawnerRef, 1.5f, 5.f, 424242 });
	Track.FinishSample();

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Track.Serialize(Writer);
	FReplayAgentTrack Loaded;
	FMemoryReader Reader(Bytes);
	Loaded.Serialize(Reader);
	TestFalse(TEXT("Read without error"), Reader.IsError());

	TestEqual(TEXT("Origin"), Loaded.GetOrigin(), Track.GetOrigin());
	TestEqual(TEXT("Samples"), Loaded.GetSampleTimes().Num(), Track.GetSampleTimes().Num());
	if (!TestEqual(TEXT("Agents"), Loaded.GetAgents().Num(), 1)) return false;
	const FReplayAgent& Read = Loaded.GetAgents()[0];
	TestTrue(TEXT("Pose"), Read.Poses[0] == Track.GetAgents()[0].Poses[0]);
	TestEqual(TEXT("Personality"), Read.Personality.WalkSpeed, 142.f);
	TestTrue(TEXT("A disabled agent is still disabled after loading, with the kinds of zone it never goes through (file version 6)"),
		Read.Personality.bDisabled && Read.Personality.GetBlockedZones() == ECrowdZoneKind::Escalator);
	TestEqual(TEXT("Config path"), Loaded.GetString(Read.ConfigRef), FString(TEXT("/Game/Mass/Config/DA_CrowdAgent.DA_CrowdAgent")));
	TestEqual(TEXT("Personality id"), Loaded.GetString(Read.ProfileRef), FString(TEXT("6F9619FF-8B86-D011-B42D-00C04FC964FF")));
	TestEqual(TEXT("Personality name"), Loaded.GetString(Read.ProfileNameRef), FString(TEXT("Office worker")));
	TestEqual(TEXT("Personality colour"), Read.ProfileColor, FColor(10, 20, 30, 255));
	TestEqual(TEXT("State step"), Read.States[0].StepIndex, 1);
	TestTrue(TEXT("State wander"), Read.States[0].bWander);
	TestEqual(TEXT("Decision seed"), Read.States[0].DecisionSeed, -123456);
	TestTrue(TEXT("Has a seed"), Read.States[0].bHasSeed);
	const FReplaySpawnerTimer* Timer = Loaded.FindSpawnerTimer(SpawnerRef, 0.0);
	TestTrue(TEXT("Spawner seed"), Timer && Timer->RandomSeed == 424242 && Timer->bHasSeed);
	TestFalse(TEXT("Not live after loading"), Read.LiveHandle.IsSet());

	// A state and timer as a version 1 file (before seeds) has them: read without seeds, so a restore seeds afresh
	{
		TArray<uint8> OldBytes;
		FMemoryWriter OldWriter(OldBytes);
		FReplayAgentState OldState = State;
		FReplayAgentState::Serialize(OldWriter, OldState, 1);
		FReplaySpawnerTimer OldTimer{ 0.0, SpawnerRef, 1.5f, 5.f, 424242 };
		FReplaySpawnerTimer::Serialize(OldWriter, OldTimer, 1);
		FMemoryReader OldReader(OldBytes);
		FReplayAgentState ReadState;
		FReplayAgentState::Serialize(OldReader, ReadState, 1);
		FReplaySpawnerTimer ReadTimer;
		FReplaySpawnerTimer::Serialize(OldReader, ReadTimer, 1);
		TestFalse(TEXT("Version 1 read without error"), OldReader.IsError());
		TestTrue(TEXT("Version 1 at its end"), OldReader.AtEnd());
		TestEqual(TEXT("Version 1 state"), ReadState.StepIndex, 1);
		TestFalse(TEXT("Version 1 state has no seed"), ReadState.bHasSeed);
		TestFalse(TEXT("Version 1 timer has no seed"), ReadTimer.bHasSeed);
	}
	TestEqual(TEXT("Tables looked up again after loading"), Loaded.AddPoint(TEXT("/Script/CrowdSim.Waypoint"), TEXT("Gate A")), State.WaypointRef);

	// Steps come back as the same entries, the mode by name
	TArray<FControllerEntry> Steps;
	const FReplayStepList* StepList = Loaded.GetStepList(Read.StepListRef);
	TestTrue(TEXT("Steps resolve"), StepList && StepList->ToEntries(Steps));
	if (TestEqual(TEXT("Both steps"), Steps.Num(), 2)) {
		TestTrue(TEXT("Walk step"), Steps[0].IsStep<FControllerFloorFragment>());
		TestEqual(TEXT("Walk target"), Steps[0].Name, FString(TEXT("Gates")));
		TestTrue(TEXT("Walk mode"), Steps[0].Mode == EControllerNameMode::SET);
		TestTrue(TEXT("Walk target class"), Steps[0].ActorClass == AWaypoint::StaticClass());
		TestTrue(TEXT("Despawn step"), Steps[1].IsStep<FControllerEndFragment>());
	}

	// A damaged copy (cut short, or a huge count) is refused and leaves the track as it was
	FReplayAgentTrack Kept;
	{
		FMemoryReader Whole(Bytes);
		Kept.Serialize(Whole);
	}
	TArray<uint8> Short(Bytes.GetData(), Bytes.Num() / 2);
	FMemoryReader ShortReader(Short);
	Kept.Serialize(ShortReader);
	TestTrue(TEXT("A file cut short is an error"), ShortReader.IsError());
	TestEqual(TEXT("And changes nothing"), Kept.GetAgents().Num(), 1);

	TArray<uint8> Huge = Bytes;
	const int32 Count = MAX_int32 / 2;
	// The sample count: after the version (4 bytes), the origin (24), bHasOrigin (a bool is 4 bytes in an archive) and the base sample (4)
	FMemory::Memcpy(Huge.GetData() + 4 + 24 + 4 + 4, &Count, sizeof(Count));
	FMemoryReader HugeReader(Huge);
	Kept.Serialize(HugeReader);
	TestTrue(TEXT("A huge count is an error, not an allocation"), HugeReader.IsError());
	TestEqual(TEXT("And changes nothing either"), Kept.GetAgents().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayLayoutMove, "CrowdCrush.Replay.Layout.MoveAndSeekBack", CC_TEST_FLAGS)
bool FCrowdCrushReplayLayoutMove::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector::ZeroVector);
	if (!TestNotNull(TEXT("Wall placed"), Wall)) return false;
	const FVector Start = Wall->GetActorLocation();

	FLayoutReplayTrack Track(*TestWorld.World);
	Track.Reset(0.0);
	Wall->SetActorLocation(Start + FVector(500, 0, 0));
	Track.Record(1.0, 0.f, true);
	TestEqual(TEXT("The move was recorded"), Track.GetEventCount(), 2);	// Placed at the start, moved at 1 s

	Track.Seek(0.5);
	TestTrue(TEXT("Back where it was"), Wall->GetActorLocation().Equals(Start, 0.1));
	TestEqual(TEXT("Same actor, not a new one"), CrowdCrushTests::FindOnlyObjectOfTypeName(*Layout, TEXT("Wall")), Wall);
	TestFalse(TEXT("A wall doesn't disturb the crowd"), Track.HasSeekDisturbedSimulation());

	Track.Seek(1.0);
	TestTrue(TEXT("Moved again"), Wall->GetActorLocation().Equals(Start + FVector(500, 0, 0), 0.1));

	// Nothing changed since: recording again adds nothing
	Track.Record(2.0, 0.f, true);
	TestEqual(TEXT("No spurious change"), Track.GetEventCount(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayLayoutStart, "CrowdCrush.Replay.Layout.SetUpAfterReset", CC_TEST_FLAGS)
bool FCrowdCrushReplayLayoutStart::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	// An object that turns up just after the reset (adopted from the level later in the same BeginPlay) was there from the start
	FLayoutReplayTrack Track(*TestWorld.World);
	Track.Reset(0.0);
	AActor* Late = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector::ZeroVector);
	Track.Record(0.25, 0.f, true);
	Track.Seek(0.0);
	TestTrue(TEXT("Still there at the very start"), IsValid(Late) && CrowdCrushTests::FindOnlyObjectOfTypeName(*Layout, TEXT("Wall")) == Late);

	// Later on, a new object is placed at its own time
	AActor* Placed = Layout->SpawnObject(Layout->FindObjectType(TEXT("Pillar")), FVector(500, 0, 0));
	Track.Record(3.0, 0.f, true);
	Track.Seek(1.0);
	TestFalse(TEXT("Not there before it was placed"), IsValid(Placed));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayLayoutDelete, "CrowdCrush.Replay.Layout.DeleteAndSeekBack", CC_TEST_FLAGS)
bool FCrowdCrushReplayLayoutDelete::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	const int32 WaypointType = Layout->GetWaypointType();
	AActor* Placed = Layout->SpawnObjectAt(WaypointType, FTransform(FVector(300, 0, 0)), [](AActor& Actor) {
		Cast<ABaseWaypoint>(&Actor)->WaypointName = TEXT("Gate A");
	});
	if (!TestNotNull(TEXT("Waypoint placed"), Placed)) return false;

	FLayoutReplayTrack Track(*TestWorld.World);
	Track.Reset(0.0);
	Layout->DeleteObject(Placed);
	Track.Record(1.0, 0.f, true);

	Track.Seek(0.5);
	const ABaseWaypoint* Back = Cast<ABaseWaypoint>(CrowdCrushTests::FindOnlyObjectOfType(*Layout, WaypointType));
	if (!TestNotNull(TEXT("Made again"), Back)) return false;
	TestEqual(TEXT("Under its old name, so steps find it"), Back->GetWaypointName(), FString(TEXT("Gate A")));
	TestTrue(TEXT("Where it was"), Back->GetActorLocation().Equals(FVector(300, 0, 0), 0.1));
	TestTrue(TEXT("Making a waypoint again disturbs the live crowd"), Track.HasSeekDisturbedSimulation());

	Track.Seek(1.0);
	TestNull(TEXT("Deleted again"), CrowdCrushTests::FindOnlyObjectOfType(*Layout, WaypointType));

	// Resuming at 0.5 s: the deletion never happened, and recording again finds nothing new
	Track.Seek(0.5);
	Track.Truncate(0.5);
	TestFalse(TEXT("Resuming makes the world consistent again"), Track.HasSeekDisturbedSimulation());
	const int32 EventsAfterTruncate = Track.GetEventCount();
	Track.Record(0.6, 0.f, true);
	TestEqual(TEXT("Deletion dropped"), EventsAfterTruncate, 1);
	TestEqual(TEXT("No spurious change after resuming"), Track.GetEventCount(), EventsAfterTruncate);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayLayoutRename, "CrowdCrush.Replay.Layout.RenameSeek", CC_TEST_FLAGS)
bool FCrowdCrushReplayLayoutRename::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	const int32 WaypointType = Layout->GetWaypointType();
	auto PlaceNamed = [Layout, WaypointType](const FVector& Location, const TCHAR* Name) {
		return Cast<ABaseWaypoint>(Layout->SpawnObjectAt(WaypointType, FTransform(Location), [Name](AActor& Actor) {
			Cast<ABaseWaypoint>(&Actor)->WaypointName = Name;
		}));
	};
	ABaseWaypoint* A = PlaceNamed(FVector(300, 0, 0), TEXT("Gate A"));
	ABaseWaypoint* B = PlaceNamed(FVector(-300, 0, 0), TEXT("Gate B"));
	if (!TestNotNull(TEXT("First waypoint placed"), A) || !TestNotNull(TEXT("Second waypoint placed"), B)) return false;

	FLayoutReplayTrack Track(*TestWorld.World);
	Track.Reset(0.0);
	TestTrue(TEXT("Renamed"), A->SetWaypointName(TEXT("Exit A")));
	Track.Record(1.0, 0.f, true);
	// Then they swap names (through a spare one, as a user must)
	A->SetWaypointName(TEXT("Spare"));
	B->SetWaypointName(TEXT("Exit A"));
	A->SetWaypointName(TEXT("Gate B"));
	Track.Record(2.0, 0.f, true);

	Track.Seek(0.5);
	TestEqual(TEXT("Seeking back restores the old name"), A->GetWaypointName(), FString(TEXT("Gate A")));
	TestEqual(TEXT("The other keeps its name"), B->GetWaypointName(), FString(TEXT("Gate B")));
	Track.Seek(1.5);
	TestEqual(TEXT("Forward again: renamed"), A->GetWaypointName(), FString(TEXT("Exit A")));
	Track.Seek(2.5);
	TestEqual(TEXT("Swapped: first"), A->GetWaypointName(), FString(TEXT("Gate B")));
	TestEqual(TEXT("Swapped: second"), B->GetWaypointName(), FString(TEXT("Exit A")));

	// Back across the swap in one seek: each wants the name the other holds
	Track.Seek(1.5);
	TestEqual(TEXT("Swap undone: first"), A->GetWaypointName(), FString(TEXT("Exit A")));
	TestEqual(TEXT("Swap undone: second"), B->GetWaypointName(), FString(TEXT("Gate B")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayLayoutFile, "CrowdCrush.Replay.Layout.Serialize", CC_TEST_FLAGS)
bool FCrowdCrushReplayLayoutFile::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector::ZeroVector);
	if (!TestNotNull(TEXT("Wall placed"), Wall)) return false;
	FLayoutReplayTrack Track(*TestWorld.World);
	Track.Reset(0.0);
	Wall->SetActorLocation(FVector(0, 800, Wall->GetActorLocation().Z));
	Track.Record(1.0, 0.f, true);

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Track.Serialize(Writer);
	TestTrue(TEXT("Its own data can be loaded"), Track.CanLoad(Bytes));
	TArray<uint8> Short(Bytes.GetData(), Bytes.Num() - 10);
	TestFalse(TEXT("Cut short can't"), Track.CanLoad(Short));

	// Another layout in the world when the file is loaded: the file's objects replace it
	Layout->DeleteObject(Wall);
	Layout->SpawnObject(Layout->FindObjectType(TEXT("Pillar")), FVector(-500, 0, 0));

	FLayoutReplayTrack Loaded(*TestWorld.World);
	FMemoryReader Reader(Bytes);
	Loaded.Serialize(Reader);
	TestFalse(TEXT("Read without error"), Reader.IsError());
	Loaded.Seek(1.0);

	const AActor* LoadedWall = CrowdCrushTests::FindOnlyObjectOfTypeName(*Layout, TEXT("Wall"));
	if (!TestNotNull(TEXT("The wall from the file"), LoadedWall)) return false;
	TestEqual(TEXT("At its recorded position"), LoadedWall->GetActorLocation().Y, 800.0, 0.1);
	TestNull(TEXT("The other layout's pillar gone"), CrowdCrushTests::FindOnlyObjectOfTypeName(*Layout, TEXT("Pillar")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayGateCounts, "CrowdCrush.Replay.Layout.GateCounts", CC_TEST_FLAGS)
bool FCrowdCrushReplayGateCounts::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout)) return false;

	AThroughputTrigger* Gate = Cast<AThroughputTrigger>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Throughput Gate")), FVector::ZeroVector));
	if (!TestNotNull(TEXT("Gate placed"), Gate)) return false;

	FLayoutReplayTrack Track(*TestWorld.World);
	Track.Reset(0.0);
	// Five crossings by 1 s, then Reset counts at 2 s
	const double Now = TestWorld.World->GetTimeSeconds();
	Gate->RestoreCounts(5, { Now, Now, Now, Now, Now }, Now);
	Track.Record(1.0, 0.f, true);
	Gate->ResetCounts();
	Track.Record(2.0, 0.f, true);

	Track.Seek(1.5);
	TestEqual(TEXT("Count as it was at 1.5 s"), Gate->GetCount(), 5);
	TestTrue(TEXT("Its crossings are in the flow rate"), Gate->GetFlowRate() > 0.f);
	TestEqual(TEXT("Recorded count at 0.5 s"), Track.GetGateCountAt(Track.FindId(Gate), 0.5), 0);

	Track.Seek(2.5);
	TestEqual(TEXT("Reset again at 2.5 s"), Gate->GetCount(), 0);
	TestEqual(TEXT("No flow after the reset"), Gate->GetFlowRate(), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayHeatmap, "CrowdCrush.Replay.Heatmap.RecordedSamples", CC_TEST_FLAGS)
bool FCrowdCrushReplayHeatmap::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	ADensityHeatmap* Heatmap = TestWorld.World->SpawnActor<ADensityHeatmap>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Heatmap spawned"), Heatmap)) return false;

	// 1 m² cells: 1 s with one agent in a cell, then 1 s with nobody, averages 0.5 people/m²
	const FVector CellCentre(50, 50, 0);
	Heatmap->Mode = EHeatmapMode::Cumulative;
	Heatmap->AddRecordedSample({ CellCentre }, 1.0);
	Heatmap->AddRecordedSample({}, 1.0);
	Heatmap->RefreshDisplay();
	TestEqual(TEXT("Cumulative from recorded samples"), Heatmap->GetDensityAt(CellCentre), 0.5f, 0.01f);

	// The live map shows the last sample as it is, unsmoothed; a 0 s sample leaves the average alone
	Heatmap->Mode = EHeatmapMode::Live;
	Heatmap->AddRecordedSample({ CellCentre, CellCentre }, 0.0);
	Heatmap->RefreshDisplay();
	TestEqual(TEXT("Live shows the moment"), Heatmap->GetDensityAt(CellCentre), 2.f, 0.01f);
	TestEqual(TEXT("Peak follows"), Heatmap->GetPeakDensity(), 2.f, 0.01f);
	Heatmap->Mode = EHeatmapMode::Cumulative;
	TestEqual(TEXT("Average unchanged by a 0 s sample"), Heatmap->GetDensityAt(CellCentre), 0.5f, 0.01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayResume, "CrowdCrush.Replay.Subsystem.RunFromHere", CC_TEST_FLAGS)
bool FCrowdCrushReplayResume::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Layout exists"), Run.Layout)) return false;
	Run.PlaceExit();
	Run.PlaceSpawner();
	if (!TestNotNull(TEXT("Exit placed"), Run.Exit) || !TestNotNull(TEXT("Spawner placed"), Run.Spawner)) return false;

	FMassEntityManager& Entities = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
	// Each agent's seed and spawn point, sorted (handles change on a restore)
	auto SeedsAndPlaces = [&Entities](TConstArrayView<FMassEntityHandle> Handles) {
		TArray<FString> Out;
		for (const FMassEntityHandle Handle : Handles) {
			const FCrowdAgentFragment* Crowd = Entities.GetFragmentDataPtr<FCrowdAgentFragment>(Handle);
			const FTransformFragment* Transform = Entities.GetFragmentDataPtr<FTransformFragment>(Handle);
			if (Crowd && Transform) {
				Out.Add(FString::Printf(TEXT("%d %s %.3f"), Crowd->DecisionSeed, *Transform->GetTransform().GetLocation().ToString(), Crowd->Personality.WalkSpeed));
			}
		}
		Out.Sort();
		return Out;
	};

	// One batch recorded at 1 s, a second at 2 s
	Run.SpawnBatch();
	Run.Advance(1.0);
	const TArray<FMassEntityHandle> FirstBatch = CrowdCrushTests::FindStepAgents(World);
	const TArray<FString> FirstBatchSeeds = SeedsAndPlaces(FirstBatch);
	const int32 SpawnerSeedAt1 = Run.Spawner->GetSpawnTimerState().RandomSeed;
	Run.SpawnBatch();
	Run.Advance(2.0);
	TestEqual(TEXT("Six agents live"), CrowdCrushTests::FindStepAgents(World).Num(), 6);
	TArray<FMassEntityHandle> SecondBatch = CrowdCrushTests::FindStepAgents(World);
	SecondBatch.RemoveAll([&FirstBatch](FMassEntityHandle Handle) { return FirstBatch.Contains(Handle); });
	const TArray<FString> SecondBatchSeeds = SeedsAndPlaces(SecondBatch);
	TestEqual(TEXT("Agents get different seeds"), TSet<FString>(SecondBatchSeeds).Num(), 3);
	TestEqual(TEXT("Six agents recorded"), Run.Replay->GetAgentTrack().GetAgents().Num(), 6);

	// Back to 1 s, edit the layout there and run from there: the first batch again, the second never happened (the
	// edit makes what was recorded after it not apply, so it's dropped)
	Run.Replay->Seek(1.0);
	TestTrue(TEXT("Scrubbing"), Run.Replay->IsScrubbing());
	Run.Exit->SetActorLocation(FVector(1000, 50, 0));
	FString Message;
	TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));
	TestFalse(TEXT("Live again"), Run.Replay->IsScrubbing());
	TestFalse(TEXT("Edited at the head: not following the recording"), Run.Replay->IsGuiding());
	TestEqual(TEXT("The recording ends there now"), Run.Replay->GetEndTime(), 1.0);

	const TArray<FMassEntityHandle> Agents = CrowdCrushTests::FindStepAgents(World);
	TestEqual(TEXT("The three agents of 1 s"), Agents.Num(), 3);
	TestEqual(TEXT("Counted as the spawner's"), Run.Spawner->GetAgentCount(), 3);
	UWaypointHandlerSubsystem* Waypoints = World.GetSubsystem<UWaypointHandlerSubsystem>();
	TestEqual(TEXT("Heading to the exit again"), Waypoints->GetNumAgentsOf(Run.Exit), 3);
	for (const FMassEntityHandle Handle : Agents) {
		const FCrowdAgentFragment* Crowd = Entities.GetFragmentDataPtr<FCrowdAgentFragment>(Handle);
		TestTrue(TEXT("Its target restored"), Crowd && Crowd->TargetWaypoint.Get() == Run.Exit);
		TestTrue(TEXT("Its steps restored"), Entities.GetConstSharedFragmentDataPtr<FControllerStorageFragment>(Handle) != nullptr);
		TestTrue(TEXT("Its random stream is at its decision point"), Crowd && Crowd->Random.GetCurrentSeed() == Crowd->DecisionSeed);
	}
	TestTrue(TEXT("Recorded from the new entities"), Run.Replay->GetAgentTrack().FindLiveAgent(Agents[0]) != INDEX_NONE);

	// Seeded: the resumed agents have their seeds back (and the places they were recorded at, to 2 cm)
	const TArray<FString> ResumedSeeds = SeedsAndPlaces(Agents);
	TestEqual(TEXT("Resumed agents"), ResumedSeeds.Num(), FirstBatchSeeds.Num());
	for (int32 Index = 0; Index < ResumedSeeds.Num() && Index < FirstBatchSeeds.Num(); ++Index) {
		TestEqual(TEXT("Resumed seed"), FCString::Atoi(*ResumedSeeds[Index]), FCString::Atoi(*FirstBatchSeeds[Index]));
	}
	// and the spawner its stream, so the batch it spawns next is the second batch again: same seeds, places, personalities
	TestEqual(TEXT("The spawner's stream restored"), Run.Spawner->GetSpawnTimerState().RandomSeed, SpawnerSeedAt1);
	Run.SpawnBatch();
	TArray<FMassEntityHandle> NextBatch = CrowdCrushTests::FindStepAgents(World);
	NextBatch.RemoveAll([&Agents](FMassEntityHandle Handle) { return Agents.Contains(Handle); });
	TestEqual(TEXT("The second batch again, exactly"), SeedsAndPlaces(NextBatch), SecondBatchSeeds);

	// Restart clears everything
	Run.Spawner->RestartSpawning();
	TestEqual(TEXT("Restart removes the resumed agents too"), CrowdCrushTests::FindStepAgents(World).Num(), 0);
	TestNotEqual(TEXT("Restart seeds the spawner afresh"), Run.Spawner->GetSpawnTimerState().RandomSeed, SpawnerSeedAt1);
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayGuided, "CrowdCrush.Replay.Subsystem.RunFromHereFollowsRecording", CC_TEST_FLAGS)
bool FCrowdCrushReplayGuided::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UCrowdSimulationSubsystem* Simulation = World.GetSubsystem<UCrowdSimulationSubsystem>();
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Simulation exists"), Simulation)) return false;
	Run.PlaceExit();
	Run.PlaceSpawner();
	if (!TestNotNull(TEXT("Spawner placed"), Run.Spawner)) return false;
	FMassEntityManager& Entities = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();

	// A batch recorded at 1 s, a second at 2 s, the recording ends at 3 s
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.SpawnBatch();
	Run.Advance(2.0);
	Run.Advance(3.0);

	// Run from 1 s, nothing edited: the rest of the recording stays and is followed
	Run.Replay->Seek(1.0);
	FString Message;
	TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));
	TestTrue(TEXT("Following the recording"), Run.Replay->IsGuiding());
	TestEqual(TEXT("The recording still ends at 3 s"), Run.Replay->GetEndTime(), 3.0);
	TestEqual(TEXT("The head is the live moment"), Run.Replay->GetHeadTime(), 1.0, 1e-6);
	TestEqual(TEXT("The three agents of 1 s"), CrowdCrushTests::FindStepAgents(World).Num(), 3);
	TestTrue(TEXT("Spawning held"), Simulation->IsSpawningHeld());
	Run.Spawner->Tick(Run.Spawner->spawnDelay + 0.1f);
	Run.Spawner->Tick(Run.Spawner->spawnDelay + 0.1f);
	TestEqual(TEXT("The spawner doesn't spawn"), CrowdCrushTests::FindStepAgents(World).Num(), 3);

	// Births come from the recording: the second batch at 2 s
	Run.Advance(1.5);
	TestEqual(TEXT("Not born yet at 1.5 s"), CrowdCrushTests::FindStepAgents(World).Num(), 3);
	Run.Advance(2.0);
	TestTrue(TEXT("Still following"), Run.Replay->IsGuiding());
	TArray<FMassEntityHandle> Agents = CrowdCrushTests::FindStepAgents(World);
	TestEqual(TEXT("The second batch, from the recording"), Agents.Num(), 6);
	TestEqual(TEXT("Counted as the spawner's"), Run.Spawner->GetAgentCount(), 6);
	TestEqual(TEXT("No new agents recorded"), Run.Replay->GetAgentTrack().GetAgents().Num(), 6);

	// An agent off its recorded place is pulled back: half the way in GuidedCorrectionTime
	const float CorrectionTime = UCrowdReplaySettings::Get()->GuidedCorrectionTime;
	TArray<FVector> RecordedPlaces;
	for (const FMassEntityHandle Handle : Agents) {
		RecordedPlaces.Add(Entities.GetFragmentDataPtr<FTransformFragment>(Handle)->GetTransform().GetLocation());
	}
	FTransformFragment* Moved = Entities.GetFragmentDataPtr<FTransformFragment>(Agents[0]);
	if (!TestNotNull(TEXT("Agent has a transform"), Moved)) return false;
	const FVector Recorded = Moved->GetTransform().GetLocation();
	Moved->GetMutableTransform().AddToTranslation(FVector(100, 0, 0));
	Run.Replay->AdvanceGuidedRun(CorrectionTime);
	TestEqual(TEXT("Half way back"), Entities.GetFragmentDataPtr<FTransformFragment>(Agents[0])->GetTransform().GetLocation().X, Recorded.X + 50.0, 3.0);
	// Too far off: made again at its recorded place
	Entities.GetFragmentDataPtr<FTransformFragment>(Agents[0])->GetMutableTransform().AddToTranslation(FVector(UCrowdReplaySettings::Get()->GuidedRebuildDistance * 2.0, 0, 0));
	Run.Replay->AdvanceGuidedRun(0.f);
	TestFalse(TEXT("Made again"), Entities.IsEntityValid(Agents[0]));
	Agents = CrowdCrushTests::FindStepAgents(World);
	TestEqual(TEXT("Still six"), Agents.Num(), 6);
	bool bAllAtRecordedPlaces = true;
	for (const FMassEntityHandle Handle : Agents) {
		const FVector Location = Entities.GetFragmentDataPtr<FTransformFragment>(Handle)->GetTransform().GetLocation();
		bAllAtRecordedPlaces &= RecordedPlaces.ContainsByPredicate([&Location](const FVector& Place) { return FVector::Dist2D(Place, Location) < 5.0; });
	}
	TestTrue(TEXT("Every agent at its recorded place"), bAllAtRecordedPlaces);

	// At the recording's end the free run takes over and records on, from the same agents
	Run.Advance(3.0);
	TestFalse(TEXT("Handed over"), Run.Replay->IsGuiding());
	TestFalse(TEXT("Spawning released"), Simulation->IsSpawningHeld());
	TestEqual(TEXT("Ends at 3 s"), Run.Replay->GetEndTime(), 3.0);
	Run.Advance(4.0);
	TestEqual(TEXT("Records on"), Run.Replay->GetEndTime(), 4.0);
	TestEqual(TEXT("The same agents recorded on"), Run.Replay->GetAgentTrack().GetAgents().Num(), 6);
	TestTrue(TEXT("Linked to the live entities"), Run.Replay->GetAgentTrack().FindLiveAgent(Agents.Last()) != INDEX_NONE);
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayGuidedEdit, "CrowdCrush.Replay.Subsystem.EditWhileFollowingDropsRest", CC_TEST_FLAGS)
bool FCrowdCrushReplayGuidedEdit::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UCrowdSimulationSubsystem* Simulation = World.GetSubsystem<UCrowdSimulationSubsystem>();
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Simulation exists"), Simulation)) return false;
	Run.PlaceExit();
	Run.PlaceSpawner();
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.SpawnBatch();
	Run.Advance(2.0);
	Run.Advance(3.0);

	Run.Replay->Seek(1.0);
	FString Message;
	TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));
	Run.Advance(1.5);
	TestTrue(TEXT("Following"), Run.Replay->IsGuiding());

	// The exit moved: what was recorded after now didn't have that, so it's dropped and the run goes on freely
	Run.Exit->SetActorLocation(FVector(1000, 50, 0));
	Run.Advance(2.0);
	TestFalse(TEXT("No longer following"), Run.Replay->IsGuiding());
	TestFalse(TEXT("Spawning released"), Simulation->IsSpawningHeld());
	TestEqual(TEXT("The recording ends where it was last followed"), Run.Replay->GetEndTime(), 1.5, 1e-6);
	TestEqual(TEXT("The second batch never came"), CrowdCrushTests::FindStepAgents(World).Num(), 3);
	Run.Advance(2.5);
	TestEqual(TEXT("Records on"), Run.Replay->GetEndTime(), 2.5, 1e-6);

	// Looking back during a guided run leaves it without dropping anything
	Run.Replay->Seek(1.0);
	TestTrue(TEXT("Run from Here again"), Run.Replay->PlayFromHead(Message));
	TestTrue(TEXT("Following again"), Run.Replay->IsGuiding());
	Run.Replay->Seek(1.2);
	TestFalse(TEXT("Scrubbing ends following"), Run.Replay->IsGuiding());
	TestEqual(TEXT("Nothing dropped"), Run.Replay->GetEndTime(), 2.5, 1e-6);
	TestTrue(TEXT("Live"), Run.Replay->ReturnToLive(Message));
	TestEqual(TEXT("Live is the end's crowd"), Run.Replay->GetHeadTime(), 2.5, 1e-6);
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayGuidedFixes, "CrowdCrush.Replay.Subsystem.FollowingFixesAgents", CC_TEST_FLAGS)
bool FCrowdCrushReplayGuidedFixes::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UCrowdSimulationSubsystem* Simulation = World.GetSubsystem<UCrowdSimulationSubsystem>();
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Simulation exists"), Simulation)) return false;
	Run.PlaceExit();
	Run.PlaceSpawner();
	FMassEntityManager& Entities = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
	UWaypointHandlerSubsystem* Waypoints = World.GetSubsystem<UWaypointHandlerSubsystem>();

	// Three agents from 1 s; one of them gone (despawned) between 3 s and 4 s; the recording ends at 6 s
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.Advance(2.0);
	Run.Advance(3.0);
	Entities.BatchDestroyEntities(MakeArrayView(CrowdCrushTests::FindStepAgents(World).GetData(), 1));
	Waypoints->ForgetDestroyedAgents();
	Run.Advance(4.0);
	Run.Advance(6.0);

	Run.Replay->Seek(1.0);
	FString Message;
	TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));
	TestTrue(TEXT("Following"), Run.Replay->IsGuiding());
	TArray<FMassEntityHandle> Agents = CrowdCrushTests::FindStepAgents(World);
	if (!TestEqual(TEXT("Three agents"), Agents.Num(), 3)) return false;

	// An agent on another step than recorded is left alone for GuidedStateGrace (1 s), then made again as recorded
	const FMassEntityHandle OffStep = Agents[0];
	Run.Advance(1.5);
	Entities.GetFragmentDataPtr<FControllerIndexFragment>(OffStep)->Index = 1;
	Run.Advance(1.6);
	Run.Advance(2.0);
	TestTrue(TEXT("Not made again within the grace"), Entities.IsEntityValid(OffStep));
	Run.Advance(2.7);
	TestFalse(TEXT("Made again after the grace"), Entities.IsEntityValid(OffStep));

	TestEqual(TEXT("Still three before the recorded death"), CrowdCrushTests::FindStepAgents(World).Num(), 3);

	// The recorded death: two agents from 4 s
	Run.Advance(4.0);
	Agents = CrowdCrushTests::FindStepAgents(World);
	TestEqual(TEXT("The recorded death removed the live agent"), Agents.Num(), 2);
	bool bAllOnFirstStep = true;
	for (const FMassEntityHandle Handle : Agents) {
		bAllOnFirstStep &= Entities.GetFragmentDataPtr<FControllerIndexFragment>(Handle)->Index == 0;
	}
	TestTrue(TEXT("Every agent on its recorded step"), bAllOnFirstStep);

	// An agent despawned while the recording still has it comes back after the grace
	Entities.BatchDestroyEntities(MakeArrayView(Agents.GetData(), 1));
	Waypoints->ForgetDestroyedAgents();
	Run.Advance(4.1);
	TestEqual(TEXT("Gone early: not yet back"), CrowdCrushTests::FindStepAgents(World).Num(), 1);
	Run.Advance(4.5);
	TestEqual(TEXT("Still not back within the grace"), CrowdCrushTests::FindStepAgents(World).Num(), 1);
	Run.Advance(5.2);
	TestEqual(TEXT("Back after the grace"), CrowdCrushTests::FindStepAgents(World).Num(), 2);

	// A new recording (Restart, a layout loaded) ends it and lets spawners spawn again
	TestTrue(TEXT("Spawning held"), Simulation->IsSpawningHeld());
	Run.Replay->ResetRecording();
	TestFalse(TEXT("Not following"), Run.Replay->IsGuiding());
	TestFalse(TEXT("Spawning released"), Simulation->IsSpawningHeld());
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayGuidedEditBetweenFollows, "CrowdCrush.Replay.Subsystem.EditBetweenFollowStepsNoDoubleBatch", CC_TEST_FLAGS)
bool FCrowdCrushReplayGuidedEditBetweenFollows::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay)) return false;
	Run.PlaceExit();
	Run.PlaceSpawner();
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.SpawnBatch();
	Run.Advance(2.0);
	Run.Advance(3.0);

	Run.Replay->Seek(1.0);
	FString Message;
	TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));
	Run.Advance(1.9);	// Followed at 1.9 s

	// The 2 s batch is made between two follow steps, then the layout is edited
	World.TimeSeconds = Run.Replay->GetClock().SimToWorld(2.0);
	Run.Replay->AdvanceGuidedRun(0.1f);
	TestTrue(TEXT("Still following"), Run.Replay->IsGuiding());
	TestEqual(TEXT("The 2 s batch made from the recording"), CrowdCrushTests::FindStepAgents(World).Num(), 6);
	Run.Exit->SetActorLocation(FVector(1000, 50, 0));
	Run.Replay->AdvanceGuidedRun(0.2f);

	// Cut at 1.9 s: the batch after it goes, and the spawner, put back as at 1.9 s, makes it again, once
	TestFalse(TEXT("No longer following"), Run.Replay->IsGuiding());
	TestEqual(TEXT("Ends where it was last followed"), Run.Replay->GetEndTime(), 1.9, 1e-6);
	TestEqual(TEXT("The later batch removed"), CrowdCrushTests::FindStepAgents(World).Num(), 3);
	Run.SpawnBatch();
	TestEqual(TEXT("Made again by its spawner, not doubled"), CrowdCrushTests::FindStepAgents(World).Num(), 6);
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayGuidedDeletedMapObject, "CrowdCrush.Replay.Subsystem.FollowsPastDeletedMapObject", CC_TEST_FLAGS)
bool FCrowdCrushReplayGuidedDeletedMapObject::RunTest(const FString& Parameters) {
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Cube mesh"), Cube)) return false;
	// A map object, deleted at 2 s in the recording: a seek before then can't bring it back
	CrowdCrushTests::FTestWorld TestWorld([Cube](UWorld& World) {
		AStaticMeshActor* Block = World.SpawnActor<AStaticMeshActor>(FVector(0, 500, 0), FRotator::ZeroRotator);
		Block->SetMobility(EComponentMobility::Movable);
		Block->GetStaticMeshComponent()->SetStaticMesh(Cube);
	});
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay)) return false;
	AActor* Block = Run.Layout->GetObjects().IsEmpty() ? nullptr : Run.Layout->GetObjects()[0].Actor.Get();
	if (!TestTrue(TEXT("Map object adopted"), Block && Run.Layout->IsLevelObject(Block))) return false;
	Run.PlaceExit();
	Run.PlaceSpawner();
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.Layout->DeleteObject(Block);
	Run.Advance(2.0);
	Run.Advance(3.0);

	// Nothing edited: following the recording, not dropping it
	Run.Replay->Seek(1.0);
	FString Message;
	TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));
	TestTrue(TEXT("Following, despite the map object it can't show"), Run.Replay->IsGuiding());
	Run.Advance(1.5);
	TestTrue(TEXT("Still following"), Run.Replay->IsGuiding());
	TestEqual(TEXT("The recording kept"), Run.Replay->GetEndTime(), 3.0);
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayLiveAfterSpawnerSeek,"CrowdCrush.Replay.Subsystem.LiveAfterSeekBeforeSpawner", CC_TEST_FLAGS)
bool FCrowdCrushReplayLiveAfterSpawnerSeek::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay)) return false;
	Run.PlaceExit();

	// The spawner is placed at 1 s; its agents are out by 2 s
	Run.Advance(1.0);
	Run.PlaceSpawner();
	if (!TestNotNull(TEXT("Spawner placed"), Run.Spawner)) return false;
	Run.Advance(1.5);
	Run.SpawnBatch();
	Run.Advance(2.0);

	// Looking at 0.5 s deletes the spawner (and its live agents with it); Live must bring both back
	Run.Replay->Seek(0.5);
	TestNull(TEXT("No spawner at 0.5 s"), CrowdCrushTests::FindOnlyObjectOfTypeName(*Run.Layout, TEXT("Spawner")));
	FString Message;
	TestTrue(TEXT("Live"), Run.Replay->ReturnToLive(Message));
	TestFalse(TEXT("Not scrubbing"), Run.Replay->IsScrubbing());

	ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(CrowdCrushTests::FindOnlyObjectOfTypeName(*Run.Layout, TEXT("Spawner")));
	if (!TestNotNull(TEXT("The spawner is back"), Spawner)) return false;
	TestEqual(TEXT("Its agents are back"), CrowdCrushTests::FindStepAgents(World).Num(), 3);
	TestEqual(TEXT("And its own again"), Spawner->GetAgentCount(), 3);
	TestEqual(TEXT("The recording still ends at 2 s"), Run.Replay->GetEndTime(), 2.0);
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayPlayback, "CrowdCrush.Replay.Subsystem.Playback", CC_TEST_FLAGS)
bool FCrowdCrushReplayPlayback::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	UCrowdSimulationSubsystem* Simulation = World.GetSubsystem<UCrowdSimulationSubsystem>();
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay) || !TestNotNull(TEXT("Simulation exists"), Simulation)) return false;

	Run.Replay->StartPlayback();
	TestFalse(TEXT("Nothing recorded: nothing to play"), Run.Replay->IsPlayingBack());

	Run.PlaceExit();
	Run.PlaceSpawner();
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.Advance(4.0);

	// From the end it starts at the beginning
	Run.Replay->StartPlayback();
	TestTrue(TEXT("Playing"), Run.Replay->IsPlayingBack());
	TestTrue(TEXT("Shows the past"), Run.Replay->IsScrubbing());
	TestEqual(TEXT("From the start"), Run.Replay->GetHeadTime(), Run.Replay->GetStartTime());

	// Real seconds times the speed asked for
	Run.Replay->AdvancePlayback(0.05);
	TestEqual(TEXT("0.05 s at speed 1"), Run.Replay->GetHeadTime(), 0.05, 1e-6);
	Simulation->SetSpeed(4.f);
	Run.Replay->AdvancePlayback(0.05);
	TestEqual(TEXT("0.2 s on at speed 4"), Run.Replay->GetHeadTime(), 0.25, 1e-6);
	// A slow frame doesn't skip ahead
	Run.Replay->AdvancePlayback(2.0);
	TestEqual(TEXT("A slow frame counts as MaxPlaybackStep"), Run.Replay->GetHeadTime(), 0.25 + UCrowdReplaySubsystem::MaxPlaybackStep * 4.0, 1e-6);
	const double Head = Run.Replay->GetHeadTime();

	// Stopped: the head stays; started again it carries on from there
	Run.Replay->StopPlayback();
	Run.Replay->AdvancePlayback(0.05);
	TestEqual(TEXT("Stopped"), Run.Replay->GetHeadTime(), Head, 1e-6);
	Run.Replay->StartPlayback();
	TestEqual(TEXT("Carries on from the head"), Run.Replay->GetHeadTime(), Head, 1e-6);

	// Stops at the end, still showing the past
	for (int32 Frame = 0; Frame < 100 && Run.Replay->IsPlayingBack(); ++Frame) {
		Run.Replay->AdvancePlayback(UCrowdReplaySubsystem::MaxPlaybackStep);
	}
	TestEqual(TEXT("At the end"), Run.Replay->GetHeadTime(), 4.0, 1e-6);
	TestFalse(TEXT("Stopped at the end"), Run.Replay->IsPlayingBack());
	TestTrue(TEXT("Still scrubbing"), Run.Replay->IsScrubbing());

	// Leaving the past stops it: Live, Run from Here, a new recording
	FString Message;
	Run.Replay->Seek(1.0);
	Run.Replay->StartPlayback();
	TestTrue(TEXT("Live"), Run.Replay->ReturnToLive(Message));
	TestFalse(TEXT("Live stops playback"), Run.Replay->IsPlayingBack());
	Run.Replay->Seek(1.0);
	Run.Replay->StartPlayback();
	TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));
	TestFalse(TEXT("Run from Here stops playback"), Run.Replay->IsPlayingBack());
	Run.Advance(2.0);
	Run.Replay->StartPlayback();
	Run.Replay->ResetRecording();
	TestFalse(TEXT("A new recording stops playback"), Run.Replay->IsPlayingBack());
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayFile, "CrowdCrush.Replay.Subsystem.SaveAndLoad", CC_TEST_FLAGS)
bool FCrowdCrushReplayFile::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay)) return false;

	const FString Directory = FPaths::AutomationTransientDir() / (TEXT("CrowdCrushReplay_") + FGuid::NewGuid().ToString());
	UCrowdReplaySubsystem::SetReplayDirectoryOverride(Directory);
	ON_SCOPE_EXIT {
		UCrowdReplaySubsystem::SetReplayDirectoryOverride(FString());
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};

	FString Message;
	TestFalse(TEXT("Nothing recorded: nothing to save"), Run.Replay->SaveToFile(UCrowdReplaySubsystem::GetReplayFilePath(TEXT("Empty")), Message));
	TestFalse(TEXT("A missing file isn't loaded"), Run.Replay->LoadFromFile(UCrowdReplaySubsystem::GetReplayFilePath(TEXT("Missing")), Message));
	TestFalse(TEXT("Not scrubbing after a failed load"), Run.Replay->IsScrubbing());

	Run.PlaceExit();
	Run.PlaceSpawner();
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.Advance(2.0);
	const FString File = UCrowdReplaySubsystem::GetReplayFilePath(TEXT("Rush hour"));
	if (!TestTrue(TEXT("Saved"), Run.Replay->SaveToFile(File, Message))) return false;
	TestEqual(TEXT("Listed"), UCrowdReplaySubsystem::FindSavedReplays(), TArray<FString>{ TEXT("Rush hour") });

	// A damaged copy changes nothing: the live crowd and the recording stay
	TArray<uint8> Bytes;
	FFileHelper::LoadFileToArray(Bytes, *File);
	const FString Damaged = UCrowdReplaySubsystem::GetReplayFilePath(TEXT("Damaged"));
	FFileHelper::SaveArrayToFile(TArrayView<const uint8>(Bytes.GetData(), Bytes.Num() / 2), *Damaged);
	AddExpectedError(TEXT("Failed to uncompress memory"), EAutomationExpectedErrorFlags::Contains, 1);	// The engine logs it as an error
	TestFalse(TEXT("A damaged file isn't loaded"), Run.Replay->LoadFromFile(Damaged, Message));
	TestFalse(TEXT("Not scrubbing"), Run.Replay->IsScrubbing());
	TestEqual(TEXT("The live crowd is untouched"), CrowdCrushTests::FindStepAgents(World).Num(), 3);
	TestEqual(TEXT("The recording is untouched"), Run.Replay->GetEndTime(), 2.0);

	// Loading the good one: shown paused at its end, the live crowd removed; running from its start brings the crowd back
	Run.Replay->ResetRecording();
	if (!TestTrue(TEXT("Loaded"), Run.Replay->LoadFromFile(File, Message))) return false;
	TestTrue(TEXT("Shown scrubbed"), Run.Replay->IsScrubbing());
	TestEqual(TEXT("Its end"), Run.Replay->GetEndTime(), 2.0);
	TestEqual(TEXT("Its agents"), Run.Replay->GetAgentTrack().GetAgents().Num(), 3);
	TestEqual(TEXT("The live crowd removed"), CrowdCrushTests::FindStepAgents(World).Num(), 0);
	TestTrue(TEXT("Live from its end"), Run.Replay->ReturnToLive(Message));
	TestEqual(TEXT("Its crowd made again"), CrowdCrushTests::FindStepAgents(World).Num(), 3);

	TestEqual(TEXT("File names cleaned"), UCrowdReplaySubsystem::CleanReplayName(TEXT("  rush hour?.  ")), FString(TEXT("rush hour")));
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

/**
 * Guards the replay against new agent state being added without it: every field of the agents' own fragments must be
 * either recorded by the replay (and restored by Run from Here) or deliberately left out. A field it doesn't know about
 * fails here, so whoever adds it decides, instead of resumed agents silently losing it.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayAgentFields, "CrowdCrush.Replay.Contracts.AgentFieldsKnown", CC_TEST_FLAGS)
bool FCrowdCrushReplayAgentFields::RunTest(const FString& Parameters) {
	struct FFragmentFields {
		const UScriptStruct* Fragment;
		TSet<FName> Recorded;	// Recorded in FReplayAgentState / FReplayAgent and restored in UCrowdReplaySubsystem::RestoreAtHead
		TSet<FName> NotRecorded;	// Left out on purpose, with the reason in the comment
	};
	const FFragmentFields Fragments[] = {
		{ FCrowdAgentFragment::StaticStruct(),
			// Random is restored from DecisionSeed (its stream at the last decision point), not saved itself
			{ TEXT("Personality"), TEXT("PersonalityProfile"), TEXT("bArrivedInCrowd"), TEXT("bWander"), TEXT("Destination"), TEXT("TargetWaypoint"),
				TEXT("Random"), TEXT("DecisionSeed"), TEXT("bLastWalkFailed") },
			// The old ACrowdSpawner and the disabled UCrowdAgentProcessor / UControllerFloorProcessor only; NextRouteAttempt only
			// paces planning again after a blocked route (Walk To Destination): a restored agent's walk starts afresh and sets it
			// again if its way is still closed
			{ TEXT("Spawner"), TEXT("CrowdID"), TEXT("CurrentWaypoint"), TEXT("IdleTimeLeft"), TEXT("bMovingToWaypoint"), TEXT("PathVersion"), TEXT("PathRetryTimeLeft"),
				TEXT("NextRouteAttempt") } },
		{ FControllerIndexFragment::StaticStruct(),
			{ TEXT("Index") },
			{ TEXT("bDone") } },	// The disabled UControllerFloorProcessor only
		{ FCrowdGroundFragment::StaticStruct(),
			{},
			// Caches UCrowdGroundProcessor / UCrowdCollisionProcessor rebuild from the navmesh on the agent's first frames
			{ TEXT("LastGround"), TEXT("LostTime"), TEXT("bHasGround"), TEXT("Walls"), TEXT("WallsOrigin"), TEXT("WallsRadius"), TEXT("WallsNavGeneration"),
				TEXT("GroundNavGeneration") } },
	};

	for (const FFragmentFields& Fields : Fragments) {
		TSet<FName> Found;
		for (TFieldIterator<FProperty> It(Fields.Fragment); It; ++It) {
			const FName Name = It->GetFName();
			Found.Add(Name);
			if (!Fields.Recorded.Contains(Name) && !Fields.NotRecorded.Contains(Name)) {
				AddError(FString::Printf(TEXT("%s has a field the crowd replay doesn't know about: %s. If agents need it after Run from Here, ")
					TEXT("record and restore it (Docs/CrowdReplay.md, \"New crowd behaviour and the replay\"); then add it to this test's ")
					TEXT("Recorded list, or to NotRecorded with the reason."), *Fields.Fragment->GetName(), *Name.ToString()));
			}
		}
		// A renamed or removed field must be updated here too, so the lists stay true
		for (const TSet<FName>* Listed : { &Fields.Recorded, &Fields.NotRecorded }) {
			for (const FName Name : *Listed) {
				TestTrue(FString::Printf(TEXT("%s still has %s (update this test's lists)"), *Fields.Fragment->GetName(), *Name.ToString()), Found.Contains(Name));
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplaySubsystem, "CrowdCrush.Replay.Subsystem.Registered", CC_TEST_FLAGS)
bool FCrowdCrushReplaySubsystem::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(TestWorld.World);
	if (!TestNotNull(TEXT("Every game world records"), Replay)) return false;
	ULayoutReplaySubsystem* LayoutReplay = TestWorld.World->GetSubsystem<ULayoutReplaySubsystem>();
	TestTrue(TEXT("The layout track is registered"), LayoutReplay && LayoutReplay->GetTrack());
	TestFalse(TEXT("Not scrubbing at the start"), Replay->IsScrubbing());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Layout agent (LayoutAgent plugin: the MCP server's protocol and tools, driven without HTTP)
// ---------------------------------------------------------------------------------------------------------------------


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentProtocol, "CrowdCrush.LayoutAgent.Protocol", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentProtocol::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);

	const FExchange Init = Send(*Server, TEXT("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"test\",\"version\":\"1\"}}}"));
	TestEqual(TEXT("initialize answers 200"), Init.Status, 200);
	if (!TestNotNull(TEXT("initialize has a response"), Init.Response.Get())) return false;
	const TSharedPtr<FJsonObject> Result = Init.Response->GetObjectField(TEXT("result"));
	TestEqual(TEXT("It speaks the client's version"), Result->GetStringField(TEXT("protocolVersion")), FString(TEXT("2025-06-18")));
	TestTrue(TEXT("It offers tools"), Result->GetObjectField(TEXT("capabilities"))->HasField(TEXT("tools")));

	const FExchange OldClient = Send(*Server, TEXT("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"1999-01-01\"}}"));
	if (!TestNotNull(TEXT("initialize with an unknown version has a response"), OldClient.Response.Get())) return false;
	TestEqual(TEXT("An unknown version gets the newest"), OldClient.Response->GetObjectField(TEXT("result"))->GetStringField(TEXT("protocolVersion")),
		FMcpServer::GetSupportedProtocolVersions()[0]);

	const FExchange Notification = Send(*Server, TEXT("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}"));
	TestEqual(TEXT("A notification gets 202"), Notification.Status, 202);
	TestNull(TEXT("... and no body"), Notification.Response.Get());

	const FExchange List = Send(*Server, TEXT("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/list\"}"));
	if (!TestNotNull(TEXT("tools/list has a response"), List.Response.Get())) return false;
	TArray<FString> Names;
	for (const TSharedPtr<FJsonValue>& Tool : List.Response->GetObjectField(TEXT("result"))->GetArrayField(TEXT("tools"))) {
		Names.Add(Tool->AsObject()->GetStringField(TEXT("name")));
		TestTrue(TEXT("Every tool has an object schema"), Tool->AsObject()->GetObjectField(TEXT("inputSchema"))->GetStringField(TEXT("type")) == TEXT("object"));
	}
	for (const TCHAR* Expected : { TEXT("get_layout"), TEXT("place_objects"), TEXT("update_objects"), TEXT("delete_objects"), TEXT("configure_spawner"),
		TEXT("validate_layout"), TEXT("run_simulation"), TEXT("get_metrics"), TEXT("capture_view"), TEXT("save_layout"), TEXT("open_project"),
		TEXT("fit_floor"), TEXT("heatmap_settings"), TEXT("navmesh_settings"), TEXT("import_floorplan"), TEXT("get_agents"), TEXT("explain_route"), TEXT("query_navmesh"), TEXT("get_log") }) {
		TestTrue(FString::Printf(TEXT("tools/list has %s"), Expected), Names.Contains(Expected));
	}

	const FExchange Unknown = Send(*Server, TEXT("{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"nope\"}"));
	TestTrue(TEXT("An unknown method is JSON-RPC error -32601"), Unknown.Response && Unknown.Response->GetObjectField(TEXT("error"))->GetIntegerField(TEXT("code")) == -32601);
	const FExchange NoMethod = Send(*Server, TEXT("{\"jsonrpc\":\"2.0\",\"id\":5}"));
	TestTrue(TEXT("A request without a method is JSON-RPC error -32600"), NoMethod.Response && NoMethod.Response->GetObjectField(TEXT("error"))->GetIntegerField(TEXT("code")) == -32600);
	TestEqual(TEXT("A body that isn't JSON is a bad request"), Send(*Server, TEXT("not json")).Status, 400);
	const FExchange UnknownTool = Send(*Server, ToolCallBody(TEXT("no_such_tool"), TEXT("{}")));
	TestTrue(TEXT("An unknown tool is JSON-RPC error -32602"), UnknownTool.Response && UnknownTool.Response->GetObjectField(TEXT("error"))->GetIntegerField(TEXT("code")) == -32602);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentOrigin, "CrowdCrush.LayoutAgent.Origin", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentOrigin::RunTest(const FString& Parameters) {
	TestTrue(TEXT("No Origin (an MCP client) is allowed"), FMcpServer::IsAllowedOrigin(FString()));
	TestTrue(TEXT("localhost with a port"), FMcpServer::IsAllowedOrigin(TEXT("http://localhost:3000")));
	TestTrue(TEXT("127.0.0.1"), FMcpServer::IsAllowedOrigin(TEXT("http://127.0.0.1")));
	TestTrue(TEXT("[::1] with a port"), FMcpServer::IsAllowedOrigin(TEXT("http://[::1]:8100")));
	TestFalse(TEXT("Another site is refused"), FMcpServer::IsAllowedOrigin(TEXT("https://evil.example")));
	TestFalse(TEXT("A localhost look-alike is refused"), FMcpServer::IsAllowedOrigin(TEXT("http://localhost.evil.example")));
	TestFalse(TEXT("The 'null' origin is refused"), FMcpServer::IsAllowedOrigin(TEXT("null")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentPlace, "CrowdCrush.LayoutAgent.PlaceAndRead", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentPlace::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);

	const FToolCall Placed = CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":[
		{"type":"Wall","location":[2,3,0.5],"yaw":90,"size":[6,0.3,2.5]},
		{"type":"Waypoint","location":[10,0],"name":"Exit_A","sets":["Exits"]},
		{"type":"Throughput Gate","location":[5,5,0],"plane_size":[3,2]},
		{"type":"Teleporter","location":[0,0]},
		{"type":"Waypoint","location":[0,0],"size":[1,1,1]}
	]})"));
	if (!TestTrue(TEXT("Placing succeeds"), Succeeded(Placed))) return false;
	TestEqual(TEXT("Three are placed"), Placed.Json->GetArrayField(TEXT("placed")).Num(), 3);
	TestEqual(TEXT("The unknown type and the sized waypoint are errors"), Placed.Json->GetArrayField(TEXT("errors")).Num(), 2);
	TestEqual(TEXT("... and the sized waypoint wasn't placed"), TestWorld.World->GetSubsystem<ULayoutEditorSystem>()->GetPlacedObjectCount(), 3);

	const TSharedPtr<FJsonObject> Wall = FindInLayout(*Server, PlacedId(Placed, 0));
	if (TestNotNull(TEXT("The wall is in the layout"), Wall.Get())) {
		TestTrue(TEXT("It stands on its location"), ReadVector(*Wall, TEXT("location")).Equals(FVector(2.0, 3.0, 0.5), 0.01));
		TestTrue(TEXT("It has its size"), ReadVector(*Wall, TEXT("size")).Equals(FVector(6.0, 0.3, 2.5), 0.01));
		TestEqual(TEXT("It has its yaw"), Wall->GetNumberField(TEXT("yaw")), 90.0, 0.01);
		TestEqual(TEXT("It's a block"), Wall->GetStringField(TEXT("kind")), FString(TEXT("block")));
	}
	const TSharedPtr<FJsonObject> Waypoint = FindInLayout(*Server, TEXT("Exit_A"));	// Found by its waypoint name too
	if (TestNotNull(TEXT("The waypoint is found by its name"), Waypoint.Get())) {
		TestTrue(TEXT("It stands on the floor (z 0 when only x, y are given)"), ReadVector(*Waypoint, TEXT("location")).Equals(FVector(10.0, 0.0, 0.0), 0.01));
		TestEqual(TEXT("It's in its set"), Waypoint->GetArrayField(TEXT("sets"))[0]->AsString(), FString(TEXT("Exits")));
	}
	const TSharedPtr<FJsonObject> Gate = FindInLayout(*Server, PlacedId(Placed, 2));
	if (TestNotNull(TEXT("The gate is in the layout"), Gate.Get())) {
		TestTrue(TEXT("The gate stands on the floor, its plane above it"), ReadVector(*Gate, TEXT("location")).Equals(FVector(5.0, 5.0, 0.0), 0.01));
		TestEqual(TEXT("It has its plane size"), Gate->GetArrayField(TEXT("plane_size"))[0]->AsNumber(), 3.0, 0.01);
	}

	ULayoutUndoRedoSystem* Undo = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	TestEqual(TEXT("One undo step for the whole batch"), Undo->GetUndoStepCount(), 1);
	TestTrue(TEXT("Nothing to place is an error"), FailedWithError(CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":"wall"})"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentArrival, "CrowdCrush.LayoutAgent.ArrivalArea", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentArrival::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);

	// Clamped to the limits; only waypoints and spawners take them
	const FToolCall Placed = CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":[
		{"type":"Waypoint","location":[0,0],"name":"Platform","arrival_area":[60,2],"arrival_tolerance":0.5},
		{"type":"Wall","location":[5,0],"arrival_area":[1,1]},
		{"type":"Wall","location":[5,0],"arrival_tolerance":1}
	]})"));
	if (!TestTrue(TEXT("Placing succeeds"), Succeeded(Placed))) return false;
	TestEqual(TEXT("Walls with arrival settings are errors"), Placed.Json->GetArrayField(TEXT("errors")).Num(), 2);
	TSharedPtr<FJsonObject> Platform = FindInLayout(*Server, TEXT("Platform"));
	if (!TestNotNull(TEXT("The waypoint is placed"), Platform.Get())) return false;
	const TArray<TSharedPtr<FJsonValue>> Area = Platform->GetArrayField(TEXT("arrival_area"));
	TestTrue(TEXT("Area clamped to 50 m long, 2 m wide"), Area.Num() == 2 && FMath::IsNearlyEqual(Area[0]->AsNumber(), double(ABaseWaypoint::MaxArrivalAreaSize))
		&& FMath::IsNearlyEqual(Area[1]->AsNumber(), 2.0));
	TestEqual(TEXT("Its tolerance"), Platform->GetNumberField(TEXT("arrival_tolerance")), 0.5, 0.001);

	// Changed by update_objects, one undo step
	const FToolCall Updated = CallTool(*Server, TEXT("update_objects"), FString::Printf(TEXT(R"({"objects":[{"id":"%s","arrival_tolerance":1.5}]})"), *PlacedId(Placed, 0)));
	if (!TestTrue(TEXT("Updating succeeds"), Succeeded(Updated))) return false;
	Platform = FindInLayout(*Server, TEXT("Platform"));
	TestTrue(TEXT("New tolerance"), Platform && FMath::IsNearlyEqual(Platform->GetNumberField(TEXT("arrival_tolerance")), 1.5, 0.001));
	TestFalse(TEXT("Undo works"), CallTool(*Server, TEXT("undo")).bIsError);
	Platform = FindInLayout(*Server, TEXT("Platform"));
	TestTrue(TEXT("Undo puts the tolerance back"), Platform && FMath::IsNearlyEqual(Platform->GetNumberField(TEXT("arrival_tolerance")), 0.5, 0.001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentUpdateUndo, "CrowdCrush.LayoutAgent.UpdateDeleteUndo", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentUpdateUndo::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);

	const FToolCall Placed = CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":[{"type":"Box","location":[1,1,2]},{"type":"Pillar","location":[4,4,0]}]})"));
	const FString Box = PlacedId(Placed, 0);
	const FString Pillar = PlacedId(Placed, 1);
	if (!TestFalse(TEXT("Both are placed"), Box.IsEmpty() || Pillar.IsEmpty())) return false;

	const FToolCall Updated = CallTool(*Server, TEXT("update_objects"),
		FString::Printf(TEXT(R"({"objects":[{"id":"%s","location":[7,8],"size":[2,2,0.5]},{"id":"%s","yaw":45,"sets":["X"]},{"id":"Nobody"}]})"), *Box, *Pillar));
	if (!TestTrue(TEXT("Updating succeeds"), Succeeded(Updated))) return false;
	TestEqual(TEXT("The pillar's sets and the missing id are errors"), Updated.Json->GetArrayField(TEXT("errors")).Num(), 2);
	TSharedPtr<FJsonObject> BoxJson = FindInLayout(*Server, Box);
	if (!TestNotNull(TEXT("The box is still there"), BoxJson.Get())) return false;
	TestTrue(TEXT("The box moved in x, y and kept its height"), ReadVector(*BoxJson, TEXT("location")).Equals(FVector(7.0, 8.0, 2.0), 0.01));
	TestTrue(TEXT("The box was resized, standing on the same point"), ReadVector(*BoxJson, TEXT("size")).Equals(FVector(2.0, 2.0, 0.5), 0.01));
	const TSharedPtr<FJsonObject> PillarJson = FindInLayout(*Server, Pillar);
	TestTrue(TEXT("The pillar with an error didn't turn either"), PillarJson && FMath::IsNearlyZero(PillarJson->GetNumberField(TEXT("yaw")), 0.01));

	TestFalse(TEXT("Undo works"), CallTool(*Server, TEXT("undo")).bIsError);
	BoxJson = FindInLayout(*Server, Box);
	if (!TestNotNull(TEXT("The box is there after undo"), BoxJson.Get())) return false;
	TestTrue(TEXT("Undo puts the box back"), ReadVector(*BoxJson, TEXT("location")).Equals(FVector(1.0, 1.0, 2.0), 0.01));
	TestTrue(TEXT("... at its old size"), ReadVector(*BoxJson, TEXT("size")).Equals(FVector(1.0, 1.0, 1.0), 0.01));
	TestFalse(TEXT("Redo works"), CallTool(*Server, TEXT("redo")).bIsError);
	BoxJson = FindInLayout(*Server, Box);
	TestTrue(TEXT("Redo moves it again"), BoxJson && ReadVector(*BoxJson, TEXT("location")).Equals(FVector(7.0, 8.0, 2.0), 0.01));

	const FToolCall Deleted = CallTool(*Server, TEXT("delete_objects"), FString::Printf(TEXT(R"({"ids":["%s"]})"), *Pillar));
	if (!TestTrue(TEXT("Deleting succeeds"), Succeeded(Deleted))) return false;
	TestEqual(TEXT("The pillar is deleted"), Deleted.Json->GetArrayField(TEXT("deleted")).Num(), 1);
	TestNull(TEXT("It's gone from the layout"), FindInLayout(*Server, Pillar).Get());
	const FToolCall Undone = CallTool(*Server, TEXT("undo"));
	if (!TestTrue(TEXT("Undo brings it back, as an object made again"), Succeeded(Undone) && Undone.Json->GetBoolField(TEXT("applied"))
		&& Undone.Json->GetArrayField(TEXT("added")).Num() == 1 && Undone.Json->GetArrayField(TEXT("deleted")).IsEmpty())) return false;
	const FString MadeAgain = Undone.Json->GetArrayField(TEXT("added"))[0]->AsString();
	TestFalse(TEXT("... not also listed as changed"), Undone.Json->GetArrayField(TEXT("changed")).ContainsByPredicate(
		[&MadeAgain](const TSharedPtr<FJsonValue>& Value) { return Value->AsString() == MadeAgain; }));
	const FToolCall Redone = CallTool(*Server, TEXT("redo"));
	TestTrue(TEXT("Redo deletes it again, by the id undo made it with"), Succeeded(Redone) && Redone.Json->GetArrayField(TEXT("deleted")).Num() == 1
		&& Redone.Json->GetArrayField(TEXT("deleted"))[0]->AsString() == MadeAgain);
	CallTool(*Server, TEXT("undo"));

	TestTrue(TEXT("ids and all together are refused"), FailedWithError(CallTool(*Server, TEXT("delete_objects"), FString::Printf(TEXT(R"({"ids":["%s"],"all":true})"), *Box))));
	CallTool(*Server, TEXT("delete_objects"), TEXT(R"({"all":true})"));
	TestEqual(TEXT("all deletes every placed object"), TestWorld.World->GetSubsystem<ULayoutEditorSystem>()->GetPlacedObjectCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentChangeWithSelection, "CrowdCrush.LayoutAgent.ChangeWithSelection", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentChangeWithSelection::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);
	ULayoutUndoRedoSystem* Undo = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	const FToolCall Placed = CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":[{"type":"Box","location":[0,0,0]},{"type":"Box","location":[5,0,0]}]})"));
	const FLayoutObject* A = FindLayoutObject(*TestWorld.World->GetSubsystem<ULayoutEditorSystem>(), PlacedId(Placed, 0));
	if (!TestNotNull(TEXT("Box A is placed"), A)) return false;
	AActor* ActorA = A->Actor;
	const CrowdCrushTests::FSelection SelectedA = { ActorA };

	// The user moves the selected A and the agent moves B before A's move has settled: two steps, A's first
	CrowdCrushTests::SettleUndo(*Undo, SelectedA);
	const int32 StepsBefore = Undo->GetUndoStepCount();
	ActorA->AddActorWorldOffset(FVector(100.0, 0.0, 0.0));
	Undo->Update(SelectedA, false);
	CallTool(*Server, TEXT("update_objects"), FString::Printf(TEXT(R"({"objects":[{"id":"%s","location":[5,3,0]}]})"), *PlacedId(Placed, 1)));
	TestEqual(TEXT("The user's move and the agent's move are two steps"), Undo->GetUndoStepCount(), StepsBefore + 2);
	CrowdCrushTests::SettleUndo(*Undo, SelectedA);
	TestEqual(TEXT("... and the watcher doesn't record either again"), Undo->GetUndoStepCount(), StepsBefore + 2);

	// The agent moves the selected A: one step, not recorded again by the watcher
	CallTool(*Server, TEXT("update_objects"), FString::Printf(TEXT(R"({"objects":[{"id":"%s","location":[0,6,0]}]})"), *PlacedId(Placed, 0)));
	CrowdCrushTests::SettleUndo(*Undo, SelectedA);
	TestEqual(TEXT("An agent edit of a selected object is one step"), Undo->GetUndoStepCount(), StepsBefore + 3);
	Undo->Undo();
	TestTrue(TEXT("Undo puts it back where the user left it"), ActorA->GetActorLocation().Equals(FVector(100.0, 0.0, ActorA->GetActorLocation().Z), 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentSpawner, "CrowdCrush.LayoutAgent.ConfigureSpawner", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentSpawner::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);

	const FToolCall Placed = CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":[
		{"type":"Spawner","location":[0,0],"name":"Entrance"},
		{"type":"Waypoint","location":[10,0],"name":"Gantry_1","sets":["Gantries"]},
		{"type":"Waypoint","location":[10,4],"name":"Gantry_2","sets":["Gantries"]},
		{"type":"Waypoint","location":[20,0],"name":"Platform"}
	]})"));
	if (!TestTrue(TEXT("Placing succeeds"), Succeeded(Placed))) return false;
	TestEqual(TEXT("All four are placed"), Placed.Json->GetArrayField(TEXT("placed")).Num(), 4);

	const FToolCall Configured = CallTool(*Server, TEXT("configure_spawner"), TEXT(R"({"id":"Entrance","batch_count":3,"spawn_delay":2.5,
		"spawn_area":[2,4],"steps":[{"type":"walk","mode":"SET","target":"Gantries"},{"type":"walk","target":"Platform"},{"type":"end"}]})"));
	if (!TestTrue(TEXT("Configuring succeeds"), Succeeded(Configured))) return false;
	TestEqual(TEXT("No problems: every target exists"), Configured.Json->GetArrayField(TEXT("problems")).Num(), 0);
	TestEqual(TEXT("No warnings: it ends"), Configured.Json->GetArrayField(TEXT("warnings")).Num(), 0);

	ASpawnerWaypoint* Spawner = FindSpawner(TestWorld.World, TEXT("Entrance"));
	if (!TestNotNull(TEXT("The spawner is found by its name"), Spawner)) return false;
	TestEqual(TEXT("Batch count"), Spawner->batchCount, 3);
	TestEqual(TEXT("Spawn delay"), Spawner->spawnDelay, 2.5f);
	TestEqual(TEXT("Spawn area length"), Spawner->spawnLength, 2.f);
	TestEqual(TEXT("Spawn area width"), Spawner->spawnWidth, 4.f);
	if (TestEqual(TEXT("Three steps"), Spawner->controllers.Num(), 3)) {
		const FControllerEntryPaths First = FControllerEntryPaths::FromEntry(Spawner->controllers[0]);
		TestEqual(TEXT("Step 1 walks"), First.StepType, FString(TEXT("/Script/CrowdSim.ControllerFloorFragment")));
		TestEqual(TEXT("... to a set"), First.Mode, FString(TEXT("SET")));
		TestEqual(TEXT("... of waypoints"), First.TargetClass, FString(TEXT("/Script/CrowdSim.Waypoint")));
		TestEqual(TEXT("Step 2 targets by name"), FControllerEntryPaths::FromEntry(Spawner->controllers[1]).Mode, FString(TEXT("NAME")));
		TestTrue(TEXT("Step 3 despawns"), Spawner->controllers[2].IsStep<FControllerEndFragment>());
	}

	// Undo and redo of the whole configuration (RecordChange)
	ULayoutUndoRedoSystem* Undo = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	Undo->Undo();
	TestEqual(TEXT("Undo puts the batch count back"), Spawner->batchCount, 1);
	TestEqual(TEXT("... and the steps"), Spawner->controllers.Num(), 0);
	Undo->Redo();
	TestEqual(TEXT("Redo sets them again"), Spawner->controllers.Num(), 3);

	const FToolCall Limits = CallTool(*Server, TEXT("configure_spawner"), TEXT(R"({"id":"Entrance","batch_count":100000,"spawn_delay":0.01,"spawn_area":[500,500]})"));
	TestTrue(TEXT("Out-of-range settings are accepted"), Succeeded(Limits));
	TestEqual(TEXT("... with the batch clamped to the editor's limit"), Spawner->batchCount, ASpawnerWaypoint::MaxBatchCount);
	TestEqual(TEXT("... the delay too"), Spawner->spawnDelay, ASpawnerWaypoint::MinEditableSpawnDelay);
	TestEqual(TEXT("... and the area"), Spawner->spawnLength, ASpawnerWaypoint::MaxSpawnAreaSize);

	const FToolCall Missing = CallTool(*Server, TEXT("configure_spawner"), TEXT(R"({"id":"Entrance","steps":[{"type":"walk","target":"Nowhere"}]})"));
	if (!TestTrue(TEXT("A target that doesn't exist yet is allowed"), Succeeded(Missing))) return false;
	TestEqual(TEXT("... as a problem"), Missing.Json->GetArrayField(TEXT("problems")).Num(), 1);
	TestEqual(TEXT("... and a warning (no end step)"), Missing.Json->GetArrayField(TEXT("warnings")).Num(), 1);

	// get_layout's steps can be sent back as they are, including one without a target yet
	Spawner->AddWalkStep();
	const TSharedPtr<FJsonObject> SpawnerJson = FindInLayout(*Server, TEXT("Entrance"));
	if (!TestNotNull(TEXT("The spawner is in the layout"), SpawnerJson.Get())) return false;
	TSharedRef<FJsonObject> RoundTrip = MakeShared<FJsonObject>();
	RoundTrip->SetStringField(TEXT("id"), TEXT("Entrance"));
	RoundTrip->SetArrayField(TEXT("steps"), SpawnerJson->GetArrayField(TEXT("steps")));
	FString RoundTripJson;
	FJsonSerializer::Serialize(RoundTrip, TJsonWriterFactory<>::Create(&RoundTripJson));
	TestTrue(TEXT("Steps round-trip"), Succeeded(CallTool(*Server, TEXT("configure_spawner"), RoundTripJson)));
	TestEqual(TEXT("... unchanged"), Spawner->controllers.Num(), 2);

	TestTrue(TEXT("A bad step type is refused"), FailedWithError(CallTool(*Server, TEXT("configure_spawner"), TEXT(R"({"id":"Entrance","steps":[{"type":"fly"}]})"))));
	TestEqual(TEXT("... and changes nothing"), Spawner->controllers.Num(), 2);
	TestTrue(TEXT("A waypoint isn't a spawner"), FailedWithError(CallTool(*Server, TEXT("configure_spawner"), TEXT(R"({"id":"Platform"})"))));
	TestTrue(TEXT("An unknown personality is refused"), FailedWithError(CallTool(*Server, TEXT("configure_spawner"), TEXT(R"({"id":"Entrance","personality":"Nobody"})"))));

	const FToolCall Validated = CallTool(*Server, TEXT("validate_layout"));
	if (!TestTrue(TEXT("validate_layout runs"), Succeeded(Validated))) return false;
	TestFalse(TEXT("... and finds problems (no navmesh, missing target)"), Validated.Json->GetBoolField(TEXT("ok")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentSimulation, "CrowdCrush.LayoutAgent.Simulation", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentSimulation::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);
	CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":[{"type":"Spawner","location":[0,0],"name":"Entrance"},{"type":"Throughput Gate","location":[5,0]}]})"));

	const FToolCall Metrics = CallTool(*Server, TEXT("get_metrics"));
	if (!TestTrue(TEXT("get_metrics answers"), Succeeded(Metrics))) return false;
	TestEqual(TEXT("It lists the spawner"), Metrics.Json->GetArrayField(TEXT("spawners")).Num(), 1);
	const TSharedPtr<FJsonObject> SpawnerMetrics = Metrics.Json->GetArrayField(TEXT("spawners"))[0]->AsObject();
	TestTrue(TEXT("... with its outcomes: none arrived or failing yet"), SpawnerMetrics->GetIntegerField(TEXT("arrived")) == 0 && SpawnerMetrics->GetIntegerField(TEXT("failing")) == 0);
	TestFalse(TEXT("No recording yet: no journeys"), Metrics.Json->HasField(TEXT("journeys")));
	TestEqual(TEXT("... and the gate"), Metrics.Json->GetArrayField(TEXT("gates")).Num(), 1);
	TestTrue(TEXT("... and the agents"), Metrics.Json->HasField(TEXT("agents")));
	TestTrue(TEXT("... and both clocks"), Metrics.Json->HasField(TEXT("time")) && Metrics.Json->HasField(TEXT("timeline_time")));

	// The test world has no game mode, so the engine's game pause doesn't take: only the answer is checked
	const FToolCall Paused = CallTool(*Server, TEXT("simulation"), TEXT(R"({"action":"pause"})"));
	TestTrue(TEXT("pause answers with the pause state"), Succeeded(Paused) && Paused.Json->HasField(TEXT("paused")));
	const FToolCall Played = CallTool(*Server, TEXT("simulation"), TEXT(R"({"action":"play"})"));
	TestTrue(TEXT("play answers, not paused"), Succeeded(Played) && !Played.Json->GetBoolField(TEXT("paused")));
	TestTrue(TEXT("An unknown action is refused"), FailedWithError(CallTool(*Server, TEXT("simulation"), TEXT(R"({"action":"rewind"})"))));
	TestTrue(TEXT("A run without seconds is refused"), FailedWithError(CallTool(*Server, TEXT("run_simulation"))));
	TestTrue(TEXT("A run too long is refused"), FailedWithError(CallTool(*Server, TEXT("run_simulation"), TEXT(R"({"seconds":100000})"))));

	// A run answers later; a second one meanwhile is refused; stopping the server ends the first with an error
	const TSharedRef<FExchange> Run = SendAsync(*Server, ToolCallBody(TEXT("run_simulation"), TEXT(R"({"seconds":30})")));
	TestFalse(TEXT("A run doesn't answer at once"), ReadToolCall(*Run).bAnswered);
	TestTrue(TEXT("A second run is refused"), FailedWithError(CallTool(*Server, TEXT("run_simulation"), TEXT(R"({"seconds":5})"))));
	TestTrue(TEXT("... and so is restarting meanwhile"), FailedWithError(CallTool(*Server, TEXT("simulation"), TEXT(R"({"action":"restart"})"))));
	LayoutAgentTools::CancelPendingCalls(TEXT("Test over."));
	TestTrue(TEXT("Cancelling answers the run with an error"), FailedWithError(ReadToolCall(*Run)));
	TestTrue(TEXT("A new run can start after"), !ReadToolCall(*SendAsync(*Server, ToolCallBody(TEXT("run_simulation"), TEXT(R"({"seconds":1})")))).bAnswered);
	LayoutAgentTools::CancelPendingCalls(TEXT("Test over."));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentSave, "CrowdCrush.LayoutAgent.SaveAndLoad", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentSave::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTempLayoutFiles Files;
	{
		CrowdCrushTests::FTestWorld TestWorld;
		TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);
		CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":[{"type":"Floor","location":[0,0,0],"size":[20,10,0.2]},{"type":"Waypoint","location":[3,0],"name":"Exit"}]})"));
		TestTrue(TEXT("Saving without a name or open project fails"), FailedWithError(CallTool(*Server, TEXT("save_layout"))));
		TestTrue(TEXT("Saving under a name works"), Succeeded(CallTool(*Server, TEXT("save_layout"), TEXT(R"({"name":"AgentLayout"})"))));
		const FToolCall Listed = CallTool(*Server, TEXT("list_layouts"));
		if (!TestTrue(TEXT("list_layouts answers"), Succeeded(Listed))) return false;
		bool bListed = false;
		for (const TSharedPtr<FJsonValue>& Name : Listed.Json->GetArrayField(TEXT("layouts"))) {
			bListed |= Name->AsString() == TEXT("AgentLayout");
		}
		TestTrue(TEXT("It's listed"), bListed);
	}

	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);
	TestTrue(TEXT("Loading it works"), Succeeded(CallTool(*Server, TEXT("load_layout"), TEXT(R"({"name":"AgentLayout"})"))));
	TestEqual(TEXT("Both objects come back"), TestWorld.World->GetSubsystem<ULayoutEditorSystem>()->GetPlacedObjectCount(), 2);
	const TSharedPtr<FJsonObject> Waypoint = FindInLayout(*Server, TEXT("Exit"));
	TestTrue(TEXT("The waypoint keeps its name and place"), Waypoint && ReadVector(*Waypoint, TEXT("location")).Equals(FVector(3.0, 0.0, 0.0), 0.01));
	TestTrue(TEXT("An unknown layout fails"), FailedWithError(CallTool(*Server, TEXT("load_layout"), TEXT(R"({"name":"NoSuchLayout"})"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentZoneSettings, "CrowdCrush.LayoutAgent.ZoneSettings", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentZoneSettings::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);

	// A new one's size before any is placed: the types whose size is their scale give it too
	const FToolCall Types = CallTool(*Server, TEXT("list_object_types"));
	if (!TestTrue(TEXT("list_object_types answers"), Succeeded(Types))) return false;
	for (const TCHAR* Scaled : { TEXT("Lane Zone"), TEXT("Lift"), TEXT("Gantry"), TEXT("Density Area") }) {
		const TSharedPtr<FJsonValue>* Type = Types.Json->GetArrayField(TEXT("types")).FindByPredicate(
			[Scaled](const TSharedPtr<FJsonValue>& Value) { return Value->AsObject()->GetStringField(TEXT("name")) == Scaled; });
		const TArray<TSharedPtr<FJsonValue>>* Size = nullptr;
		TestTrue(*FString::Printf(TEXT("%s has a default size"), Scaled), Type && (*Type)->AsObject()->TryGetArrayField(TEXT("default_size"), Size)
			&& Size->Num() == 3 && (*Size)[0]->AsNumber() > 0.0);
	}

	const FToolCall Placed = CallTool(*Server, TEXT("place_objects"), TEXT(R"json({"objects":[
		{"type":"Lane Zone","location":[0,0],"size":[12,4,0.2],"flow":"one_way","flow_mandatory":false,"lanes":2,"max_inside":3,"belt_speed":0.5},
		{"type":"Escalator (2 lanes)","location":[20,0],"runs_down":true},
		{"type":"Lane Zone","location":[0,10]},
		{"type":"Escalator (2 lanes)","location":[30,0],"flow":"two_way"},
		{"type":"Wall","location":[5,5],"lanes":2},
		{"type":"Lane Zone","location":[0,20],"flow":"sideways"}
	]})json"));
	if (!TestTrue(TEXT("Placing succeeds"), Succeeded(Placed))) return false;
	TestEqual(TEXT("Three are placed"), Placed.Json->GetArrayField(TEXT("placed")).Num(), 3);
	TestEqual(TEXT("An escalator's flow, a wall's lanes and an unknown flow are errors"), Placed.Json->GetArrayField(TEXT("errors")).Num(), 3);

	const FString ZoneId = PlacedId(Placed, 0);
	TSharedPtr<FJsonObject> Zone = FindInLayout(*Server, ZoneId);
	if (!TestNotNull(TEXT("The zone is in the layout"), Zone.Get())) return false;
	TestEqual(TEXT("It's a lane zone"), Zone->GetStringField(TEXT("kind")), FString(TEXT("lane_zone")));
	TestTrue(TEXT("Its size"), ReadVector(*Zone, TEXT("size")).Equals(FVector(12.0, 4.0, 0.2), 0.01));
	TestTrue(TEXT("It stands on its location"), ReadVector(*Zone, TEXT("location")).Equals(FVector(0.0, 0.0, 0.0), 0.01));
	TestEqual(TEXT("One-way"), Zone->GetStringField(TEXT("flow")), FString(TEXT("one_way")));
	TestFalse(TEXT("Not mandatory"), Zone->GetBoolField(TEXT("flow_mandatory")));
	TestEqual(TEXT("Two lanes"), Zone->GetIntegerField(TEXT("lanes")), 2);
	TestEqual(TEXT("Three inside at most"), Zone->GetIntegerField(TEXT("max_inside")), 3);
	TestEqual(TEXT("Its belt"), Zone->GetNumberField(TEXT("belt_speed")), 0.5, 0.001);

	const TSharedPtr<FJsonObject> Escalator = FindInLayout(*Server, PlacedId(Placed, 1));
	if (TestNotNull(TEXT("The escalator is in the layout"), Escalator.Get())) {
		TestEqual(TEXT("It's an escalator"), Escalator->GetStringField(TEXT("kind")), FString(TEXT("escalator")));
		TestTrue(TEXT("It runs down"), Escalator->GetBoolField(TEXT("runs_down")));
		TestTrue(TEXT("Its flow is fixed"), Escalator->GetBoolField(TEXT("flow_fixed")));
		TestTrue(TEXT("At its class's own size (8.5 m run, 4.5 m rise)"), ReadVector(*Escalator, TEXT("size")).Equals(FVector(8.5, 2.0, 4.5), 0.01));
	}
	const TSharedPtr<FJsonObject> DefaultZone = FindInLayout(*Server, PlacedId(Placed, 2));
	TestTrue(TEXT("A zone without a size is its class's 10 x 3 m"), DefaultZone && ReadVector(*DefaultZone, TEXT("size")).Equals(FVector(10.0, 3.0, 0.2), 0.01));

	// Changed by update_objects (clamped as the panel does), one undo step
	const FToolCall Updated = CallTool(*Server, TEXT("update_objects"), FString::Printf(
		TEXT(R"({"objects":[{"id":"%s","flow":"alternating","max_hold":30,"max_inside":500},{"id":"%s","runs_down":false}]})"), *ZoneId, *PlacedId(Placed, 1)));
	if (!TestTrue(TEXT("Updating succeeds"), Succeeded(Updated))) return false;
	Zone = FindInLayout(*Server, ZoneId);
	TestEqual(TEXT("Alternating"), Zone->GetStringField(TEXT("flow")), FString(TEXT("alternating")));
	TestEqual(TEXT("Its hold"), Zone->GetNumberField(TEXT("max_hold")), 30.0, 0.01);
	TestEqual(TEXT("Max inside clamped"), Zone->GetIntegerField(TEXT("max_inside")), ACrowdLaneZone::MaxAgentsInsideLimit);
	TestFalse(TEXT("The escalator runs up"), FindInLayout(*Server, PlacedId(Placed, 1))->GetBoolField(TEXT("runs_down")));
	TestFalse(TEXT("Undo works"), CallTool(*Server, TEXT("undo")).bIsError);
	Zone = FindInLayout(*Server, ZoneId);
	TestEqual(TEXT("Undo puts the flow back"), Zone->GetStringField(TEXT("flow")), FString(TEXT("one_way")));
	TestEqual(TEXT("... and max inside"), Zone->GetIntegerField(TEXT("max_inside")), 3);
	TestTrue(TEXT("... and the escalator's way"), FindInLayout(*Server, PlacedId(Placed, 1))->GetBoolField(TEXT("runs_down")));

	// Narrower than its lanes need: kept at its minimum at once (its Tick would do it after the undo step recorded the narrow one)
	const FToolCall Narrowed = CallTool(*Server, TEXT("update_objects"), FString::Printf(TEXT(R"({"objects":[{"id":"%s","size":[8.5,0.2,4.5]}]})"), *PlacedId(Placed, 1)));
	if (TestTrue(TEXT("Narrowing succeeds"), Succeeded(Narrowed))) {
		const TSharedPtr<FJsonObject> Narrow = Narrowed.Json->GetArrayField(TEXT("updated"))[0]->AsObject();
		TestEqual(TEXT("At its minimum width"), ReadVector(*Narrow, TEXT("size")).Y, Narrow->GetNumberField(TEXT("min_width")), 0.01);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentLiftSettings, "CrowdCrush.LayoutAgent.LiftSettings", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentLiftSettings::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);

	const FToolCall Placed = CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":[
		{"type":"Lift","location":[0,0],"size":[3,2.5,7],"stops":3,"stop_spacing":5,"speed":2,"rear_door_stops":[1]}
	]})"));
	if (!TestTrue(TEXT("Placing succeeds"), Succeeded(Placed))) return false;
	const FString LiftId = PlacedId(Placed, 0);
	TSharedPtr<FJsonObject> Lift = FindInLayout(*Server, LiftId);
	if (!TestNotNull(TEXT("The lift is in the layout"), Lift.Get())) return false;
	TestEqual(TEXT("It's a lift"), Lift->GetStringField(TEXT("kind")), FString(TEXT("lift")));
	TestEqual(TEXT("Three floors"), Lift->GetIntegerField(TEXT("stops")), 3);
	TestEqual(TEXT("5 m apart"), Lift->GetNumberField(TEXT("stop_spacing")), 5.0, 0.01);
	TestEqual(TEXT("2 m/s"), Lift->GetNumberField(TEXT("speed")), 2.0, 0.01);
	const TArray<TSharedPtr<FJsonValue>> Rear = Lift->GetArrayField(TEXT("rear_door_stops"));
	TestTrue(TEXT("The second floor's door at the back"), Rear.Num() == 1 && Rear[0]->AsNumber() == 1.0);
	const TArray<TSharedPtr<FJsonValue>>& Lobbies = Lift->GetArrayField(TEXT("lobbies"));
	if (TestEqual(TEXT("A lobby per floor"), Lobbies.Num(), 3)) {
		const auto LobbyAt = [&Lobbies](int32 Stop) {
			const TArray<TSharedPtr<FJsonValue>>& Values = Lobbies[Stop]->AsArray();
			return FVector(Values[0]->AsNumber(), Values[1]->AsNumber(), Values[2]->AsNumber());
		};
		TestTrue(TEXT("... 5 m apart in height"), FMath::IsNearlyEqual(LobbyAt(1).Z - LobbyAt(0).Z, 5.0, 0.01));
		TestTrue(TEXT("... the rear door's on the other side of the cabin"), LobbyAt(0).X * LobbyAt(1).X < 0.0);
	}
	const TSharedPtr<FJsonObject>* Live = nullptr;
	TestTrue(TEXT("Its live state: at the first floor, doors shut, nobody waiting or aboard"), Lift->TryGetObjectField(TEXT("live"), Live)
		&& (*Live)->GetStringField(TEXT("phase")) == TEXT("idle") && (*Live)->GetIntegerField(TEXT("stop")) == 0 && (*Live)->GetIntegerField(TEXT("riders")) == 0
		&& (*Live)->GetArrayField(TEXT("queued")).Num() == 3);
	const FVector Size = ReadVector(*Lift, TEXT("size"));
	TestTrue(TEXT("A 3 x 2.5 m cabin, its height its class's own"), FMath::IsNearlyEqual(Size.X, 3.0, 0.01) && FMath::IsNearlyEqual(Size.Y, 2.5, 0.01)
		&& FMath::IsNearlyEqual(Size.Z, 1.0, 0.01));

	// Clamped as the panel does; a floor number past the last is an error, changing nothing
	TestTrue(TEXT("Updating succeeds"), Succeeded(CallTool(*Server, TEXT("update_objects"), FString::Printf(TEXT(R"({"objects":[{"id":"%s","stops":20,"speed":0.01}]})"), *LiftId))));
	Lift = FindInLayout(*Server, LiftId);
	TestEqual(TEXT("Floors clamped"), Lift->GetIntegerField(TEXT("stops")), ACrowdLift::MaxStops);
	TestEqual(TEXT("Speed clamped"), Lift->GetNumberField(TEXT("speed")), double(ACrowdLift::MinSpeedMetresPerSecond), 0.01);
	TestTrue(TEXT("A floor past the last is an error"), FailedWithError(CallTool(*Server, TEXT("update_objects"),
		FString::Printf(TEXT(R"({"objects":[{"id":"%s","rear_door_stops":[9]}]})"), *LiftId))));
	// Checked against the floors it has after the edit: SetRearDoorStops would drop floor 2 of a 2-floor lift without a word
	TestTrue(TEXT("A floor past the edited count is an error"), FailedWithError(CallTool(*Server, TEXT("update_objects"),
		FString::Printf(TEXT(R"({"objects":[{"id":"%s","stops":2,"rear_door_stops":[2]}]})"), *LiftId))));
	TestEqual(TEXT("... changing nothing"), FindInLayout(*Server, LiftId)->GetIntegerField(TEXT("stops")), ACrowdLift::MaxStops);
	TestTrue(TEXT("A lift has no lanes"), FailedWithError(CallTool(*Server, TEXT("update_objects"), FString::Printf(TEXT(R"({"objects":[{"id":"%s","lanes":2}]})"), *LiftId))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentHeatmapSettings, "CrowdCrush.LayoutAgent.HeatmapSettings", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentHeatmapSettings::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);

	const FToolCall Read = CallTool(*Server, TEXT("heatmap_settings"));
	if (!TestTrue(TEXT("Reading succeeds"), Succeeded(Read))) return false;
	TestEqual(TEXT("Live by default"), Read.Json->GetStringField(TEXT("mode")), FString(TEXT("live")));

	const FToolCall Set = CallTool(*Server, TEXT("heatmap_settings"), TEXT(R"({"mode":"cumulative","cell_size":0.5,
		"levels":[{"name":"Platform","floor_z":0},{"name":"Concourse","floor_z":6}],"tables":{"queuing":{"E":3.0}}})"));
	if (!TestTrue(TEXT("Setting succeeds"), Succeeded(Set))) return false;
	TestEqual(TEXT("Cumulative"), Set.Json->GetStringField(TEXT("mode")), FString(TEXT("cumulative")));
	TestEqual(TEXT("Half-metre cells"), Set.Json->GetNumberField(TEXT("cell_size")), 0.5, 0.001);
	const TArray<TSharedPtr<FJsonValue>> Levels = Set.Json->GetArrayField(TEXT("levels"));
	TestTrue(TEXT("Two levels, the concourse at 6 m"), Levels.Num() == 2 && FMath::IsNearlyEqual(Levels[1]->AsObject()->GetNumberField(TEXT("floor_z")), 6.0, 0.01));
	TestFalse(TEXT("Set by hand: not found in the navmesh"), Set.Json->GetBoolField(TEXT("auto_levels")));
	TestEqual(TEXT("The queuing table's E"), Set.Json->GetObjectField(TEXT("tables"))->GetObjectField(TEXT("queuing"))->GetNumberField(TEXT("E")), 3.0, 0.01);

	const FToolCall Clamped = CallTool(*Server, TEXT("heatmap_settings"), TEXT(R"({"cell_size":100})"));
	TestTrue(TEXT("A cell size is clamped"), Succeeded(Clamped) && FMath::IsNearlyEqual(Clamped.Json->GetNumberField(TEXT("cell_size")),
		double(FDensityHeatmapSettings::MaxCellSize) / 100.0, 0.001));
	TestTrue(TEXT("An unknown mode is an error"), FailedWithError(CallTool(*Server, TEXT("heatmap_settings"), TEXT(R"({"mode":"sometimes"})"))));
	TestTrue(TEXT("... changing nothing"), Succeeded(CallTool(*Server, TEXT("heatmap_settings")))
		&& CallTool(*Server, TEXT("heatmap_settings")).Json->GetStringField(TEXT("mode")) == TEXT("cumulative"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentNavmeshSettings, "CrowdCrush.LayoutAgent.NavmeshSettings", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentNavmeshSettings::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);

	const FToolCall Set = CallTool(*Server, TEXT("navmesh_settings"), TEXT(R"({"max_slope":30,"default_tolerance":0.8,"category_tolerances":{"Wall":1.2,"Pillar":9}})"));
	if (!TestTrue(TEXT("Setting succeeds"), Succeeded(Set))) return false;
	TestEqual(TEXT("Max slope"), Set.Json->GetNumberField(TEXT("max_slope")), 30.0, 0.1);
	TestEqual(TEXT("Default tolerance"), Set.Json->GetNumberField(TEXT("default_tolerance")), 0.8, 0.001);
	const TSharedPtr<FJsonObject> Categories = Set.Json->GetObjectField(TEXT("category_tolerances"));
	TestEqual(TEXT("The walls' tolerance"), Categories->GetNumberField(TEXT("Wall")), 1.2, 0.001);
	TestEqual(TEXT("A tolerance is clamped to 5 m"), Categories->GetNumberField(TEXT("Pillar")), 5.0, 0.001);

	const FToolCall Cleared = CallTool(*Server, TEXT("navmesh_settings"), TEXT(R"({"clear_category_tolerances":true})"));
	TestTrue(TEXT("Clearing drops the categories' own"), Succeeded(Cleared) && Cleared.Json->GetObjectField(TEXT("category_tolerances"))->Values.IsEmpty());
	TestTrue(TEXT("A slope that isn't a number is an error"), FailedWithError(CallTool(*Server, TEXT("navmesh_settings"), TEXT(R"({"max_slope":"steep"})"))));
	return true;
}

// get_agents and explain_route: their answers and refusals (what they find on a real navmesh is CrowdCrush.Disabled.ExplainPath's)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentDebugTools, "CrowdCrush.LayoutAgent.DebugTools", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentDebugTools::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode);
	});
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);
	CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":[{"type":"Spawner","location":[0,0],"name":"Entrance"},{"type":"Waypoint","location":[8,0],"name":"Exit"}]})"));

	const FToolCall Agents = CallTool(*Server, TEXT("get_agents"));
	if (!TestTrue(TEXT("get_agents answers"), Succeeded(Agents))) return false;
	TestEqual(TEXT("No agents yet"), Agents.Json->GetIntegerField(TEXT("total")), 0);
	TestTrue(TEXT("... with the counts and an empty list"), Agents.Json->HasField(TEXT("by_state")) && Agents.Json->HasField(TEXT("failing_by_reason"))
		&& Agents.Json->GetArrayField(TEXT("agents")).IsEmpty());
	TestTrue(TEXT("Filtering by a spawner that exists works"), Succeeded(CallTool(*Server, TEXT("get_agents"), TEXT(R"({"spawner":"Entrance","box_min":[-5,-5],"box_max":[5,5]})"))));
	TestTrue(TEXT("An unknown spawner is refused"), FailedWithError(CallTool(*Server, TEXT("get_agents"), TEXT(R"({"spawner":"Nowhere"})"))));
	TestTrue(TEXT("Half a box is refused"), FailedWithError(CallTool(*Server, TEXT("get_agents"), TEXT(R"({"box_min":[0,0]})"))));

	TestTrue(TEXT("explain_route needs a start"), FailedWithError(CallTool(*Server, TEXT("explain_route"), TEXT(R"({"to":"Exit"})"))));
	TestTrue(TEXT("... an object that exists"), FailedWithError(CallTool(*Server, TEXT("explain_route"), TEXT(R"({"from":"Nowhere","to":"Exit"})"))));
	TestTrue(TEXT("... and a personality that exists"), FailedWithError(CallTool(*Server, TEXT("explain_route"), TEXT(R"({"from":"Entrance","to":"Exit","personality":"Nobody"})"))));
	TestTrue(TEXT("Keeping only disabled agents of a spawner with none is refused"),
		FailedWithError(CallTool(*Server, TEXT("explain_route"), TEXT(R"({"from":"Entrance","to":"Exit","spawner":"Entrance","disabled":true})"))));

	// No floor, so no route: one agent (the spawner has no personality), not reached, with what stands in the way
	const FToolCall Route = CallTool(*Server, TEXT("explain_route"), TEXT(R"({"from":"Entrance","to":[8,0,0],"spawner":"Entrance"})"));
	if (!TestTrue(TEXT("explain_route answers"), Succeeded(Route))) return false;
	TestEqual(TEXT("From the spawner, by its name"), Route.Json->GetStringField(TEXT("from")), FString(TEXT("Entrance")));
	TestTrue(TEXT("A point needs its height"), FailedWithError(CallTool(*Server, TEXT("explain_route"), TEXT(R"({"from":[0,0],"to":"Exit"})"))));
	const TArray<TSharedPtr<FJsonValue>>& Routes = Route.Json->GetArrayField(TEXT("routes"));
	if (!TestEqual(TEXT("One kind of agent walks it"), Routes.Num(), 1)) return false;
	const TSharedPtr<FJsonObject> Only = Routes[0]->AsObject();
	TestEqual(TEXT("... one with no personality"), Only->GetStringField(TEXT("agent")), FString(TEXT("(no personality)")));
	TestFalse(TEXT("... which doesn't get there with no floor"), Only->GetBoolField(TEXT("reached")));
	TestFalse(TEXT("... and is told why"), Only->GetStringField(TEXT("failure")).IsEmpty() || Only->GetStringField(TEXT("problem")).IsEmpty());

	// get_log: kept from the first call on (no server running here), filtered by verbosity, category and text
	TestTrue(TEXT("get_log answers"), Succeeded(CallTool(*Server, TEXT("get_log"))));
	// Its own marker: the log is kept for the whole process, so a run before this one left its lines in it
	const FString Marker = FString::Printf(TEXT("get_log test marker %s"), *FGuid::NewGuid().ToString());
	UE_LOG(LogTemp, Display, TEXT("%s"), *Marker);
	UE_LOG(LogTemp, Log, TEXT("%s, quieter"), *Marker);
	const FToolCall Log = CallTool(*Server, TEXT("get_log"), FString::Printf(TEXT(R"({"min_verbosity":"display","categories":["LogTemp"],"contains":"%s"})"), *Marker));
	if (!TestTrue(TEXT("get_log answers with filters"), Succeeded(Log))) return false;
	const TArray<TSharedPtr<FJsonValue>>& Lines = Log.Json->GetArrayField(TEXT("lines"));
	TestTrue(TEXT("... the display line only, not the quieter one"), Lines.Num() == 1 && Lines[0]->AsObject()->GetStringField(TEXT("verbosity")) == TEXT("display")
		&& Lines[0]->AsObject()->GetStringField(TEXT("category")) == TEXT("LogTemp"));
	TestTrue(TEXT("An unknown verbosity is refused"), FailedWithError(CallTool(*Server, TEXT("get_log"), TEXT(R"({"min_verbosity":"loud"})"))));
	return true;
}

// What capture_view draws over its picture, on a plain pixel buffer (the capture itself needs a renderer): a navmesh polygon tints the pixels
// under it the right way up (top = +X, left = -Y), once however many overlap, by the highest one; a lift lobby is a white dot; agents are
// dots, the later over the earlier; the heatmap is what showing it changes in a lit picture, laid over the flat one
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentCaptureOverlay, "CrowdCrush.LayoutAgent.CaptureOverlay", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentCaptureOverlay::RunTest(const FString& Parameters) {
	// 10 x 10 m, 100 x 100 pixels: 10 cm a pixel. X from 0 (bottom) to 1000 (top), Y from 0 (left) to 1000 (right)
	const CaptureOverlay::FPictureFrame Frame{ FVector2D(0.0, 0.0), FVector2D(1000.0, 1000.0), 100, 100 };
	const FColor Grey(100, 100, 100);
	const auto Pixel = [&Frame](const TArray<FColor>& Pixels, int32 U, int32 V) { return Pixels[V * Frame.Width + U]; };
	const auto Square = [](double MinX, double MinY, double MaxX, double MaxY, double Z, bool bDefaultArea) {
		CaptureOverlay::FNavPolygon Polygon;
		Polygon.Verts = { FVector(MinX, MinY, Z), FVector(MaxX, MinY, Z), FVector(MaxX, MaxY, Z), FVector(MinX, MaxY, Z) };
		Polygon.Z = Z;
		Polygon.bDefaultArea = bDefaultArea;
		return Polygon;
	};

	// A walkable square in the picture's top-left quarter (high X, low Y)
	TArray<FColor> Pixels;
	Pixels.Init(Grey, Frame.Width * Frame.Height);
	CaptureOverlay::DrawNavmesh(Pixels, Frame, { Square(500.0, 0.0, 1000.0, 500.0, 0.0, true) }, {});
	TestTrue(TEXT("The square's corner of the picture is tinted"), Pixel(Pixels, 10, 10) != Grey);
	TestEqual(TEXT("... and the opposite corner isn't"), Pixel(Pixels, 90, 90), Grey);
	TestEqual(TEXT("... nor the bottom left (low X)"), Pixel(Pixels, 10, 90), Grey);
	const FColor Walkable = Pixel(Pixels, 10, 10);
	TestTrue(TEXT("... towards cyan"), Walkable.B > Grey.B && Walkable.R < Grey.R);

	// Two floors over the same spot: tinted once (as one floor alone), by the higher one's area
	TArray<FColor> Stacked;
	Stacked.Init(Grey, Frame.Width * Frame.Height);
	CaptureOverlay::DrawNavmesh(Stacked, Frame, { Square(500.0, 0.0, 1000.0, 500.0, 600.0, false), Square(500.0, 0.0, 1000.0, 500.0, 0.0, true) }, {});
	TArray<FColor> UpperOnly;
	UpperOnly.Init(Grey, Frame.Width * Frame.Height);
	CaptureOverlay::DrawNavmesh(UpperOnly, Frame, { Square(500.0, 0.0, 1000.0, 500.0, 600.0, false) }, {});
	TestEqual(TEXT("Overlapping floors: tinted once, by the upper one"), Pixel(Stacked, 10, 10), Pixel(UpperOnly, 10, 10));

	// A lobby in the middle
	TArray<FColor> WithLobby;
	WithLobby.Init(Grey, Frame.Width * Frame.Height);
	CaptureOverlay::DrawNavmesh(WithLobby, Frame, {}, { FVector(500.0, 500.0, 0.0) });
	TestEqual(TEXT("A lift lobby is a white dot"), Pixel(WithLobby, 50, 50), CaptureOverlay::LobbyColor);
	TestEqual(TEXT("... a small one"), Pixel(WithLobby, 60, 50), Grey);

	// Agents as dots in their colours, the later over the earlier
	TArray<FColor> WithAgents;
	WithAgents.Init(Grey, Frame.Width * Frame.Height);
	CaptureOverlay::DrawDots(WithAgents, Frame, { { FVector(250.0, 750.0, 0.0), FColor::Red }, { FVector(250.0, 750.0, 0.0), FColor::Yellow } }, 2);
	TestEqual(TEXT("An agent's dot at the bottom right (low X, high Y), the later one on top"), Pixel(WithAgents, 75, 75), FColor::Yellow);
	TestEqual(TEXT("... of radius two pixels"), Pixel(WithAgents, 78, 75), Grey);

	// The heatmap: what showing it changes in the lit picture, laid over the flat one. A bright floorplan picture that is there either way stays out
	TArray<FColor> Flat;
	Flat.Init(Grey, 4);
	const TArray<FColor> WithHeatmap = { FColor(5, 5, 5), FColor(0, 200, 0), FColor(250, 250, 250), FColor(250, 0, 200) };
	const TArray<FColor> WithoutHeatmap = { FColor(5, 5, 5), FColor(5, 5, 5), FColor(250, 250, 250), FColor(240, 240, 240) };
	CaptureOverlay::LayChangedOver(Flat, WithHeatmap, WithoutHeatmap, 24);
	TestTrue(TEXT("Only what the heatmap changes covers the flat picture"), Flat[0] == Grey && Flat[1] == FColor(0, 200, 0) && Flat[2] == Grey && Flat[3] == FColor(250, 0, 200));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentFitFloor, "CrowdCrush.LayoutAgent.FitFloor", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentFitFloor::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Cube mesh"), Cube)) return false;
	// The level's own 300 x 300 m floor, 20 cm thick, its top at the ground (as a new station's level has)
	CrowdCrushTests::FTestWorld TestWorld([Cube](UWorld& World) {
		AStaticMeshActor* Floor = World.SpawnActor<AStaticMeshActor>(FVector(0.0, 0.0, -10.0), FRotator::ZeroRotator);
		Floor->SetMobility(EComponentMobility::Movable);
		Floor->GetStaticMeshComponent()->SetStaticMesh(Cube);
		Floor->SetActorScale3D(FVector(300.0, 300.0, 0.2));
	});
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	TestTrue(TEXT("Nothing placed: nothing to fit to"), FailedWithError(CallTool(*Server, TEXT("fit_floor"))));

	CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":[{"type":"Wall","location":[10,0]},{"type":"Waypoint","location":[-20,5]}]})"));
	const FBox Placed = Layout->GetLayoutBounds();
	const FToolCall Fitted = CallTool(*Server, TEXT("fit_floor"), TEXT(R"({"margin":2})"));
	if (!TestTrue(TEXT("Fitting succeeds"), Succeeded(Fitted))) return false;
	const FVector Expected((Placed.Max.X - Placed.Min.X) / 100.0 + 4.0, (Placed.Max.Y - Placed.Min.Y) / 100.0 + 4.0, 0.2);
	TestTrue(TEXT("The footprint plus 2 m a side, as thick as before"), ReadVector(*Fitted.Json, TEXT("new_size")).Equals(Expected, 0.01));
	TestTrue(TEXT("It was 300 m"), ReadVector(*Fitted.Json, TEXT("old_size")).Equals(FVector(300.0, 300.0, 0.2), 0.01));
	const FVector Location = ReadVector(*Fitted.Json, TEXT("location"));
	TestTrue(TEXT("Centred on the objects, its top still at the ground"), FMath::IsNearlyEqual(Location.X, Placed.GetCenter().X / 100.0, 0.01)
		&& FMath::IsNearlyEqual(Location.Y, Placed.GetCenter().Y / 100.0, 0.01) && FMath::IsNearlyEqual(Location.Z, -0.2, 0.01));

	TestFalse(TEXT("Undo works"), CallTool(*Server, TEXT("undo")).bIsError);
	const TSharedPtr<FJsonObject> Floor = FindInLayout(*Server, Fitted.Json->GetStringField(TEXT("id")));
	TestTrue(TEXT("Undo gives it its 300 m back"), Floor && ReadVector(*Floor, TEXT("size")).Equals(FVector(300.0, 300.0, 0.2), 0.01));

	// A placed floor is in the footprint it would be fitted to (it would grow on every call): refused
	const FToolCall PlacedFloor = CallTool(*Server, TEXT("place_objects"), TEXT(R"({"objects":[{"type":"Floor","location":[0,0,3]}]})"));
	TestTrue(TEXT("A placed floor's id is refused"), FailedWithError(CallTool(*Server, TEXT("fit_floor"), FString::Printf(TEXT(R"({"id":"%s"})"), *PlacedId(PlacedFloor, 0)))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentFloorplan, "CrowdCrush.LayoutAgent.Floorplan", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentFloorplan::RunTest(const FString& Parameters) {
	using namespace LayoutAgentTests;
	CrowdCrushTests::FTestWorld TestWorld;
	TUniquePtr<FMcpServer> Server = MakeServer(TestWorld.World);

	TestTrue(TEXT("A missing file is an error"), FailedWithError(CallTool(*Server, TEXT("import_floorplan"), TEXT(R"({"action":"open","path":"NoSuchPlan.dxf"})"))));
	// Relative to the team's Floorplans folder; a drawing is set up by itself
	const FToolCall Opened = CallTool(*Server, TEXT("import_floorplan"), TEXT(R"({"action":"open","path":"PunggolCoast.dxf"})"));
	if (!TestTrue(FString::Printf(TEXT("Opens PunggolCoast.dxf (%s)"), *Opened.Text), Succeeded(Opened))) return false;
	TestTrue(TEXT("A drawing"), Opened.Json->GetBoolField(TEXT("is_drawing")));
	TestEqual(TEXT("Its two plans and a section"), Opened.Json->GetArrayField(TEXT("areas")).Num(), 3);
	TestTrue(TEXT("What it found"), !Opened.Json->GetArrayField(TEXT("findings")).IsEmpty());
	TestTrue(TEXT("What it will make"), Opened.Json->GetObjectField(TEXT("preview"))->GetBoolField(TEXT("ok")));

	const FToolCall Generated = CallTool(*Server, TEXT("import_floorplan"), TEXT(R"({"action":"generate"})"));
	if (!TestTrue(FString::Printf(TEXT("Generates (%s)"), *Generated.Text), Succeeded(Generated))) return false;
	const int32 Made = Generated.Json->GetIntegerField(TEXT("generated_count"));
	TestTrue(TEXT("Walls and objects were made"), Made > 0);
	TestEqual(TEXT("They're in the layout"), TestWorld.World->GetSubsystem<ULayoutEditorSystem>()->GetPlacedObjectCount(), Made);
	TestTrue(TEXT("Its spawners have no steps yet"), !Generated.Json->GetArrayField(TEXT("spawners_without_steps")).IsEmpty());

	TestFalse(TEXT("Undo works"), CallTool(*Server, TEXT("undo")).bIsError);
	TestEqual(TEXT("One undo step takes them all away"), TestWorld.World->GetSubsystem<ULayoutEditorSystem>()->GetPlacedObjectCount(), 0);
	TestTrue(TEXT("An unknown action is an error"), FailedWithError(CallTool(*Server, TEXT("import_floorplan"), TEXT(R"({"action":"print"})"))));
	return true;
}

// ---- Smart pathing: what a stretch costs an agent, and the path that costs it least (CrowdRouteChoice, FCrowdAgentCostFilter) ----

namespace CrowdCrushTests {
	// An escalator going up 4 m over 10 m at 0.5 m/s, with WalkLoad / StandLoad agents heading into each of its walking /
	// standing lanes (per lane; a lane of 10 m holds 12)
	CrowdRouteChoice::FStep EscalatorStep(float WalkLoad, float StandLoad) {
		return { .LengthCm = 1000.f, .ClimbCm = 400.f, .BeltCmPerSecond = 50.f, .WalkLoadPerLane = WalkLoad, .StandLoadPerLane = StandLoad, .LaneStretchCm = 1000.f };
	}

	// The stairs beside it: 8 m along, the same 4 m up, open floor (no belt, no lane to fill)
	CrowdRouteChoice::FStep StairsStep() {
		return { .LengthCm = 800.f, .ClimbCm = 400.f };
	}

	// What passing Step costs in all, in weighted seconds (CrowdRouteChoice::PassCost: the steps, and the wait at its way in times
	// the weight of waiting): the belt crossed as the agent would (WalksBelt)
	double PassCost(const CrowdRouteChoice::FStep& Step, const FCrowdRoutePreference& Preference, const FCrowdRouteChoiceTuning& Tuning, float GateWait = 0.f) {
		const bool bWalks = Step.BeltCmPerSecond <= 0.f || CrowdRouteChoice::WalksBelt(Step, true, GateWait, Preference, Tuning);
		return CrowdRouteChoice::PassCost(Step, bWalks, GateWait, Preference, Tuning).Total(Preference);
	}

	FCrowdPersonality MakePersonality(float Pace, float Patience, float Nervousness = 0.5f, float Curiosity = 0.5f) {
		FCrowdPersonality Personality;
		Personality.Pace = Pace;
		Personality.Patience = Patience;
		Personality.Nervousness = Nervousness;
		Personality.Curiosity = Curiosity;
		return Personality;
	}

	FCrowdRoutePreference MakePreference(const FCrowdPersonality& Personality, float WalkSpeed, const FCrowdRouteChoiceTuning& Tuning, int32 Seed = 1) {
		return FCrowdRoutePreference::FromPersonality(Personality, WalkSpeed, Seed, true, Tuning);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesCostModel, "CrowdCrush.Routes.CostModel", CC_TEST_FLAGS)
bool FCrowdCrushRoutesCostModel::RunTest(const FString& Parameters) {
	const FCrowdRouteChoiceTuning Tuning;

	// A lane holds its length / headway agents; each one over queues at its mouth, one passing every headway / speed seconds
	TestEqual(TEXT("Agents that fit don't wait"), CrowdRouteChoice::LaneWaitSeconds(5., 1000., 200., 80.), 0.);
	TestNearlyEqual(TEXT("Each one over adds a headway's time"), CrowdRouteChoice::LaneWaitSeconds(20., 1000., 200., 80.), 3., 0.001);
	TestEqual(TEXT("Nothing moving: no wait to count"), CrowdRouteChoice::LaneWaitSeconds(20., 1000., 0., 80.), 0.);

	// Climbing under its own power: stairs the whole effort, a belt that carries it takes its steps, standing none, going down less
	TestNearlyEqual(TEXT("Stairs: 4 m up"), CrowdRouteChoice::ClimbEffortSeconds(400., 1., Tuning), 4. * Tuning.ClimbEffortSecondsPerMetre, 0.001);
	TestNearlyEqual(TEXT("A belt takes a quarter of the steps"), CrowdRouteChoice::ClimbEffortSeconds(400., 0.75, Tuning), 3. * Tuning.ClimbEffortSecondsPerMetre, 0.001);
	TestEqual(TEXT("Standing: none"), CrowdRouteChoice::ClimbEffortSeconds(400., 0., Tuning), 0.);
	TestNearlyEqual(TEXT("Down: a share"), CrowdRouteChoice::ClimbEffortSeconds(-400., 1., Tuning), 4. * Tuning.ClimbEffortSecondsPerMetre * Tuning.DescentEffortShare, 0.001);

	// The cases below follow from the default tuning (a commuter's walk up the escalator is about 21 s against the stairs' 26, a
	// jam adds 9): they check the intent (who walks, who stands, who takes the stairs), and a change to the defaults that flips one
	// is a change of behaviour to look at, not necessarily a bug.
	// A commuter (brisk, impatient) walks up the escalator: the time saved is worth the effort, and the stairs cost more than that
	const FCrowdRoutePreference Commuter = CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.95f, 0.2f), 150.f, Tuning);
	const CrowdRouteChoice::FStep Escalator = CrowdCrushTests::EscalatorStep(0.f, 0.f);
	TestTrue(TEXT("A commuter walks on the belt"), CrowdRouteChoice::WalksBelt(Escalator, true, 0., Commuter, Tuning));
	const double CommuterEscalator = CrowdCrushTests::PassCost(Escalator, Commuter, Tuning);
	const double CommuterStairs = CrowdCrushTests::PassCost(CrowdCrushTests::StairsStep(), Commuter, Tuning);
	TestTrue(TEXT("...and prefers the escalator to the stairs"), CommuterEscalator < CommuterStairs);
	const CrowdRouteChoice::FStepCost Walked = CrowdRouteChoice::StepCost(Escalator, true, Commuter, Tuning);
	const CrowdRouteChoice::FStepCost Stairs = CrowdRouteChoice::StepCost(CrowdCrushTests::StairsStep(), true, Commuter, Tuning);
	TestTrue(TEXT("Walking it takes less time than the stairs"), Walked.Time < Stairs.Time);
	TestTrue(TEXT("...and less effort"), Walked.Effort < Stairs.Effort);

	// The same commuter with the escalator's lanes jammed (more than they hold, standing ones too): the queue costs more than the climb
	const CrowdRouteChoice::FStep Jammed = CrowdCrushTests::EscalatorStep(20.f, 20.f);
	TestTrue(TEXT("A jammed escalator has a wait"), CrowdRouteChoice::EntryWaitSeconds(20., 1000., 200., 0., Tuning) > 0.);
	TestTrue(TEXT("A commuter takes the stairs instead"), CrowdCrushTests::PassCost(Jammed, Commuter, Tuning) > CommuterStairs);

	// An elderly agent (slow, patient) stands on it, and queues for it rather than climb the stairs, even jammed
	const FCrowdRoutePreference Elderly = CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.3f, 0.8f), 80.f, Tuning);
	TestFalse(TEXT("The elderly stand on the belt"), CrowdRouteChoice::WalksBelt(Escalator, true, 0., Elderly, Tuning));
	const double ElderlyStairs = CrowdCrushTests::PassCost(CrowdCrushTests::StairsStep(), Elderly, Tuning);
	TestTrue(TEXT("...and prefer it to the stairs"), CrowdCrushTests::PassCost(Escalator, Elderly, Tuning) < ElderlyStairs);
	TestTrue(TEXT("Even jammed, the patient queue rather than climb"), CrowdCrushTests::PassCost(Jammed, Elderly, Tuning) < ElderlyStairs);

	// One that doesn't walk on belts (belt etiquette, from Pace and Patience), or a belt with no lanes to walk on (a one-lane
	// escalator), stands, as it will; a jammed walking lane sends a walker to stand
	FCrowdRoutePreference NoWalking = Commuter;
	NoWalking.bMayWalkOnBelts = false;
	TestFalse(TEXT("A commuter who doesn't walk on belts stands on it"), CrowdRouteChoice::WalksBelt(Escalator, true, 0., NoWalking, Tuning));
	TestFalse(TEXT("A belt without walking lanes: standing"), CrowdRouteChoice::WalksBelt(Escalator, false, 0., Commuter, Tuning));
	TestFalse(TEXT("Walking lanes jammed, standing ones free: it stands"), CrowdRouteChoice::WalksBelt(CrowdCrushTests::EscalatorStep(20.f, 0.f), true, 0., Commuter, Tuning));
	TestFalse(TEXT("No belt: nothing to walk"), CrowdRouteChoice::WalksBelt(CrowdCrushTests::StairsStep(), true, 0., Commuter, Tuning));

	// Walking against a belt: slowed by it, never below MinNetSpeedShare of its pace, and more steps for each metre gained
	CrowdRouteChoice::FStep Against{ .LengthCm = 1000.f, .ClimbCm = 400.f, .BeltCmPerSecond = -100.f };
	const CrowdRouteChoice::FStepCost AgainstCost = CrowdRouteChoice::StepCost(Against, true, Commuter, Tuning);
	TestNearlyEqual(TEXT("Against a belt: its pace less the belt's"), AgainstCost.Time, 1000.f / 50.f, 0.001f);
	TestNearlyEqual(TEXT("...with 3 times the steps for a metre"), AgainstCost.Effort, 4.f * Tuning.ClimbEffortSecondsPerMetre * 3.f, 0.001f);
	Against.BeltCmPerSecond = -140.f;
	TestNearlyEqual(TEXT("A belt faster than it walks: the least it is costed as getting along"),
		CrowdRouteChoice::StepCost(Against, true, Commuter, Tuning).Time, 1000.f / (150.f * Tuning.MinNetSpeedShare), 0.001f);

	// A step can't be negative: it doesn't make a route free
	TestTrue(TEXT("A negative length costs nothing, not less than nothing"), CrowdRouteChoice::StepCost({ .LengthCm = -500.f }, true, Commuter, Tuning).Total >= 0.f);

	// A gate's wait is the wait (once: its lane's wait isn't added on top), and dearer to the hurried
	TestNearlyEqual(TEXT("The gate's own wait"), CrowdRouteChoice::EntryWaitSeconds(1., 200., 150., 12., Tuning), 12., 0.001);
	TestNearlyEqual(TEXT("... or the lane's, if larger: not both"), CrowdRouteChoice::EntryWaitSeconds(20., 200., 150., 1., Tuning),
		CrowdRouteChoice::LaneWaitSeconds(20., 200., 150., Tuning.HeadwayCm), 0.001);
	const FCrowdRoutePreference Patient = CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.2f, 0.9f), 150.f, Tuning);
	TestTrue(TEXT("The same queue costs the impatient more"), Commuter.WaitWeight > Patient.WaitWeight);

	// Open floor: the walk and the climb of a ramp that's plain navmesh, in cost units of the pace
	const CrowdRouteChoice::FStepCost Ramp = CrowdRouteChoice::StepCost({ .LengthCm = 1500.f, .ClimbCm = 300.f }, true, FCrowdRoutePreference::Default(), Tuning);
	TestNearlyEqual(TEXT("The walk's time"), Ramp.Time, 10.f, 0.001f);
	TestNearlyEqual(TEXT("...and its climb"), Ramp.Effort, 3.f * Tuning.ClimbEffortSecondsPerMetre, 0.001f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesPersonality, "CrowdCrush.Routes.Personality", CC_TEST_FLAGS)
bool FCrowdCrushRoutesPersonality::RunTest(const FString& Parameters) {
	const FCrowdRouteChoiceTuning Tuning;
	// What the personality sets: hurried agents value time and queues and not effort, the nervous crowds, the curious misjudge
	const FCrowdRoutePreference Hurried = CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(1.f, 0.f), 150.f, Tuning);
	const FCrowdRoutePreference Relaxed = CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.f, 1.f), 150.f, Tuning);
	TestTrue(TEXT("Hurried: time dearer"), Hurried.TimeWeight > Relaxed.TimeWeight);
	TestTrue(TEXT("Hurried: waiting dearer"), Hurried.WaitWeight > Relaxed.WaitWeight);
	TestTrue(TEXT("Hurried: effort cheaper"), Hurried.EffortWeight < Relaxed.EffortWeight);
	TestTrue(TEXT("Nervous: crowds dearer"), CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.5f, 0.5f, 1.f), 150.f, Tuning).CrowdWeight
		> CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.5f, 0.5f, 0.f), 150.f, Tuning).CrowdWeight);
	TestTrue(TEXT("Curious: misjudges more"), CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.5f, 0.5f, 0.5f, 1.f), 150.f, Tuning).PerceptionNoise
		> CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.5f, 0.5f, 0.5f, 0.f), 150.f, Tuning).PerceptionNoise);
	const FCrowdRoutePreference Default = FCrowdRoutePreference::Default();
	TestTrue(TEXT("Default: every weight 1, no misjudging"), Default.TimeWeight == 1.f && Default.WaitWeight == 1.f
		&& Default.EffortWeight == 1.f && Default.CrowdWeight == 1.f && Default.PerceptionNoise == 0.f);

	// Weights never go negative, whatever the ranges are set to (a queue must not become a reward)
	FCrowdRouteChoiceTuning Wrong;
	Wrong.WaitWeightByHurry = FFloatInterval(-2.f, -1.f);
	Wrong.EffortWeightByHurry = FFloatInterval(-3.f, 0.5f);
	const FCrowdRoutePreference Clamped = CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.5f, 0.5f), 150.f, Wrong);
	TestTrue(TEXT("Negative ranges give weights of 0 at the least"), Clamped.WaitWeight == 0.f && Clamped.EffortWeight >= 0.f);

	// Misjudging a zone: a factor within 1 +- the share, the same for the same agent and zone, different for others
	TestEqual(TEXT("No share: exact"), CrowdRouteChoice::NoiseFactor(5, 3, 0.), 1.);
	double Sum = 0., Lowest = 2., Highest = 0.;
	for (int32 Zone{}; Zone < 400; ++Zone) {
		const double Factor = CrowdRouteChoice::NoiseFactor(7, Zone, 0.3);
		Sum += Factor;
		Lowest = FMath::Min(Lowest, Factor);
		Highest = FMath::Max(Highest, Factor);
	}
	TestTrue(TEXT("Within the share"), Lowest >= 0.7 && Highest <= 1.3);
	TestTrue(TEXT("...spread over it, about 1 on average"), Lowest < 0.8 && Highest > 1.2 && FMath::Abs(Sum / 400. - 1.) < 0.05);
	TestEqual(TEXT("The same agent and zone: the same factor"), CrowdRouteChoice::NoiseFactor(7, 11, 0.3), CrowdRouteChoice::NoiseFactor(7, 11, 0.3));
	TestTrue(TEXT("Another agent: another factor"), CrowdRouteChoice::NoiseFactor(7, 11, 0.3) != CrowdRouteChoice::NoiseFactor(8, 11, 0.3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesDensity, "CrowdCrush.Routes.Density", CC_TEST_FLAGS)
bool FCrowdCrushRoutesDensity::RunTest(const FString& Parameters) {
	// The field: each agent spread over the four cells round it, in people per m² (cells 2 m wide: 4 m²)
	TArray<FVector> Crowd;
	// At a cell corner (1000 / 200 - 0.5 = 4.5): a quarter of each of 100 agents in each of four cells
	for (int32 i{}; i < 100; ++i) Crowd.Add(FVector(1000., 1000., 0.));
	const TSharedRef<FCrowdDensityField> Field = FCrowdDensityField::Build(Crowd, 200.f, 300.f);
	TestEqual(TEXT("Four cells hold the crowd"), Field->People.Num(), 4);
	TestNearlyEqual(TEXT("25 people in a 4 m2 cell: 6.25 per m2"), Field->DensityAt(FVector(999., 999., 0.)), 6.25f, 0.001f);
	TestNearlyEqual(TEXT("... and in the one diagonally across"), Field->DensityAt(FVector(1001., 1001., 0.)), 6.25f, 0.001f);
	float Total = 0.f;
	for (const TPair<FIntVector, float>& Cell : Field->People) Total += Cell.Value * 4.f;
	TestNearlyEqual(TEXT("Nobody is lost or counted twice in the spreading"), Total, 100.f, 0.01f);
	TestEqual(TEXT("Nobody a cell away"), Field->DensityAt(FVector(3000., 1000., 0.)), 0.f);
	TestEqual(TEXT("Nobody on the floor above"), Field->DensityAt(FVector(999., 999., 400.)), 0.f);
	// One agent at a cell's middle (900 / 200 - 0.5 = 4: all in that cell): a quarter of a person per m2
	TestNearlyEqual(TEXT("One agent: 0.25 per m2"), FCrowdDensityField::Build({ FVector(900., 900., 0.) }, 200.f, 300.f)->DensityAt(FVector(900., 900., 0.)), 0.25f, 0.001f);
	TestTrue(TEXT("Nobody: an empty field that says 0 everywhere"), FCrowdDensityField::Build({}, 200.f, 300.f)->IsEmpty()
		&& FCrowdDensityField::Build({}, 200.f, 300.f)->DensityAt(FVector::ZeroVector) == 0.f);

	// What a crowd costs: it slows an agent that walks, from nothing (the pace) down to MinDensitySpeedShare at the jam density
	const FCrowdRouteChoiceTuning Tuning;
	TestEqual(TEXT("Nobody: all of its pace"), CrowdRouteChoice::DensitySpeedShare(0., Tuning), 1.);
	TestNearlyEqual(TEXT("A jam: the least"), CrowdRouteChoice::DensitySpeedShare(Tuning.JamDensityPerM2, Tuning), double(Tuning.MinDensitySpeedShare), 0.001);
	TestNearlyEqual(TEXT("More than a jam: the same"), CrowdRouteChoice::DensitySpeedShare(3. * Tuning.JamDensityPerM2, Tuning), double(Tuning.MinDensitySpeedShare), 0.001);
	TestTrue(TEXT("Half a jam: between"), CrowdRouteChoice::DensitySpeedShare(0.5 * Tuning.JamDensityPerM2, Tuning) > Tuning.MinDensitySpeedShare
		&& CrowdRouteChoice::DensitySpeedShare(0.5 * Tuning.JamDensityPerM2, Tuning) < 1.);
	const FCrowdRoutePreference Calm = CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.5f, 0.5f, 0.f), 150.f, Tuning);
	const FCrowdRoutePreference Nervous = CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.5f, 0.5f, 1.f), 150.f, Tuning);
	const CrowdRouteChoice::FStep Empty{ .LengthCm = 1000.f };
	const CrowdRouteChoice::FStep Packed{ .LengthCm = 1000.f, .DensityPerM2 = Tuning.JamDensityPerM2 };
	const CrowdRouteChoice::FStepCost EmptyCost = CrowdRouteChoice::StepCost(Empty, true, Calm, Tuning);
	const CrowdRouteChoice::FStepCost PackedCost = CrowdRouteChoice::StepCost(Packed, true, Calm, Tuning);
	TestNearlyEqual(TEXT("An empty floor: the walk"), EmptyCost.Time, 1000.f / 150.f, 0.001f);
	TestNearlyEqual(TEXT("A jam takes 1 / MinDensitySpeedShare as long"), PackedCost.Time, EmptyCost.Time / Tuning.MinDensitySpeedShare, 0.01f);
	TestTrue(TEXT("An empty floor is no discomfort, a jam is"), EmptyCost.Crowd == 0.f && PackedCost.Crowd > 0.f);
	TestTrue(TEXT("The nervous mind a crowd more than the calm"), CrowdRouteChoice::StepCost(Packed, true, Nervous, Tuning).Total > PackedCost.Total);
	// A lane has its own crowd (its load): the density of the floor there isn't counted on top
	CrowdRouteChoice::FStep Lane = CrowdCrushTests::EscalatorStep(0.f, 0.f);
	const CrowdRouteChoice::FStepCost LaneCost = CrowdRouteChoice::StepCost(Lane, true, Calm, Tuning);
	Lane.DensityPerM2 = 10.f;
	TestNearlyEqual(TEXT("A lane ignores the floor's density"), CrowdRouteChoice::StepCost(Lane, true, Calm, Tuning).Total, LaneCost.Total, 0.0001f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesSmartPathing, "CrowdCrush.Routes.SmartPathing", CC_TEST_FLAGS)
bool FCrowdCrushRoutesSmartPathing::RunTest(const FString& Parameters) {
	// Two one-way zones with a Max inside of 1 (gantries without their cabinets), each between two walls (a corridor), with an open
	// strip between the two corridors: three ways to get from one side to the other. Paths are found as Walk To Destination finds
	// them (UBaseControllerProcessor::RequestPath, the real runtime navmesh and zones), each by the cost of the agent: nothing says
	// which way it goes. With nobody queued, through the zone in line with it (the shortest and as cheap); with a queue of others
	// heading into that zone, another way, because the queue costs it more than the walk
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode);
	});
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdZoneSubsystem* Zones = World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Layout editor"), Layout) || !TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
	AActor* Floor = Layout->SpawnObject(Layout->FindObjectType(TEXT("Floor")), FVector(0, 0, 0), 0.f);
	if (!TestNotNull(TEXT("Floor placed"), Floor)) return false;
	Floor->SetActorScale3D(FVector(4., 3., 0.4));	// 40 x 30 m
	FVector FloorOrigin, FloorExtent;
	Floor->GetActorBounds(true, FloorOrigin, FloorExtent);
	const double Top{ FloorOrigin.Z + FloorExtent.Z };
	// Plain zones, not the Gantry objects: their cabinets and hidden nav edges leave a passage in this navmesh that is only walkable for
	// some line-ups with its cells, which would make the test about those. Walls 14 m long and 20 cm thick either side of each,
	// longer than the zone, so the corridor between them is polygons the zone covers
	FCrowdZoneSettings OneAtATime;
	OneAtATime.Flow = ECrowdLaneFlow::OneWay;
	OneAtATime.MaxAgentsInside = 1;
	const int32 ZoneA = Zones->AddCorridor({ FVector(-500., -300., Top), FVector(500., -300., Top) }, 300.f, OneAtATime);
	const int32 ZoneB = Zones->AddCorridor({ FVector(-500., 300., Top), FVector(500., 300., Top) }, 300.f, OneAtATime);
	for (const double Y : { -470., -130., 130., 470. }) {
		AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(0., Y, Top), 0.f);
		if (!TestNotNull(TEXT("Wall placed"), Wall)) return false;
		Wall->SetActorScale3D(FVector(14., 0.2, 3.));
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	URuntimeNavigationSubsystem* RuntimeNavigation = World->GetSubsystem<URuntimeNavigationSubsystem>();
	if (!TestNotNull(TEXT("Navigation system"), NavSys) || !TestNotNull(TEXT("Runtime navigation"), RuntimeNavigation)) return false;
	// Ticked by hand, only what makes the navmesh and the zones: ticking the world would draw the layout editor's ImGui panels
	// every time (more than once a frame, which ImGui refuses once an earlier test has made its context)
	for (int32 Frame{}; Frame < 3000; ++Frame) {
		RuntimeNavigation->Tick(0.05f);
		NavSys->Tick(0.05f);
		Zones->Tick(0.05f);
		if (Frame > 40 && NavSys->GetDefaultNavDataInstance() && !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == 2) break;
		FPlatformProcess::Sleep(0.005f);
	}
	if (!TestTrue(TEXT("Navmesh built, two zones"), !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == 2)) return false;
	// Zones made since the last tick join the ones routes see only here
	Zones->ApplyChanges();
	// The world's time doesn't pass here (nothing ticks it): look at the zones afresh for every path, as if time had
	UCrowdLaneSettings* Settings = GetMutableDefault<UCrowdLaneSettings>();
	const float OldRefresh = Settings->RouteChoice.ZoneCostRefreshSeconds;
	const bool bWasEnabled = Settings->RouteChoice.bEnabled;
	Settings->RouteChoice.ZoneCostRefreshSeconds = 0.f;
	ON_SCOPE_EXIT {
		Settings->RouteChoice.ZoneCostRefreshSeconds = OldRefresh;
		Settings->RouteChoice.bEnabled = bWasEnabled;
	};

	// In line with corridor A, at its mouths: through A (1600 cm), the open strip between (about 2000), or B (about 2600)
	const FVector Left(-800., -300., Top), Right(800., -300., Top);
	// The zones an agent's route goes through, from its lane claims (none: it went by the open strip)
	const auto Plan = [&](FMassEntityHandle Agent, const FCrowdRoutePreference* Preference, bool bKeepClaims = false, TArray<FVector>* OutPoints = nullptr) {
		FMassNavMeshCachedPathFragment Cached;
		FMassNavMeshShortPathFragment Short;
		FMassMoveTargetFragment MoveTarget;
		TArray<int32> Taken;
		if (!UBaseControllerProcessor::RequestPath(*World, *NavSys, Left, Right, 40.f, 180.f, 150.f,
			Cached, Short, MoveTarget, FCrowdLanePreference::Default(), Agent, true, Preference)) {
			AddError(TEXT("RequestPath found no path from (-800, -300) to (800, -300)"));
			return Taken;
		}
		for (const FCrowdLaneKey& Lane : Zones->GetLaneClaims().LanesOf(Agent)) Taken.AddUnique(Lane.ZoneId);
		if (OutPoints && Cached.NavPath.IsValid()) {
			OutPoints->Reset();
			for (const FNavPathPoint& Point : Cached.NavPath->GetPathPoints()) OutPoints->Add(Point.Location);
		}
		// Its walk ends here: its claims go (one that stayed would count in the next agent's queue)
		if (!bKeepClaims) Zones->ReleaseLanes(Agent);
		return Taken;
	};

	// Without a preference: the shortest, the navmesh's own path
	const TArray<int32> Shortest = Plan(FMassEntityHandle(1, 1), nullptr);
	if (!TestTrue(TEXT("The shortest goes through the zone in line with it"), Shortest == TArray<int32>{ ZoneA })) return false;

	// What the path searches see: the zones, nobody heading into either
	{
		const TSharedRef<const FCrowdZoneCostSnapshot> Snapshot = Zones->GetZoneCostSnapshot();
		TestEqual(TEXT("Both zones are in the snapshot"), Snapshot->Zones.Num(), 2);
		for (const FCrowdZoneCost& Cost : Snapshot->Zones) {
			TestTrue(TEXT("Open along its line, nobody heading in, its gate empty"), Cost.Ways[0].bOpen && Cost.Ways[0].WalkLoad == 0.f && Cost.Ways[0].GateWaitSeconds == 0.f);
			TestTrue(TEXT("...closed the other way (one-way)"), !Cost.Ways[1].bOpen);
		}
	}

	// With a preference (costs of its own, all weights 1) and nobody queued: still through it, the cheapest as well as the shortest
	const FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
	TestTrue(TEXT("Nobody queued: through the zone"), Plan(FMassEntityHandle(2, 1), &Preference) == Shortest);

	// Agents planning together (a spawner's batch) see each other: no time passes here and the refresh time is long, but an agent
	// claiming lanes makes the next path search look at the zones afresh. The first goes through the zone; the second sees it
	// heading in (a turn of the gate: 6.7 s, more than the walk round costs) and goes another way
	Settings->RouteChoice.ZoneCostRefreshSeconds = 100.f;
	const TArray<int32> First = Plan(FMassEntityHandle(20, 1), &Preference, true);
	const TArray<int32> Second = Plan(FMassEntityHandle(21, 1), &Preference, true);
	TestTrue(TEXT("Planning together: the first through the zone"), First == Shortest);
	TestFalse(TEXT("... the second sees the first heading in, and goes another way"), Second.Contains(ZoneA));
	Zones->ReleaseLanes(FMassEntityHandle(20, 1));
	Zones->ReleaseLanes(FMassEntityHandle(21, 1));
	Settings->RouteChoice.ZoneCostRefreshSeconds = 0.f;

	// Twelve others heading into it: its gate's queue costs more than the walk by another way, so the path doesn't go through it
	for (int32 i{}; i < 12; ++i) Zones->ClaimLanes(FMassEntityHandle(10 + i, 1), { FCrowdLaneClaim{ FCrowdLaneKey{ ZoneA, 0 }, 1e6 } });
	{
		const TSharedRef<const FCrowdZoneCostSnapshot> Snapshot = Zones->GetZoneCostSnapshot();
		const FCrowdZoneCost* Cost = Snapshot->Zones.FindByPredicate([ZoneA](const FCrowdZoneCost& Zone) { return Zone.ZoneId == ZoneA; });
		if (TestNotNull(TEXT("Zone A in the snapshot"), Cost)) {
			// The zone has two lanes (its width fits two) and the snapshot gives the emptier, the one an agent would take: the twelve are
			// all in lane 0, so lane 1 is empty; then six more in lane 1 make the emptier one hold six
			TestEqual(TEXT("The emptier of its two lanes has nobody heading into it"), Cost->Ways[0].WalkLoad, 0.f);
			for (int32 i{}; i < 6; ++i) Zones->ClaimLanes(FMassEntityHandle(40 + i, 1), { FCrowdLaneClaim{ FCrowdLaneKey{ ZoneA, 1 }, 1e6 } });
			const FCrowdZoneCost* Both = Zones->GetZoneCostSnapshot()->Zones.FindByPredicate([ZoneA](const FCrowdZoneCost& Zone) { return Zone.ZoneId == ZoneA; });
			TestEqual(TEXT("With six in the other, the emptier holds six"), Both ? Both->Ways[0].WalkLoad : -1.f, 6.f);
			for (int32 i{}; i < 6; ++i) Zones->ReleaseLanes(FMassEntityHandle(40 + i, 1));
			TestTrue(*FString::Printf(TEXT("... and a long wait at its gate (%.1f s)"), Cost->Ways[0].GateWaitSeconds), Cost->Ways[0].GateWaitSeconds > 50.f);
			// An agent that already heads into the zone isn't its own queue: one fewer ahead of it
			TestTrue(TEXT("... and a shorter one for an agent that is one of them"), Cost->Ways[0].GateWaitIfOneFewer < Cost->Ways[0].GateWaitSeconds);
		}
	}
	const TArray<int32> Busy = Plan(FMassEntityHandle(3, 1), &Preference);
	TestFalse(TEXT("A queue at the zone: not through it"), Busy.Contains(ZoneA));

	// The floor along the path it takes now packed with people (past a jam): walking it is slow and uncomfortable, so the next path
	// leaves it, where there is another way that costs less
	constexpr double PackStepCm{ 20. };       // people along the path this far apart,
	constexpr double PackHalfWidthCm{ 60. };  // in a band this far either side of it
	constexpr double MinDetourCm{ 150. };     // and the new path strays at least this far from the old
	UCrowdDensitySubsystem* Density = World->GetSubsystem<UCrowdDensitySubsystem>();
	if (TestNotNull(TEXT("Density subsystem"), Density)) {
		TArray<FVector> Before;
		Plan(FMassEntityHandle(30, 1), &Preference, false, &Before);
		if (TestTrue(TEXT("The queue at A: a path to pack"), Before.Num() >= 2)) {
			TArray<FVector> Packed;
			for (int32 i{ 1 }; i < Before.Num(); ++i) {
				const int32 Steps = FMath::Max<int32>(1, FMath::CeilToInt32(FVector::Dist(Before[i - 1], Before[i]) / PackStepCm));
				for (int32 Step{}; Step <= Steps; ++Step) {
					const FVector Centre{ FMath::Lerp(Before[i - 1], Before[i], double(Step) / Steps) };
					for (double Side{ -PackHalfWidthCm }; Side <= PackHalfWidthCm; Side += PackStepCm) Packed.Add(Centre + FVector(0., Side, 0.));
				}
			}
			Density->Publish(FCrowdDensityField::Build(Packed, Settings->RouteChoice.DensityCellCm, Settings->RouteChoice.DensityFloorHeightCm));
			TArray<FVector> After;
			Plan(FMassEntityHandle(31, 1), &Preference, false, &After);
			// How far the new path strays from the old one
			double Furthest{};
			for (const FVector& Point : After) {
				double Nearest{ TNumericLimits<double>::Max() };
				for (int32 i{ 1 }; i < Before.Num(); ++i) Nearest = FMath::Min(Nearest, double(FMath::PointDistToSegment(Point, Before[i - 1], Before[i])));
				Furthest = FMath::Max(Furthest, Nearest);
			}
			TestTrue(*FString::Printf(TEXT("A packed path is left for another way (strays up to %.0f cm)"), Furthest), Furthest > MinDetourCm);
			Density->Clear();
			// The crowd gone: the path as it was, point for point
			TArray<FVector> Again;
			Plan(FMassEntityHandle(32, 1), &Preference, false, &Again);
			bool bSamePath{ Again.Num() == Before.Num() };
			for (int32 i{}; bSamePath && i < Again.Num(); ++i) bSamePath = Again[i].Equals(Before[i], 1.);
			TestTrue(TEXT("... and with the crowd gone, the same path as before"), bSamePath);
		}
	}

	// An agent that doesn't take part (a short walk up a queue) still takes the shortest, queue or not
	TestTrue(TEXT("Without a preference: through it"), Plan(FMassEntityHandle(4, 1), nullptr) == Shortest);

	// Switched off in the settings: the shortest for everyone
	Settings->RouteChoice.bEnabled = false;
	TestTrue(TEXT("Smart pathing off: through it"), Plan(FMassEntityHandle(5, 1), &Preference) == Shortest);
	Settings->RouteChoice.bEnabled = true;

	for (int32 i{ 1 }; i <= 5; ++i) Zones->ReleaseLanes(FMassEntityHandle(i, 1));

	// An agent queued at the zone's gate stays in its queue: planning again doesn't send it away (ChooseOtherGate moves it when that's
	// worth it to it). One in the zone makes it full, the agent queues behind it, with a long queue heading in
	const FMassEntityHandle Queued(6, 1);
	Zones->CountAgents({ { FMassEntityHandle(7, 1), FVector(0., -300., Top), true } });
	Zones->ClaimLanes(Queued, { FCrowdLaneClaim{ FCrowdLaneKey{ ZoneA, 0 }, 1e6 } });
	for (int32 i{}; i < 12; ++i) Zones->ClaimLanes(FMassEntityHandle(10 + i, 1), { FCrowdLaneClaim{ FCrowdLaneKey{ ZoneA, 0 }, 1e6 } });
	FVector QueuePlace, Inward;
	TestFalse(TEXT("The zone is taken: it queues"), Zones->AskToWalkOn(Queued, FVector(-700., -300., Top), 30.f, 100.f, QueuePlace, Inward));
	TestTrue(TEXT("It is at a gate"), Zones->IsAtGate(Queued));
	TestTrue(TEXT("Queued, with a queue behind: still through it"), Plan(Queued, &Preference).Contains(ZoneA));
	for (int32 i{}; i < 12; ++i) Zones->ReleaseLanes(FMassEntityHandle(10 + i, 1));
	Zones->ReleaseLanes(Queued);
	Zones->CountAgents({});

	// A zone closed to the agent's way (one-way the other way) costs it a way's worth of waiting to go into: it goes another way
	const TArray<FVector> Reversed{ FVector(500., -300., Top), FVector(-500., -300., Top) };
	Zones->UpdateCorridor(ZoneA, Reversed, 300.f, OneAtATime);
	Zones->ApplyChanges();
	{
		const TSharedRef<const FCrowdZoneCostSnapshot> Snapshot = Zones->GetZoneCostSnapshot();
		const FCrowdZoneCost* Cost = Snapshot->Zones.FindByPredicate([ZoneA](const FCrowdZoneCost& Zone) { return Zone.ZoneId == ZoneA; });
		// Its line goes the other way now (from x = 500): the way along it is open, the way the agent goes (against it) is closed
		TestTrue(TEXT("The snapshot sees the zone closed to the agent's way (against its line)"),
			Cost && Cost->CentreLine[0].X > 0. && Cost->Ways[0].bOpen && !Cost->Ways[1].bOpen);
	}
	TestFalse(TEXT("A zone closed to its way: not through it"), Plan(FMassEntityHandle(8, 1), &Preference).Contains(ZoneA));
	// Zone B wasn't touched by the reversal: still open along its line
	TestTrue(TEXT("The other zone is unchanged"), Zones->GetZoneCostSnapshot()->Zones.ContainsByPredicate([ZoneB](const FCrowdZoneCost& Zone) { return Zone.ZoneId == ZoneB && Zone.Ways[0].bOpen; }));

	// A one-way zone the other way stays closed; an alternating zone (an accessible gantry) facing the other way for now will turn
	// to the agent's way when asked, so its way costs the turning (SwitchWaitSeconds), not a closed way's penalty
	FCrowdZoneSettings Alternating = OneAtATime;
	Alternating.Flow = ECrowdLaneFlow::Alternating;
	Zones->UpdateCorridor(ZoneB, { FVector(500., 300., Top), FVector(-500., 300., Top) }, 300.f, Alternating);
	Zones->ApplyChanges();
	{
		const TSharedRef<const FCrowdZoneCostSnapshot> Snapshot = Zones->GetZoneCostSnapshot();
		const FCrowdZoneCost* OneWay = Snapshot->Zones.FindByPredicate([ZoneA](const FCrowdZoneCost& Zone) { return Zone.ZoneId == ZoneA; });
		const FCrowdZoneCost* Turns = Snapshot->Zones.FindByPredicate([ZoneB](const FCrowdZoneCost& Zone) { return Zone.ZoneId == ZoneB; });
		TestTrue(TEXT("The one-way zone's closed way stays closed"), OneWay && !OneWay->Ways[1].bOpen && !OneWay->Ways[1].bClosedForNow);
		TestTrue(TEXT("The alternating zone's way is closed for now: it will turn"), Turns && !Turns->Ways[1].bOpen && Turns->Ways[1].bClosedForNow);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushRoutesCostSpeed, "CrowdCrush.Routes.CostSpeed", CC_TEST_FLAGS)
bool FCrowdCrushRoutesCostSpeed::RunTest(const FString& Parameters) {
	// A path search asks the cost of every step it looks at (hundreds per path, for every agent that plans): it is arithmetic, no
	// allocation. A very loose bound (the average cost of one step, in microseconds, about a hundred times what it takes) that
	// only a mistake such as a lookup of the zones would break; a loaded machine must not fail it
	const FCrowdRouteChoiceTuning Tuning;
	const FCrowdRoutePreference Preference = CrowdCrushTests::MakePreference(CrowdCrushTests::MakePersonality(0.8f, 0.3f), 150.f, Tuning);
	const CrowdRouteChoice::FStep Steps[] = { CrowdCrushTests::EscalatorStep(8.f, 3.f), CrowdCrushTests::StairsStep(), { .LengthCm = 300.f } };
	constexpr int32 Count = 200000;
	float Sink{};
	const double Start = FPlatformTime::Seconds();
	for (int32 i{}; i < Count; ++i) Sink += CrowdRouteChoice::StepCost(Steps[i % 3], i % 2 == 0, Preference, Tuning).Total;
	const double MicrosecondsPerStep = (FPlatformTime::Seconds() - Start) * 1.0e6 / Count;
	AddInfo(FString::Printf(TEXT("Costing one step: %.3f us (%.0f)"), MicrosecondsPerStep, Sink));
	TestTrue(TEXT("A step's cost is cheap"), MicrosecondsPerStep < 20.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutUnsavedChanges, "CrowdCrush.Layout.UnsavedChanges", CC_TEST_FLAGS)
bool FCrowdCrushLayoutUnsavedChanges::RunTest(const FString& Parameters) {
	// Leaving asks only when this says so: every recorded change, undo and redo count; saving and loading clear it
	CrowdCrushTests::FTestWorld TestWorld;
	ULayoutEditorSystem* Layout = TestWorld.World->GetSubsystem<ULayoutEditorSystem>();
	ULayoutUndoRedoSystem* Undo = TestWorld.World->GetSubsystem<ULayoutUndoRedoSystem>();
	if (!TestNotNull(TEXT("Layout system exists"), Layout) || !TestNotNull(TEXT("Undo exists"), Undo)) return false;
	CrowdCrushTests::FTempLayoutFiles Files;
	const FString Name = Files.Reserve(TEXT("CrowdCrushTest_Unsaved"));
	TestFalse(TEXT("A new layout has nothing to save"), Undo->HasUnsavedChanges());

	AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector::ZeroVector);
	if (!TestNotNull(TEXT("Wall placed"), Wall)) return false;
	Undo->RecordPlaced(Wall);
	TestTrue(TEXT("Placing is a change"), Undo->HasUnsavedChanges());

	FString Message;
	if (!TestTrue(TEXT("Save"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;
	TestFalse(TEXT("Saved"), Undo->HasUnsavedChanges());

	Undo->RecordChange(MakeArrayView(&Wall, 1), [Wall]() { Wall->SetActorLocation(FVector(300, 0, 0)); });
	TestTrue(TEXT("Moving is a change"), Undo->HasUnsavedChanges());
	if (!TestTrue(TEXT("Save again"), FLayoutSaveLoad::Save(*Layout, Name, Message))) return false;
	TestTrue(TEXT("Undo"), Undo->Undo().bApplied);
	TestTrue(TEXT("Undoing is a change, even back to an earlier layout"), Undo->HasUnsavedChanges());

	if (!TestTrue(TEXT("Load"), FLayoutSaveLoad::Load(*Layout, Name, Message))) return false;
	TestFalse(TEXT("A loaded layout is as saved"), Undo->HasUnsavedChanges());

	Undo->MarkChanged();
	TestTrue(TEXT("A setting saved with the layout (heatmap, floorplan) is a change"), Undo->HasUnsavedChanges());
	Undo->MarkSaved();
	TestFalse(TEXT("MarkSaved clears it"), Undo->HasUnsavedChanges());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReplayRecordingCut, "CrowdCrush.Replay.Subsystem.RecordingCut", CC_TEST_FLAGS)
bool FCrowdCrushReplayRecordingCut::RunTest(const FString& Parameters) {
	// The editor says how much was dropped: OnRecordingCut fires when Run from Here after an edit cuts the recording
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld& World = *TestWorld.World;
	CrowdCrushTests::FReplayRun Run(World);
	if (!TestNotNull(TEXT("Replay exists"), Run.Replay)) return false;
	Run.PlaceExit();
	Run.PlaceSpawner();
	Run.SpawnBatch();
	Run.Advance(1.0);
	Run.Advance(3.0);

	double CutOldEnd = -1.0;
	double CutNewEnd = -1.0;
	int32 Cuts = 0;
	Run.Replay->OnRecordingCut.AddLambda([&](double OldEnd, double NewEnd) {
		CutOldEnd = OldEnd;
		CutNewEnd = NewEnd;
		++Cuts;
	});

	Run.Replay->Seek(1.0);
	TestTrue(TEXT("Nothing edited: the rest can be followed"), Run.Replay->CanKeepFuture());
	FString Message;
	TestTrue(TEXT("Run from Here"), Run.Replay->PlayFromHead(Message));
	TestEqual(TEXT("Following cuts nothing"), Cuts, 0);

	Run.Replay->Seek(1.0);
	Run.Exit->SetActorLocation(FVector(1000, 50, 0));
	TestFalse(TEXT("Edited at the head: the rest is dropped"), Run.Replay->CanKeepFuture());
	TestTrue(TEXT("Run from Here after the edit"), Run.Replay->PlayFromHead(Message));
	TestEqual(TEXT("Cut once"), Cuts, 1);
	TestEqual(TEXT("From the old end"), CutOldEnd, 3.0, 1e-6);
	TestEqual(TEXT("To the head"), CutNewEnd, 1.0, 1e-6);

	Run.Replay->OnRecordingCut.Clear();
	UGameplayStatics::SetGamePaused(&World, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfHighlight, "CrowdCrush.SiteImport.Dxf.Highlight", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfHighlight::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	// Two wall lines, a door block drawn on layer 0 placed on A-DOOR, a gantry block drawn on A-EQPM-CAB placed on
	// A-EQPM-FARE (its layer has no lines of its own), and a label layer with only a text
	FDxfDrawing Drawing;
	FString Error;
	const FString Blocks = DxfBlock(TEXT("DOOR"), DxfLine(TEXT("0"), 0, 0, 100, 0))
		+ DxfBlock(TEXT("GANTRY"), DxfRectangle(TEXT("A-EQPM-CAB"), -500, -200, 500, 200));
	const FString Entities = DxfLine(TEXT("A-WALL"), 0, 0, 1000, 0) + DxfLine(TEXT("A-WALL"), 0, 0, 0, 2000)
		+ DxfInsert(TEXT("A-DOOR"), TEXT("DOOR"), 5000, 5000) + DxfInsert(TEXT("A-EQPM-FARE"), TEXT("GANTRY"), 8000, 1000, 90.0)
		+ DxfLayerText(TEXT("A-ANNO"), 2000, 3000, TEXT("ExitA"));
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities, 4, Blocks), Drawing, Error))) {
		return false;
	}
	auto FindLayer = [&Drawing](const TCHAR* Name) {
		return Drawing.Layers.IndexOfByPredicate([Name](const FDxfLayer& Layer) { return Layer.Name == Name; });
	};
	auto FindBlock = [&Drawing](const TCHAR* Name) {
		return Drawing.Blocks.IndexOfByPredicate([Name](const FDxfBlock& Block) { return Block.Name == Name; });
	};
	const int32 WallLayer = FindLayer(TEXT("A-WALL")), DoorLayer = FindLayer(TEXT("A-DOOR")), FareLayer = FindLayer(TEXT("A-EQPM-FARE"));
	const int32 AnnoLayer = FindLayer(TEXT("A-ANNO")), DoorBlock = FindBlock(TEXT("DOOR"));
	if (!TestTrue(TEXT("Layers and block found"), WallLayer != INDEX_NONE && DoorLayer != INDEX_NONE && FareLayer != INDEX_NONE
		&& AnnoLayer != INDEX_NONE && DoorBlock != INDEX_NONE)) {
		return false;
	}
	auto FindParts = [&Drawing](const FDxfHighlight& Highlight) { return SiteImport::FindHighlightParts(Drawing, Highlight); };
	auto BoxIs = [](const FBox2D& Box, const FVector2D& Min, const FVector2D& Max) {
		return Box.bIsValid && Box.Min.Equals(Min, 1e-3) && Box.Max.Equals(Max, 1e-3);
	};

	// A layer: its lines and their box
	const FDxfHighlightParts Wall = FindParts(FDxfHighlight::OfLayer(WallLayer));
	TestEqual(TEXT("Wall layer: its two lines"), Wall.SegmentIndices.Num(), 2);
	TestTrue(TEXT("...their box"), BoxIs(Wall.Bounds, FVector2D(0, 0), FVector2D(1000, 2000)));
	TestTrue(TEXT("...no inserts or texts"), Wall.InsertCorners.IsEmpty() && Wall.TextIndices.IsEmpty());

	// A block's layer-0 line is on its insert's layer, and the block's too
	const FDxfHighlightParts DoorByLayer = FindParts(FDxfHighlight::OfLayer(DoorLayer));
	TestEqual(TEXT("Door layer: the block's layer-0 line"), DoorByLayer.SegmentIndices.Num(), 1);
	TestEqual(TEXT("...and its insert's box"), DoorByLayer.InsertCorners.Num(), 4);
	TestTrue(TEXT("...the box round the line"), BoxIs(DoorByLayer.Bounds, FVector2D(5000, 5000), FVector2D(5100, 5000)));
	const FDxfHighlightParts DoorByBlock = FindParts(FDxfHighlight::OfBlock(DoorBlock));
	TestTrue(TEXT("Door block: the same line and insert"), DoorByBlock.SegmentIndices == DoorByLayer.SegmentIndices && DoorByBlock.InsertCorners.Num() == 4);
	TestTrue(TEXT("...a block has no texts"), DoorByBlock.TextIndices.IsEmpty());
	if (DoorByLayer.SegmentIndices.Num() == 1) {
		const FDxfSegment& DoorLine = Drawing.Segments[DoorByLayer.SegmentIndices[0]];
		TestTrue(TEXT("Matches: the door line by layer and by block, not by another layer"), FDxfHighlight::OfLayer(DoorLayer).Matches(DoorLine)
			&& FDxfHighlight::OfBlock(DoorBlock).Matches(DoorLine) && !FDxfHighlight::OfLayer(WallLayer).Matches(DoorLine));
		TestTrue(TEXT("Nothing highlighted matches nothing"), !FDxfHighlight().Matches(DoorLine) && !FDxfHighlight().IsSet());
	}

	// An insert placed on a layer but drawn on another: the layer still shows it, as its box (the gantry turned 90 degrees)
	const FDxfHighlightParts Fare = FindParts(FDxfHighlight::OfLayer(FareLayer));
	TestTrue(TEXT("Fare layer: no lines of its own"), Fare.SegmentIndices.IsEmpty());
	TestEqual(TEXT("...its gantry insert's box"), Fare.InsertCorners.Num(), 4);
	TestTrue(TEXT("...turned: 400 wide, 1000 long"), BoxIs(Fare.Bounds, FVector2D(7800, 500), FVector2D(8200, 1500)));

	// A texts-only layer: its text, matched by name whatever its case
	TestEqual(TEXT("Label layer: its one text"), FindParts(FDxfHighlight::OfLayer(AnnoLayer)).TextIndices.Num(), 1);
	for (FDxfText& Text : Drawing.Texts) {
		Text.Layer = Text.Layer.ToLower();
	}
	const FDxfHighlightParts Anno = FindParts(FDxfHighlight::OfLayer(AnnoLayer));
	TestEqual(TEXT("...also named in another case"), Anno.TextIndices.Num(), 1);
	TestTrue(TEXT("...its box is the text's point"), BoxIs(Anno.Bounds, FVector2D(2000, 3000), FVector2D(2000, 3000)));

	// Nothing or out of range: nothing
	const FDxfHighlightParts NoneParts = FindParts(FDxfHighlight());
	TestTrue(TEXT("Nothing highlighted: nothing"), !NoneParts.Bounds.bIsValid && NoneParts.SegmentIndices.IsEmpty() && NoneParts.InsertCorners.IsEmpty());
	TestFalse(TEXT("A layer not in the drawing: no box"), FindParts(FDxfHighlight::OfLayer(Drawing.Layers.Num() + 3)).Bounds.bIsValid);
	return true;
}

namespace CrowdCrushTests {
	/**
	 * A two-storey station as PunggolCoast.dxf draws one (mm), for the set-up by itself: a platform plan round (0, 0) (floor
	 * 100 m along the plan's up, a 4 m landing at 3 m), a concourse plan drawn 100 m to its right (floor 90 m long at 6 m,
	 * an 8 m exit landing at 11 m), each with its title under it, and SECTION A-A below them along the plan's up: the
	 * floors as slabs, a wall drawn as an outline whose top (single lines at 5.2 m) spans the platform's floor, and a few
	 * columns and an escalator up to the exit landing. bSlabs false: the section's floors drawn as single lines instead.
	 * Extra: more entities (a grid, escalators)
	 */
	FString AutoSetUpStation(bool bSlabs = true, const FString& Extra = FString()) {
		const FString Platform = DxfViewAt(-15000, -55000, 30000, 110000) + DxfRect(TEXT("A-FLOR"), -10000, -50000, 10000, 50000)
			+ DxfRect(TEXT("A-FLOR"), -2000, 3000, 2000, 7000) + DxfText(-15000, -57500, TEXT("PLATFORM LEVEL PLAN"));
		const FString Concourse = DxfViewAt(85000, -55000, 30000, 110000) + DxfRect(TEXT("A-FLOR"), 90000, -45000, 110000, 45000)
			+ DxfRect(TEXT("A-FLOR"), 98000, 50000, 102000, 58000) + DxfText(85000, -57500, TEXT("CONCOURSE LEVEL PLAN"));
		auto Floor = [bSlabs](double X0, double X1, double TopY) {
			return bSlabs ? DxfSectionSlab(X0, X1, TopY) : DxfLine(TEXT("A-SECT"), X0, TopY, X1, TopY);
		};
		FString Section = Floor(-50000, 50000, -100000) + Floor(3000, 7000, -97000) + Floor(-45000, 45000, -94000) + Floor(50000, 58000, -89000)
			+ DxfRect(TEXT("A-SECT"), -50000, -100000, 50000, -94800) + DxfLine(TEXT("A-SECT"), 44000, -94000, 50000, -89000) + DxfText(-50000, -103000, TEXT("SECTION A-A"));
		for (int32 Column = 0; Column < 6; ++Column) {
			const double X = -40000.0 + Column * 16000.0;
			Section += DxfLine(TEXT("A-SECT"), X, -100000, X, -94200) + DxfLine(TEXT("A-SECT"), X + 600.0, -100000, X + 600.0, -94200);
		}
		return DxfDocument(Platform + Concourse + Section + Extra);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportAutoSetUpSectionLevels, "CrowdCrush.SiteImport.AutoSetUp.SectionLevels", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportAutoSetUpSectionLevels::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;

	for (const bool bSlabs : { true, false }) {
		FDxfDrawing Drawing;
		FString Error;
		if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(AutoSetUpStation(bSlabs), Drawing, Error))) return false;
		Importer->SetDrawing(MoveTemp(Drawing), TEXT("Station.dxf"), FString());
		Importer->AddArea(FVector2D(-20000, -60000), FVector2D(20000, 60000), EImportAreaKind::Top, TEXT("Platform"));
		Importer->AddArea(FVector2D(80000, -60000), FVector2D(120000, 60000), EImportAreaKind::Top, TEXT("Concourse"));
		const int32 SectionArea = Importer->AddArea(FVector2D(-60000, -102000), FVector2D(70000, -85000), EImportAreaKind::Side, TEXT("Section"));
		if (!TestEqual(TEXT("Areas"), SectionArea, 2)) return false;

		const FSectionFloorLevels Found = SiteImport::FindSectionFloorLevels(Importer->GetDrawing(), Importer->GetDrawingSettings(), SectionArea,
			Importer->GetSectionLines(SectionArea));
		const TArray<double> Expected = { -100000.0, -97000.0, -94000.0, -89000.0 };
		for (const double Y : Expected) {
			TestTrue(FString::Printf(TEXT("%s: the floor at %.0f found, at its top"), bSlabs ? TEXT("Slabs") : TEXT("Single lines"), Y),
				Found.Ys.ContainsByPredicate([Y](double FoundY) { return FMath::IsNearlyEqual(FoundY, Y, 1.0); }));
		}
		TestTrue(TEXT("...lowest first"), Algo::IsSorted(Found.Ys));
		if (bSlabs) {
			// Single lines can't tell a wall's top spanning a floor from a floor (which is why the panel says to check them)
			TestEqual(TEXT("...only those: not the wall's top, though it spans the platform, nor the slab's bottom it's under"), Found.Ys.Num(), Expected.Num());
		}
		TestEqual(TEXT("...from slabs when drawn so"), Found.bFromSlabs, bSlabs);
	}

	// A plan alone, no Floors shape: nothing found; not a side area: nothing
	FDxfDrawing Bare;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(DxfViewAt(0, 0, 30000, 20000) + DxfSectionSlab(0, 30000, -10000)), Bare, Error))) return false;
	Importer->SetDrawing(MoveTemp(Bare), TEXT("Bare.dxf"), FString());
	Importer->AddArea(FVector2D(-1000, -1000), FVector2D(31000, 21000), EImportAreaKind::Top);
	const int32 Side = Importer->AddArea(FVector2D(-1000, -12000), FVector2D(31000, -9000), EImportAreaKind::Side);
	TestTrue(TEXT("No Floors shape: no level"), SiteImport::FindSectionFloorLevels(Importer->GetDrawing(), Importer->GetDrawingSettings(), Side,
		Importer->GetSectionLines(Side)).Ys.IsEmpty());
	TestTrue(TEXT("A plan: no level"), SiteImport::FindSectionFloorLevels(Importer->GetDrawing(), Importer->GetDrawingSettings(), 0,
		Importer->GetSectionLines(Side)).Ys.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportAutoSetUpStation, "CrowdCrush.SiteImport.AutoSetUp.Station", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportAutoSetUpStation::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;
	TestFalse(TEXT("No drawing: nothing set up"), Importer->AutoSetUp());

	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(AutoSetUpStation(), Drawing, Error))) return false;
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("Station.dxf"), FString());
	// Something set by hand before: replaced
	Importer->AddArea(FVector2D(0, 0), FVector2D(5000, 5000), EImportAreaKind::Top, TEXT("Old"));
	if (!TestTrue(TEXT("Set up"), Importer->AutoSetUp())) return false;

	const TArray<FImportArea>& Areas = Importer->GetAreas();
	for (const FImportArea& Area : Areas) {
		AddInfo(FString::Printf(TEXT("Area %s (%s) %.0f,%.0f - %.0f,%.0f"), *Area.Name, SiteImport::GetAreaKindName(Area.Kind), Area.Box.Min.X, Area.Box.Min.Y, Area.Box.Max.X, Area.Box.Max.Y));
	}
	auto FindArea = [&Areas](const TCHAR* Word) {
		return Areas.IndexOfByPredicate([Word](const FImportArea& Area) { return Area.Name.Contains(Word); });
	};
	const int32 Platform = FindArea(TEXT("PLATFORM")), Concourse = FindArea(TEXT("CONCOURSE")), Section = FindArea(TEXT("SECTION"));
	if (!TestTrue(TEXT("The three views, by their titles (the old area gone)"), Areas.Num() == 3 && Platform != INDEX_NONE && Concourse != INDEX_NONE
		&& Section != INDEX_NONE)) return false;
	TestTrue(TEXT("Plans top views, the section a side view"), Areas[Platform].Kind == EImportAreaKind::Top && Areas[Concourse].Kind == EImportAreaKind::Top
		&& Areas[Section].Kind == EImportAreaKind::Side);
	TestEqual(TEXT("The section's four floor levels"), Areas[Section].SectionLevels.Num(), 4);
	TestEqual(TEXT("The platform the main floor"), Importer->GetImportArea(), Platform);
	TestTrue(TEXT("...at 0 m, from its level"), Areas[Platform].IsHeightFromLevel() && FMath::IsNearlyZero(Areas[Platform].FloorHeight, 1e-6));
	TestTrue(TEXT("The concourse at 6 m, from its level"), Areas[Concourse].IsHeightFromLevel() && FMath::IsNearlyEqual(Areas[Concourse].FloorHeight, 6.0, 1e-6));
	TestTrue(TEXT("The drawing's (0, 0) kept: it's on the platform"), Importer->GetDrawingSettings().bUseDrawingOrigin);

	// In plain words: the floors and heights found, the concourse drawn beside the platform to be placed over it
	const TArray<FSiteImportFinding> Findings = Importer->GetSetUpFindings();
	auto FindFinding = [&Findings](ESiteImportFix Fix) {
		return Findings.FindByPredicate([Fix](const FSiteImportFinding& Finding) { return Finding.Fix == Fix; });
	};
	const FSiteImportFinding* FloorsFound = FindFinding(ESiteImportFix::Areas);
	const FSiteImportFinding* Heights = FindFinding(ESiteImportFix::Levels);
	const FSiteImportFinding* Beside = FindFinding(ESiteImportFix::FloorShift);
	TestTrue(TEXT("Two floors, lowest first"), FloorsFound && FloorsFound->State == ESiteImportFindingState::Ok
		&& FloorsFound->Text.StartsWith(TEXT("2 floors: PLATFORM LEVEL PLAN 0 m, CONCOURSE LEVEL PLAN 6 m")));
	TestTrue(TEXT("Heights from the section"), Heights && Heights->State == ESiteImportFindingState::Ok && Heights->Text.Contains(TEXT("0 m / 3 m / 6 m / 11 m")));
	TestTrue(TEXT("The concourse to be placed over the platform"), Beside && Beside->State == ESiteImportFindingState::Check && Beside->AreaIndex == Concourse);
	TestFalse(TEXT("Nothing missing"), Findings.ContainsByPredicate([](const FSiteImportFinding& Finding) { return Finding.State == ESiteImportFindingState::Missing; }));
	TestTrue(TEXT("The section fitted along the plans' up"), Importer->GetSectionFit(Section).Direction == ESectionDirection::Up);
	Importer->SetFloorShift(Concourse, FVector2D(-100.0, 0.0));
	const FSiteImportFinding* Moved = Importer->GetSetUpFindings().FindByPredicate([](const FSiteImportFinding& Finding) { return Finding.Fix == ESiteImportFix::FloorShift; });
	TestTrue(TEXT("Shifted: said so"), Moved && Moved->State == ESiteImportFindingState::Ok);

	// Single lines in the section: the heights found but to be checked
	FDxfDrawing Lines;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(AutoSetUpStation(false), Lines, Error))) return false;
	Importer->SetDrawing(MoveTemp(Lines), TEXT("Lines.dxf"), FString());
	Importer->AutoSetUp();
	const FSiteImportFinding* Unsure = Importer->GetSetUpFindings().FindByPredicate([](const FSiteImportFinding& Finding) { return Finding.Fix == ESiteImportFix::Levels; });
	TestTrue(TEXT("Single lines: check the heights"), Unsure && Unsure->State == ESiteImportFindingState::Check);
	// The wall's top taken out by hand: the levels are no longer the ones guessed, nothing to check
	const int32 LinesSection = Importer->GetAreas().IndexOfByPredicate([](const FImportArea& Area) { return Area.Name.Contains(TEXT("SECTION")); });
	const int32 WallTop = LinesSection == INDEX_NONE ? INDEX_NONE : Importer->GetAreas()[LinesSection].SectionLevels.IndexOfByPredicate(
		[](const FSectionLevel& Level) { return FMath::IsNearlyEqual(Level.Y, -94800.0, 1.0); });
	if (!TestTrue(TEXT("...the wall's top among them"), WallTop != INDEX_NONE)) return false;
	Importer->RemoveSectionLevel(LinesSection, WallTop);
	const FSiteImportFinding* Checked = Importer->GetSetUpFindings().FindByPredicate([](const FSiteImportFinding& Finding) { return Finding.Fix == ESiteImportFix::Levels; });
	TestTrue(TEXT("Changed by hand: not flagged any more"), Checked && Checked->State == ESiteImportFindingState::Ok);
	return true;
}

namespace CrowdCrushTests {
	/** A section's columns (mm), so its view has lines enough to be found: Count pairs of verticals from X, Step apart */
	FString DxfSectionColumns(double X, double Step, int32 Count, double BottomY, double TopY) {
		FString Text;
		for (int32 Column = 0; Column < Count; ++Column) {
			const double ColumnX = X + Column * Step;
			Text += DxfLine(TEXT("A-SECT"), ColumnX, BottomY, ColumnX, TopY) + DxfLine(TEXT("A-SECT"), ColumnX + 600.0, BottomY, ColumnX + 600.0, TopY);
		}
		return Text;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportAutoSetUpFloorOrder, "CrowdCrush.SiteImport.AutoSetUp.FloorOrder", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportAutoSetUpFloorOrder::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;

	// The concourse plan drawn larger (so it's listed first), its 100 m floor over the platform's middle while the
	// platform's floor is 120 m long; the section draws the platform's slab, a second slab at 0 m under the middle 100 m
	// (a track bed's top) and the concourse's at 6 m: the concourse's floor meets both 0 m and 6 m, the platform's only
	// 0 m. Linked once in area order, the concourse would wait and stay at 0 m, the larger of two floors at 0 m
	const FString Platform = DxfViewAt(-15000, -65000, 30000, 130000) + DxfRect(TEXT("A-FLOR"), -10000, -60000, 10000, 60000)
		+ DxfText(-15000, -67500, TEXT("PLATFORM LEVEL PLAN"));
	const FString Concourse = DxfViewAt(85000, -70000, 40000, 140000, 40) + DxfRect(TEXT("A-FLOR"), 90000, -50000, 110000, 50000)
		+ DxfText(85000, -72500, TEXT("CONCOURSE LEVEL PLAN"));
	const FString Section = DxfSectionSlab(-60000, 60000, -100000) + DxfSectionSlab(-50000, 50000, -100000) + DxfSectionSlab(-50000, 50000, -94000)
		+ DxfSectionColumns(-40000.0, 16000.0, 6, -100000, -94200) + DxfText(-60000, -103000, TEXT("SECTION A-A"));
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Platform + Concourse + Section), Drawing, Error))) return false;
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("FloorOrder.dxf"), FString());
	if (!TestTrue(TEXT("Set up"), Importer->AutoSetUp())) return false;

	const TArray<FImportArea>& Areas = Importer->GetAreas();
	const int32 PlatformArea = Areas.IndexOfByPredicate([](const FImportArea& Area) { return Area.Name.Contains(TEXT("PLATFORM")); });
	const int32 ConcourseArea = Areas.IndexOfByPredicate([](const FImportArea& Area) { return Area.Name.Contains(TEXT("CONCOURSE")); });
	if (!TestTrue(TEXT("Both plans"), PlatformArea != INDEX_NONE && ConcourseArea != INDEX_NONE)) return false;
	TestTrue(TEXT("The concourse listed first (the larger view)"), ConcourseArea < PlatformArea);
	TestTrue(TEXT("The concourse given 6 m once the platform took 0 m"), Areas[ConcourseArea].IsHeightFromLevel()
		&& FMath::IsNearlyEqual(Areas[ConcourseArea].FloorHeight, 6.0, 1e-6));
	TestEqual(TEXT("The platform the main floor"), Importer->GetImportArea(), PlatformArea);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportAutoSetUpTwoSections, "CrowdCrush.SiteImport.AutoSetUp.TwoSections", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportAutoSetUpTwoSections::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;

	// The station of AutoSetUp.Station, and a cross-section B-B along the plans' right that shows only the 3 m landing
	// and the 11 m exit landing (on a ground line joining them): its own lowest level, the landing, would be its 0 m
	const FString SectionB = DxfSectionSlab(-2000, 2000, -197000) + DxfSectionSlab(98000, 102000, -189000)
		+ DxfLine(TEXT("A-SECT"), -5000, -200000, 105000, -200000) + DxfSectionColumns(20000.0, 10000.0, 9, -200000, -189500)
		+ DxfText(-5000, -203000, TEXT("SECTION B-B"));
	FString Document = AutoSetUpStation();
	Document.InsertAt(Document.Find(TEXT("0\nENDSEC"), ESearchCase::CaseSensitive, ESearchDir::FromEnd), SectionB);
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(Document, Drawing, Error))) return false;
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("TwoSections.dxf"), FString());
	if (!TestTrue(TEXT("Set up"), Importer->AutoSetUp())) return false;

	const TArray<FImportArea>& Areas = Importer->GetAreas();
	const int32 SectionArea = Areas.IndexOfByPredicate([](const FImportArea& Area) { return Area.Name.Contains(TEXT("B-B")); });
	if (!TestTrue(TEXT("Both sections found"), SectionArea != INDEX_NONE && Areas.Num() == 4)) return false;
	TArray<double> Heights;
	for (int32 Level = 0; Level < Areas[SectionArea].SectionLevels.Num(); ++Level) {
		Heights.Add(Importer->GetSectionLevelHeight(SectionArea, Level));
	}
	Heights.Sort();
	TestTrue(TEXT("B-B put on A-A's zero by the landing both show: 3 m and 11 m"), Heights.Num() == 2 && FMath::IsNearlyEqual(Heights[0], 3.0, 1e-6)
		&& FMath::IsNearlyEqual(Heights[1], 11.0, 1e-6));
	TestFalse(TEXT("...so nothing said about the sections not lining up"), Importer->GetSetUpFindings().ContainsByPredicate([](const FSiteImportFinding& Finding) {
		return Finding.Text.Contains(TEXT("may not line up"));
	}));

	// Moved by hand off A-A's zero: said
	Importer->SetSectionDatum(SectionArea, 0, 1.0);
	TestTrue(TEXT("Off A-A's zero: said to check"), Importer->GetSetUpFindings().ContainsByPredicate([SectionArea](const FSiteImportFinding& Finding) {
		return Finding.AreaIndex == SectionArea && Finding.State == ESiteImportFindingState::Check && Finding.Text.Contains(TEXT("may not line up"));
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportAutoSetUpOnePlan, "CrowdCrush.SiteImport.AutoSetUp.OnePlanAndPicture", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportAutoSetUpOnePlan::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;
	auto FindAreasFinding = [Importer]() {
		const TArray<FSiteImportFinding> Findings = Importer->GetSetUpFindings();
		const FSiteImportFinding* Finding = Findings.FindByPredicate([](const FSiteImportFinding& Each) { return Each.Fix == ESiteImportFix::Areas; });
		return Finding ? *Finding : FSiteImportFinding();
	};

	// One plan alone: set up, but to check (several views drawn touching, or in a sheet's border, come out as one)
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(DxfViewAt(0, 0, 30000, 20000) + DxfRect(TEXT("A-FLOR"), 1000, 1000, 29000, 19000)),
		Drawing, Error))) return false;
	Importer->SetDrawing(MoveTemp(Drawing), TEXT("OnePlan.dxf"), FString());
	TestFalse(TEXT("Not set up before it's asked"), Importer->HasAutoSetUpRun());
	TestTrue(TEXT("Set up"), Importer->AutoSetUp() && Importer->HasAutoSetUpRun());
	TestEqual(TEXT("One area"), Importer->GetAreas().Num(), 1);
	const FSiteImportFinding OnePlan = FindAreasFinding();
	TestTrue(TEXT("...said to check"), OnePlan.State == ESiteImportFindingState::Check && OnePlan.Text.Contains(TEXT("Only one plan")));

	// A picture: never set up by itself; the whole picture is one floor, nothing to check
	Importer->SetFloorplan(RoomImage(200, 100, 8, 40), TEXT("Room.png"));
	TestFalse(TEXT("A picture isn't set up by itself"), Importer->AutoSetUp());
	TestTrue(TEXT("...nor counted as set up"), Importer->GetAreas().IsEmpty() && !Importer->HasAutoSetUpRun());
	const FSiteImportFinding WholePicture = FindAreasFinding();
	TestTrue(TEXT("The whole picture, fine"), WholePicture.State == ESiteImportFindingState::Ok && WholePicture.Text.Contains(TEXT("whole picture")));
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportDxfAttributes, "CrowdCrush.SiteImport.Dxf.Attributes", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportDxfAttributes::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	auto Attribute = [](const TCHAR* Value, double X, double Y, int32 Flags) {
		return FString::Printf(TEXT("0\nATTRIB\n8\nS-GRID\n10\n%.3f\n20\n%.3f\n40\n300\n1\n%s\n2\nGRID\n70\n%d\n"), X, Y, Value, Flags);
	};
	// A bubble block whose own definition holds an attribute (not an insert's: never kept), inserted with a shown and a hidden one
	const FString Blocks = DxfBlock(TEXT("BUBBLE"), DxfCircle(TEXT("0"), 0, 0, 400) + Attribute(TEXT("INBLOCK"), 0, 0, 0));
	const FString Entities = DxfLine(TEXT("A-WALL"), 0, 0, 5000, 0) + DxfInsert(TEXT("S-GRID"), TEXT("BUBBLE"), 1000, 2000, 0.0, TEXT("66\n1\n"))
		+ Attribute(TEXT("A"), 850, 1850, 0).Replace(TEXT("70\n0\n"), TEXT("70\n0\n101\nEmbedded Object\n10\n9999\n20\n9999\n1\nA\n"))
		+ Attribute(TEXT("HIDDEN"), 850, 1850, 1) + TEXT("0\nSEQEND\n8\nS-GRID\n") + DxfText(3000, 3000, TEXT("TITLE"));
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities, 4, Blocks), Drawing, Error))) return false;
	if (!TestEqual(TEXT("One attribute: the insert's shown one"), Drawing.Attributes.Num(), 1)) return false;
	TestEqual(TEXT("...its value, once (not its embedded MTEXT's copy)"), Drawing.Attributes[0].Text, FString(TEXT("A")));
	TestTrue(TEXT("...where it's drawn (not where the copy is)"), Drawing.Attributes[0].Position.Equals(FVector2D(850, 1850), 1e-6));
	TestEqual(TEXT("...its layer"), Drawing.Attributes[0].Layer, FString(TEXT("S-GRID")));
	TestTrue(TEXT("Texts as before: the title only"), Drawing.Texts.Num() == 1 && Drawing.Texts[0].Text == TEXT("TITLE"));
	TestFalse(TEXT("No layer listed for the attribute's text"), Drawing.Layers.ContainsByPredicate([](const FDxfLayer& Layer) { return Layer.NumTexts > 0 && Layer.Name == TEXT("S-GRID"); }));
	return true;
}

namespace CrowdCrushTests {
	/**
	 * A plan's structural grid (mm) drawn at Offset: lines 1 and 2 (x = 5 and 15 m) with a bubble at both ends (y = 1 and
	 * 29 m), lines A and B (y = 10 and 20 m) with one at their left (x = 1 m); each bubble a circle of 0.4 m radius on S-GRID with its
	 * label's lower left in it on A-ANNO (not its middle). bAttributeBubble: line 2's lower bubble a block with its label an attribute
	 */
	FString DxfGrid(const FVector2D& Offset, bool bAttributeBubble, const FString& Extra = FString()) {
		FString Text;
		auto Bubble = [&Text, &Offset](const TCHAR* Label, double X, double Y, bool bAttribute) {
			X += Offset.X;
			Y += Offset.Y;
			if (bAttribute) {
				Text += DxfInsert(TEXT("S-GRID"), TEXT("GRID_BUBBLE"), X, Y, 0.0, TEXT("66\n1\n"))
					+ FString::Printf(TEXT("0\nATTRIB\n8\nS-GRID\n10\n%.3f\n20\n%.3f\n40\n300\n1\n%s\n2\nGRID\n70\n0\n0\nSEQEND\n8\nS-GRID\n"), X - 150, Y - 150, Label);
			} else {
				Text += DxfCircle(TEXT("S-GRID"), X, Y, 400) + FString::Printf(TEXT("0\nTEXT\n8\nA-ANNO\n10\n%.3f\n20\n%.3f\n40\n300\n1\n%s\n"), X - 150, Y - 150, Label);
			}
		};
		for (const double Y : { 1000.0, 29000.0 }) {
			Bubble(TEXT("1"), 5000, Y, false);
			Bubble(TEXT("2"), 15000, Y, bAttributeBubble && Y < 2000.0);
		}
		Bubble(TEXT("A"), 1000, 10000, false);
		Bubble(TEXT("B"), 1000, 20000, false);
		return Text + Extra;
	}

	FString DxfGridBubbleBlock() {
		return DxfBlock(TEXT("GRID_BUBBLE"), DxfCircle(TEXT("0"), 0, 0, 400));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportFloorLineUpGrid, "CrowdCrush.SiteImport.FloorLineUp.GridLabels", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportFloorLineUpGrid::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FString Label;
	TestTrue(TEXT("A grid label: A"), SiteImport::IsGridLabelText(TEXT(" a "), Label) && Label == TEXT("A"));
	TestTrue(TEXT("...12, A1, B'"), SiteImport::IsGridLabelText(TEXT("12"), Label) && SiteImport::IsGridLabelText(TEXT("A1"), Label)
		&& SiteImport::IsGridLabelText(TEXT("B'"), Label));
	TestFalse(TEXT("...not a title, a dash or nothing"), SiteImport::IsGridLabelText(TEXT("PLATFORM"), Label) || SiteImport::IsGridLabelText(TEXT("A-1"), Label)
		|| SiteImport::IsGridLabelText(TEXT(""), Label) || SiteImport::IsGridLabelText(TEXT("'"), Label));

	// The reference plan at (0, 0); the floor's drawn 100 m right and 0.5 m up, with a label of its own (C) and its A drawn twice, once at a wrong place
	const FString FloorExtra = DxfCircle(TEXT("S-GRID"), 101000, 25500, 400) + DxfText(100850, 25350, TEXT("A"), 300)
		+ DxfCircle(TEXT("S-GRID"), 125000, 10500, 400) + DxfText(124850, 10350, TEXT("C"), 300)
		+ DxfText(110000, 15000, TEXT("UP"), 300);	// not in a bubble, not on a grid layer: not a label
	const FString Entities = DxfViewAt(-2000, -2000, 34000, 34000) + DxfGrid(FVector2D::ZeroVector, false)
		+ DxfViewAt(98000, -1500, 34000, 34000) + DxfGrid(FVector2D(100000, 500), true, FloorExtra);
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities, 4, DxfGridBubbleBlock()), Drawing, Error))) return false;
	const double MetresPerUnit = 0.001;
	const TArray<FGridLabel> Reference = SiteImport::FindGridLabels(Drawing, FBox2D(FVector2D(-3000, -3000), FVector2D(33000, 33000)), MetresPerUnit);
	const TArray<FGridLabel> Floor = SiteImport::FindGridLabels(Drawing, FBox2D(FVector2D(97000, -2500), FVector2D(133000, 33500)), MetresPerUnit);
	TestEqual(TEXT("The reference's six bubbles"), Reference.Num(), 6);
	TestEqual(TEXT("The floor's six, its A again and its C (the attribute's one too)"), Floor.Num(), 8);
	TestTrue(TEXT("...each at its bubble's middle, not its text's corner"), Reference.ContainsByPredicate([](const FGridLabel& Each) {
		return Each.Text == TEXT("1") && Each.Point.Equals(FVector2D(5000, 1000), 1e-6);
	}));
	TestTrue(TEXT("...the attribute's at its block's circle"), Floor.ContainsByPredicate([](const FGridLabel& Each) {
		return Each.Text == TEXT("2") && Each.Point.Equals(FVector2D(115000, 1500), 1e-6);
	}));
	const FVector2D PerUnit = SiteImport::GetDrawingMetresPerSourceUnit(MetresPerUnit);
	const FFloorShiftResult Found = SiteImport::FindShiftFromGridLabels(Floor, Reference, PerUnit);
	TestTrue(FString::Printf(TEXT("Lined up 100 m left, 0.5 m down (%.4f, %.4f)"), Found.OffsetMetres.X, Found.OffsetMetres.Y),
		Found.IsFound() && Found.OffsetMetres.Equals(FVector2D(-100.0, -0.5), 1e-4));
	TestEqual(TEXT("...by its four labels on both (not C; the wrong A doesn't count twice)"), Found.NumAgreeingGroups, 4);

	// A grid layer's texts with no bubbles: their positions
	FDxfDrawing Layered;
	const FString LayeredEntities = DxfViewAt(-2000, -2000, 34000, 34000) + DxfViewAt(98000, -2000, 34000, 34000)
		+ FString(TEXT("0\nTEXT\n8\nA-GRID\n10\n5000\n20\n1000\n40\n300\n1\n1\n0\nTEXT\n8\nA-GRID\n10\n1000\n20\n10000\n40\n300\n1\nA\n"))
		+ FString(TEXT("0\nTEXT\n8\nA-GRID\n10\n105000\n20\n1000\n40\n300\n1\n1\n0\nTEXT\n8\nA-GRID\n10\n101000\n20\n10000\n40\n300\n1\nA\n"));
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(LayeredEntities), Layered, Error))) return false;
	const FFloorShiftResult ByLayer = SiteImport::FindShiftFromGridLabels(
		SiteImport::FindGridLabels(Layered, FBox2D(FVector2D(97000, -3000), FVector2D(133000, 33000)), MetresPerUnit),
		SiteImport::FindGridLabels(Layered, FBox2D(FVector2D(-3000, -3000), FVector2D(33000, 33000)), MetresPerUnit), PerUnit);
	TestTrue(TEXT("A grid layer's labels line it up"), ByLayer.IsFound() && ByLayer.NumAgreeingGroups == 2 && ByLayer.OffsetMetres.Equals(FVector2D(-100.0, 0.0), 1e-6));

	// One label: found, by one; the same label twice on the floor with one on the reference: no telling which
	const TArray<FGridLabel> One = { { TEXT("1"), FVector2D(105000, 1000) } };
	const TArray<FGridLabel> OneReference = { { TEXT("1"), FVector2D(5000, 1000) } };
	const FFloorShiftResult ByOne = SiteImport::FindShiftFromGridLabels(One, OneReference, PerUnit);
	TestTrue(TEXT("One label: found by one"), ByOne.IsFound() && ByOne.NumAgreeingGroups == 1);
	const TArray<FGridLabel> Twice = { { TEXT("1"), FVector2D(105000, 1000) }, { TEXT("1"), FVector2D(105000, 29000) } };
	TestFalse(TEXT("Twice on the floor, once on the reference: not unique"), SiteImport::FindShiftFromGridLabels(Twice, OneReference, PerUnit).IsFound());
	TestFalse(TEXT("No labels: nothing"), SiteImport::FindShiftFromGridLabels(TArray<FGridLabel>(), OneReference, PerUnit).IsFound());

	// A line-up is kept only if the plans, moved by their shifts, overlap (stacked floors do)
	const FBox2D ReferenceBox(FVector2D(-3000, -3000), FVector2D(33000, 33000)), FloorBox(FVector2D(97000, -2500), FVector2D(133000, 33500));
	TestTrue(TEXT("Moved 100 m left: over the reference"), SiteImport::DoShiftedPlansOverlap(FloorBox, FVector2D(-100.0, -0.5), ReferenceBox,
		FVector2D::ZeroVector, PerUnit));
	TestTrue(TEXT("...also with both moved alike"), SiteImport::DoShiftedPlansOverlap(FloorBox, FVector2D(-90.0, 0.0), ReferenceBox,
		FVector2D(10.0, 0.5), PerUnit));
	TestFalse(TEXT("Moved 30 m only: still beside it"), SiteImport::DoShiftedPlansOverlap(FloorBox, FVector2D(-30.0, 0.0), ReferenceBox,
		FVector2D::ZeroVector, PerUnit));
	TestFalse(TEXT("No units: no"), SiteImport::DoShiftedPlansOverlap(FloorBox, FVector2D(-100.0, 0.0), ReferenceBox, FVector2D::ZeroVector,
		FVector2D::ZeroVector));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportFloorLineUpCopies, "CrowdCrush.SiteImport.FloorLineUp.OutlineCopies", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportFloorLineUpCopies::RunTest(const FString& Parameters) {
	auto Box = [](double X, double Y, double Length, double Width, double Yaw) {
		FWallBox Made;
		Made.BottomCentre = FVector(X, Y, 0.0);
		Made.Size = FVector(Length, Width, 1.0);
		Made.Yaw = Yaw;
		return Made;
	};
	// Two escalators side by side and one across, on the reference; the floor's two copies 40 m along world Y and 0.5 m along
	// X (one drawn from its other end), one the same size elsewhere, one a little longer, one turned
	const TArray<FWallBox> Reference = { Box(10, 5, 12, 1.6, 0), Box(10, 8, 12, 1.6, 0), Box(30, 20, 12, 1.6, 90) };
	const TArray<FWallBox> Floor = { Box(10.5, 45, 12, 1.6, 0), Box(10.5, 48, 12, 1.6, 180), Box(60, 70, 12, 1.6, 0), Box(30.5, 60, 13, 1.6, 90),
		Box(30.5, 60, 12, 1.6, 45) };
	const FFloorShiftResult Found = SiteImport::FindShiftFromOutlineCopies(Floor, Reference);
	// World (-0.5, -40) is the plan's 40 m left, 0.5 m down
	TestTrue(FString::Printf(TEXT("Lined up by its copies (%.3f, %.3f)"), Found.OffsetMetres.X, Found.OffsetMetres.Y),
		Found.IsFound() && Found.OffsetMetres.Equals(FVector2D(-40.0, -0.5), 1e-6));
	TestEqual(TEXT("...two of them"), Found.NumAgreeingGroups, 2);
	TestTrue(TEXT("The shift for a world offset: GetFloorOffsetMetres the other way"), SiteImport::GetShiftForWorldOffset(FVector2D(1, 2)).Equals(FVector2D(2, 1)));
	// One escalator each, of the same size: found, by one; two alike on the floor and one on the reference: not unique
	TestTrue(TEXT("One each: by one"), SiteImport::FindShiftFromOutlineCopies({ Floor[0] }, { Reference[0] }).NumAgreeingGroups == 1);
	TestFalse(TEXT("Two alike on the floor, one on the reference: no telling"), SiteImport::FindShiftFromOutlineCopies({ Floor[0], Floor[2] }, { Reference[0] }).IsFound());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportAutoSetUpLineUp, "CrowdCrush.SiteImport.AutoSetUp.LineUp", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportAutoSetUpLineUp::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;
	// AutoSetUpStation's concourse is drawn 100 m right of the platform. A grid at the same true places on both
	// (bubbles on S-GRID, labels in them), all of it or one label; or two escalators drawn on both
	auto Bubble = [](const TCHAR* Label, double X, double Y) {
		return DxfCircle(TEXT("S-GRID"), X, Y, 400) + DxfText(X - 150, Y - 150, Label, 300);
	};
	FString Grid, OneLabel, Escalators;
	for (const double Offset : { 0.0, 100000.0 }) {
		Grid += Bubble(TEXT("1"), Offset - 5000, -52000) + Bubble(TEXT("1"), Offset - 5000, 52000) + Bubble(TEXT("2"), Offset + 5000, -52000)
			+ Bubble(TEXT("A"), Offset - 12000, -20000) + Bubble(TEXT("B"), Offset - 12000, 20000);
		OneLabel += Bubble(TEXT("1"), Offset - 5000, -52000);
		Escalators += DxfRect(TEXT("A-ESCL"), Offset - 3000, 10000, Offset - 1400, 22000) + DxfRect(TEXT("A-ESCL"), Offset + 1400, 10000, Offset + 3000, 22000);
	}
	auto SetUp = [this, Importer](const FString& Extra) {
		FDxfDrawing Drawing;
		FString Error;
		if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(AutoSetUpStation(true, Extra), Drawing, Error))) return false;
		Importer->SetDrawing(MoveTemp(Drawing), TEXT("Station.dxf"), FString());
		return TestTrue(TEXT("Set up"), Importer->AutoSetUp()) && TestEqual(TEXT("Three areas"), Importer->GetAreas().Num(), 3);
	};
	auto FindArea = [Importer](const TCHAR* Word) {
		return Importer->GetAreas().IndexOfByPredicate([Word](const FImportArea& Area) { return Area.Name.Contains(Word); });
	};
	auto GetShiftFinding = [Importer]() {
		const TArray<FSiteImportFinding> Findings = Importer->GetSetUpFindings();
		const FSiteImportFinding* Finding = Findings.FindByPredicate([](const FSiteImportFinding& Each) { return Each.Fix == ESiteImportFix::FloorShift; });
		return Finding ? *Finding : FSiteImportFinding();
	};

	if (!SetUp(Grid)) return false;
	const int32 Platform = FindArea(TEXT("PLATFORM")), Concourse = FindArea(TEXT("CONCOURSE"));
	if (!TestTrue(TEXT("Both plans"), Platform != INDEX_NONE && Concourse != INDEX_NONE)) return false;
	TestTrue(FString::Printf(TEXT("The concourse put over the platform (%.3f, %.3f)"), Importer->GetAreas()[Concourse].Shift.X, Importer->GetAreas()[Concourse].Shift.Y),
		Importer->GetAreas()[Concourse].Shift.Equals(FVector2D(-100.0, 0.0), 1e-6));
	TestTrue(TEXT("...the platform, the main floor, not moved"), Importer->GetImportArea() == Platform && Importer->GetAreas()[Platform].Shift.IsNearlyZero(1e-9));
	TestTrue(TEXT("...the heights as before"), FMath::IsNearlyEqual(Importer->GetAreas()[Concourse].FloorHeight, 6.0, 1e-6));
	FSiteImportFinding Finding = GetShiftFinding();
	TestTrue(FString::Printf(TEXT("Said: by its grid labels (%s)"), *Finding.Text), Finding.State == ESiteImportFindingState::Ok && Finding.AreaIndex == Concourse
		&& Finding.Text.Contains(TEXT("by 4 grid labels")));

	// Lined up onto the import area: the concourse as the main floor (where it's drawn), the platform moved onto it
	Importer->SetFloorShift(Concourse, FVector2D::ZeroVector);
	Importer->SetFloorShift(Platform, FVector2D(3.0, 3.0));
	Importer->SetImportArea(Concourse);
	FString Message;
	TestEqual(TEXT("Lining up again: one floor"), Importer->LineUpFloors(&Message), 1);
	TestTrue(TEXT("...the platform onto the concourse"), Importer->GetAreas()[Platform].Shift.Equals(FVector2D(100.0, 0.0), 1e-6)
		&& Importer->GetAreas()[Concourse].Shift.IsNearlyZero(1e-9));
	TestTrue(FString::Printf(TEXT("...said (%s)"), *Message), Message.Contains(TEXT("by 4 grid labels")));
	Importer->SetFloorShift(Concourse, FVector2D(1.0, 0.0));
	Finding = GetShiftFinding();
	TestTrue(FString::Printf(TEXT("The concourse it was lined up onto moved by hand: the platform not said lined up (%s)"), *Finding.Text),
		Finding.AreaIndex == Platform && !Finding.Text.Contains(TEXT("lined up")));

	// Typed afterwards: the user's
	Importer->SetImportArea(Platform);
	Importer->SetFloorShift(Platform, FVector2D::ZeroVector);
	Importer->SetFloorShift(Concourse, FVector2D(-99.0, 0.0));
	Finding = GetShiftFinding();
	TestTrue(FString::Printf(TEXT("A shift typed: said as moved (%s)"), *Finding.Text), Finding.State == ESiteImportFindingState::Ok && Finding.Text.Contains(TEXT("moved")));

	// One label only: lined up, to check
	if (!SetUp(OneLabel)) return false;
	TestTrue(TEXT("One label: lined up"), Importer->GetAreas()[FindArea(TEXT("CONCOURSE"))].Shift.Equals(FVector2D(-100.0, 0.0), 1e-6));
	Finding = GetShiftFinding();
	TestTrue(FString::Printf(TEXT("...to check (%s)"), *Finding.Text), Finding.State == ESiteImportFindingState::Check && Finding.Text.Contains(TEXT("one grid label")));

	// No grid: the escalators drawn on both
	if (!SetUp(Escalators)) return false;
	TestTrue(FString::Printf(TEXT("By the escalators (%.3f, %.3f)"), Importer->GetAreas()[FindArea(TEXT("CONCOURSE"))].Shift.X,
		Importer->GetAreas()[FindArea(TEXT("CONCOURSE"))].Shift.Y), Importer->GetAreas()[FindArea(TEXT("CONCOURSE"))].Shift.Equals(FVector2D(-100.0, 0.0), 1e-6));
	Finding = GetShiftFinding();
	TestTrue(FString::Printf(TEXT("...said so (%s)"), *Finding.Text), Finding.State == ESiteImportFindingState::Ok && Finding.Text.Contains(TEXT("2 escalators drawn on both plans")));

	// Neither: drawn beside, to set by hand, as before
	if (!SetUp(FString())) return false;
	TestTrue(TEXT("Nothing to line up by: not moved"), Importer->GetAreas()[FindArea(TEXT("CONCOURSE"))].Shift.IsNearlyZero(1e-9));
	TestTrue(TEXT("...said to set"), GetShiftFinding().State == ESiteImportFindingState::Check);
	TestEqual(TEXT("...and lining up by hand says why not"), Importer->LineUpFloors(&Message), 0);
	TestTrue(FString::Printf(TEXT("...(%s)"), *Message), Message.Contains(TEXT("Align floors")));

	// Three plans: the concourse framed larger, so it's the first plan and the platform is lined up onto it, and a
	// mezzanine drawn further right with nothing to line it up by. The platform (lowest) the main floor: the concourse
	// moved instead, the mezzanine left where it's drawn, still to be set
	const FString Mezzanine = DxfViewAt(285000, -55000, 30000, 110000) + DxfRect(TEXT("A-FLOR"), 290000, -30000, 310000, 30000)
		+ DxfText(285000, -57500, TEXT("MEZZANINE LEVEL PLAN"));
	FDxfDrawing ThreePlans;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(AutoSetUpStation(true, Grid + DxfRect(TEXT("A-ANNO"), 82000, -58000, 118000, 58000) + Mezzanine),
		ThreePlans, Error))) return false;
	Importer->SetDrawing(MoveTemp(ThreePlans), TEXT("ThreePlans.dxf"), FString());
	if (!TestTrue(TEXT("Set up"), Importer->AutoSetUp())) return false;
	const TArray<FImportArea>& Areas = Importer->GetAreas();
	const int32 ThreePlatform = FindArea(TEXT("PLATFORM")), ThreeConcourse = FindArea(TEXT("CONCOURSE")), ThreeMezzanine = FindArea(TEXT("MEZZANINE"));
	if (!TestTrue(TEXT("Its three plans"), ThreePlatform != INDEX_NONE && ThreeConcourse != INDEX_NONE && ThreeMezzanine != INDEX_NONE)) return false;
	TestEqual(TEXT("The concourse the first plan"), SiteImport::GetFloorAreaIndices(Areas)[0], ThreeConcourse);
	TestEqual(TEXT("The platform the main floor"), Importer->GetImportArea(), ThreePlatform);
	TestTrue(TEXT("...not moved"), Areas[ThreePlatform].Shift.IsNearlyZero(1e-9));
	TestTrue(FString::Printf(TEXT("The concourse moved over it (%.3f, %.3f)"), Areas[ThreeConcourse].Shift.X, Areas[ThreeConcourse].Shift.Y),
		Areas[ThreeConcourse].Shift.Equals(FVector2D(-100.0, 0.0), 1e-6));
	TestTrue(TEXT("The mezzanine left as drawn"), Areas[ThreeMezzanine].Shift.IsNearlyZero(1e-9));
	const TArray<FSiteImportFinding> Findings = Importer->GetSetUpFindings();
	auto FindShiftFindingFor = [&Findings](int32 AreaIndex) {
		const FSiteImportFinding* Found = Findings.FindByPredicate([AreaIndex](const FSiteImportFinding& Each) {
			return Each.Fix == ESiteImportFix::FloorShift && Each.AreaIndex == AreaIndex;
		});
		return Found ? *Found : FSiteImportFinding();
	};
	Finding = FindShiftFindingFor(ThreeConcourse);
	TestTrue(FString::Printf(TEXT("The line-up turned round: the concourse lined up over the platform (%s)"), *Finding.Text),
		Finding.State == ESiteImportFindingState::Ok && Finding.Text.Contains(TEXT("lined up over PLATFORM LEVEL PLAN by 4 grid labels")));
	Finding = FindShiftFindingFor(ThreeMezzanine);
	TestTrue(FString::Printf(TEXT("The mezzanine still to be set (%s)"), *Finding.Text), Finding.State == ESiteImportFindingState::Check
		&& Finding.Text.Contains(TEXT("drawn beside")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportAutoSetUpPunggolCoast, "CrowdCrush.SiteImport.AutoSetUp.PunggolCoast", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportAutoSetUpPunggolCoast::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	FTestWorld TestWorld;
	USiteImportSubsystem* Importer = TestWorld.World->GetSubsystem<USiteImportSubsystem>();
	if (!TestNotNull(TEXT("Site import exists"), Importer)) return false;
	const FString Path = USiteImportSubsystem::GetFloorplanDirectory() / TEXT("PunggolCoast.dxf");
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("Opens %s (%s)"), *Path, *Error), Importer->LoadFloorplan(Path, Error))) return false;
	if (!TestTrue(TEXT("Set up"), Importer->AutoSetUp())) return false;

	const TArray<FImportArea>& Areas = Importer->GetAreas();
	for (const FImportArea& Area : Areas) {
		AddInfo(FString::Printf(TEXT("Area %s (%s) %.2f m, %d levels"), *Area.Name, SiteImport::GetAreaKindName(Area.Kind), Area.FloorHeight, Area.SectionLevels.Num()));
	}
	const int32 Platform = Areas.IndexOfByPredicate([](const FImportArea& Area) { return Area.Name.Contains(TEXT("PLATFORM")); });
	const int32 Concourse = Areas.IndexOfByPredicate([](const FImportArea& Area) { return Area.Name.Contains(TEXT("CONCOURSE")); });
	const int32 Section = Areas.IndexOfByPredicate([](const FImportArea& Area) { return Area.Name.Contains(TEXT("SECTION")); });
	if (!TestTrue(TEXT("Its two plans and SECTION A-A"), Areas.Num() == 3 && Platform != INDEX_NONE && Concourse != INDEX_NONE && Section != INDEX_NONE)) return false;
	TestEqual(TEXT("The platform the main floor"), Importer->GetImportArea(), Platform);
	TestTrue(TEXT("...at 0 m"), FMath::IsNearlyZero(Areas[Platform].FloorHeight, 0.01));
	TestTrue(TEXT("The concourse at 6 m"), FMath::IsNearlyEqual(Areas[Concourse].FloorHeight, 6.0, 0.01));
	TArray<double> Heights;
	for (int32 Level = 0; Level < Areas[Section].SectionLevels.Num(); ++Level) {
		Heights.Add(Importer->GetSectionLevelHeight(Section, Level));
	}
	Heights.Sort();
	AddInfo(FString::Printf(TEXT("Levels: %s"), *FString::JoinBy(Heights, TEXT(" / "), [](double Height) { return FString::Printf(TEXT("%.2f"), Height); })));
	const TArray<double> Expected = { 0.0, 3.0, 6.0, 11.0, 16.0 };
	if (TestEqual(TEXT("Its five floor levels"), Heights.Num(), Expected.Num())) {
		for (int32 Index = 0; Index < Expected.Num(); ++Index) {
			TestTrue(FString::Printf(TEXT("...%.0f m"), Expected[Index]), FMath::IsNearlyEqual(Heights[Index], Expected[Index], 0.01));
		}
	}
	TestTrue(TEXT("The drawing's (0, 0): it's the station's"), Importer->GetDrawingSettings().bUseDrawingOrigin);

	// The concourse (drawn 40 m right of true) put over the platform by its S-GRID labels, the platform where it's drawn
	const TArray<FSiteImportFinding> Findings = Importer->GetSetUpFindings();
	for (const FSiteImportFinding& Finding : Findings) {
		AddInfo(FString::Printf(TEXT("Found (%d): %s"), int32(Finding.State), *Finding.Text));
	}
	TestTrue(FString::Printf(TEXT("The concourse lined up 40 m left (%.3f, %.3f)"), Areas[Concourse].Shift.X, Areas[Concourse].Shift.Y),
		Areas[Concourse].Shift.Equals(FVector2D(-40.0, 0.0), 0.01));
	TestTrue(TEXT("...the platform not moved"), Areas[Platform].Shift.IsNearlyZero(1e-6));
	TestTrue(FString::Printf(TEXT("...said so: by its grid labels (%s)"), *FString::JoinBy(Findings, TEXT(" | "), [](const FSiteImportFinding& Finding) { return Finding.Text; })),
		Findings.ContainsByPredicate([Concourse](const FSiteImportFinding& Finding) {
		return Finding.Fix == ESiteImportFix::FloorShift && Finding.AreaIndex == Concourse && Finding.State == ESiteImportFindingState::Ok
			&& Finding.Text.Contains(TEXT("5 grid labels"));
	}));
	TestFalse(TEXT("Nothing to check or missing"), Findings.ContainsByPredicate([](const FSiteImportFinding& Finding) {
		return Finding.State != ESiteImportFindingState::Ok;
	}));

	// The station's objects, as the team's layout has them
	Importer->UpdatePreview(true);
	if (!TestTrue(FString::Printf(TEXT("Builds (%s)"), *Importer->GetPreviewMessage()), Importer->IsPreviewOk())) return false;
	const FSiteImportObjectCounts Objects = USiteImportSubsystem::CountObjectsByKind(Importer->GetPreviewObjects());
	int32 Spawners = 0;
	for (const FDxfLabelPoint& Point : Importer->GetPreviewLabelPoints()) {
		Spawners += Point.bSpawner ? 1 : 0;
	}
	AddInfo(FString::Printf(TEXT("Would place %s"), *Importer->GetPreviewCountsText()));
	// Its 13 wall outlines overlap at the corners: the wall builder gives 17 pieces, as it did when set up by hand
	TestEqual(TEXT("17 walls"), Importer->GetPreviewWallCount(), 17);
	TestEqual(TEXT("7 slabs"), Importer->GetPreviewSlabCount(), 7);
	TestEqual(TEXT("7 barriers"), Objects.Barriers, 7);
	TestEqual(TEXT("13 pillars"), Objects.Pillars, 13);
	TestEqual(TEXT("11 boxes"), Objects.Boxes, 11);
	TestEqual(TEXT("3 stairs (A-STAIR), not boxes"), Objects.Stairs, 3);
	TestEqual(TEXT("12 gantries"), Objects.Gantries, 12);
	TestEqual(TEXT("8 escalators"), Objects.Escalators, 8);
	TestEqual(TEXT("7 spawners"), Spawners, 7);
	TestEqual(TEXT("28 waypoints"), Importer->GetPreviewLabelPoints().Num() - Spawners, 28);
	// The stairs as the team's (StationLayouts/PunggolCoast.json): two from the platform up to the 3 m landing, one from it up to the concourse
	TArray<FString> Flights;
	for (const FDxfObject& Object : Importer->GetPreviewObjects()) {
		if (Object.Role == EDxfLayerRole::Stairs) {
			Flights.Add(FString::Printf(TEXT("%.0f-%.0f"), Object.Box.BottomCentre.Z, Object.Box.BottomCentre.Z + Object.Box.Size.Z));
			TestFalse(TEXT("...each settled"), Object.bDirectionUnknown);
		}
	}
	Flights.Sort();
	TestEqual(TEXT("...0 to 3 m twice, 3 to 6 m once"), FString::Join(Flights, TEXT(", ")), FString(TEXT("0-3, 0-3, 3-6")));

	// Placed as the team's: Boxes tipped up where each stair's slab goes (GetStairPlacement)
	FString Message;
	const bool bGenerated = Importer->Generate(Message);
	if (!TestTrue(FString::Printf(TEXT("Generates (%s)"), *Message), bGenerated)) return false;
	int32 Tipped = 0;
	for (const AActor* Actor : Importer->GetGeneratedActors()) {
		if (FMath::Abs(Actor->GetActorRotation().Pitch) < 1.0) {
			continue;
		}
		++Tipped;
		TestTrue(TEXT("...each where its stair's slab goes"), Importer->GetPreviewObjects().ContainsByPredicate([Actor](const FDxfObject& Object) {
			const FStairPlacement Placement = SiteImport::GetStairPlacement(Object.Box);
			return Object.Role == EDxfLayerRole::Stairs && Actor->GetActorLocation().Equals(Placement.CentreMetres * 100.0, 1.0)
				&& FMath::IsNearlyEqual(Actor->GetActorRotation().Pitch, Placement.PitchDegrees, 0.1)
				&& FMath::IsNearlyEqual(Actor->GetActorRotation().Yaw, FRotator::NormalizeAxis(Object.Box.Yaw), 0.1);
		}));
	}
	TestEqual(TEXT("Three tipped Boxes placed"), Tipped, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushSiteImportStairs, "CrowdCrush.SiteImport.Stairs", CC_TEST_FLAGS)
bool FCrowdCrushSiteImportStairs::RunTest(const FString& Parameters) {
	using namespace CrowdCrushTests;
	// Guessed by name: STAIR anywhere, RAMP or STRS as a part of it (not inside a word); before equipment and escalators;
	// never a stair core's walls
	FDxfDrawing Named;
	for (const TCHAR* Name : { TEXT("A-WALL"), TEXT("A-STAIR"), TEXT("A-FLOR-STRS"), TEXT("RAMP"), TEXT("TRAMPOLINE"), TEXT("A-WALL-STAIR"),
		TEXT("A-STAIR-ESC"), TEXT("A-EQPM-STAIR") }) {
		Named.Layers.Add({ Name, 1, 0 });
	}
	const TArray<FDxfLayerRole> Guessed = SiteImport::GuessLayerRoles(Named);
	auto RoleOf = [&Guessed](const TCHAR* Name) {
		const FDxfLayerRole* Role = Guessed.FindByPredicate([Name](const FDxfLayerRole& Each) { return Each.Layer == Name; });
		return Role ? Role->Role : EDxfLayerRole::Ignore;
	};
	TestTrue(TEXT("A-STAIR, A-FLOR-STRS and RAMP are stairs"), RoleOf(TEXT("A-STAIR")) == EDxfLayerRole::Stairs
		&& RoleOf(TEXT("A-FLOR-STRS")) == EDxfLayerRole::Stairs && RoleOf(TEXT("RAMP")) == EDxfLayerRole::Stairs);
	TestTrue(TEXT("...not TRAMPOLINE"), RoleOf(TEXT("TRAMPOLINE")) == EDxfLayerRole::Ignore);
	TestTrue(TEXT("A stair core's walls stay walls"), RoleOf(TEXT("A-WALL-STAIR")) == EDxfLayerRole::Walls);
	TestTrue(TEXT("An escape stair and equipment's stair are stairs"), RoleOf(TEXT("A-STAIR-ESC")) == EDxfLayerRole::Stairs
		&& RoleOf(TEXT("A-EQPM-STAIR")) == EDxfLayerRole::Stairs);
	TestEqual(TEXT("Saved by name"), FString(SiteImport::GetLayerRoleName(EDxfLayerRole::Stairs)), FString(TEXT("Stairs")));

	// Made from a rectangle and from a block on a Stairs layer; a tread (narrower than a flight) isn't one
	const FString Blocks = DxfBlock(TEXT("FLIGHT"), DxfRect(TEXT("0"), -2795, -1400, 2795, 1400));
	const FString Entities = DxfViewAt(-20000, -20000, 40000, 40000) + DxfRect(TEXT("A-STAIR"), 0, 0, 5590, 2800)
		+ DxfInsert(TEXT("A-STAIR"), TEXT("FLIGHT"), 10000, 10000, 90.0) + DxfRect(TEXT("A-STAIR"), 0, 5000, 2800, 5300);
	FDxfDrawing Drawing;
	FString Error;
	if (!TestTrue(TEXT("Parses"), SiteImport::ParseDxf(DxfDocument(Entities, 4, Blocks), Drawing, Error))) return false;
	FDxfSettings Settings;
	Settings.bUseDrawingOrigin = true;
	SiteImport::InitLayerRoles(Drawing, Settings);
	const FDxfObjectsResult Built = SiteImport::BuildObjectsFromDxf(Drawing, Settings, 5.8);
	TArray<const FDxfObject*> BuiltStairs;
	for (const FDxfObject& Object : Built.Objects) {
		if (Object.Role == EDxfLayerRole::Stairs) {
			BuiltStairs.Add(&Object);
		}
	}
	TestEqual(TEXT("Two stairs: the rectangle and the block, not the tread"), BuiltStairs.Num(), 2);
	for (const FDxfObject* Stair : BuiltStairs) {
		TestTrue(TEXT("...each along its longer side"), FMath::IsNearlyEqual(Stair->Box.Size.X, 5.59, 0.01) && FMath::IsNearlyEqual(Stair->Box.Size.Y, 2.8, 0.01));
	}

	// As PunggolCoast's (world metres): a platform at 0 m, a 3 m landing over its middle (X -3.5..3.5), the concourse at
	// 6 m beside it (Y 11.5..35)
	auto Slab = [](double MinX, double MaxX, double MinY, double MaxY, double Top) {
		FWallBox Box;
		Box.BottomCentre = FVector((MinX + MaxX) * 0.5, (MinY + MaxY) * 0.5, Top - SiteImport::SlabThicknessMetres);
		Box.Size = FVector(MaxX - MinX, MaxY - MinY, SiteImport::SlabThicknessMetres);
		return Box;
	};
	const FWallBox Platform = Slab(-70.3, 70.3, -11.4, 11.4, 0.0);
	const FWallBox Landing = Slab(-3.5, 3.5, 2.8, 6.4, 3.0);
	const FWallBox Concourse = Slab(-55.0, 55.0, 11.5, 35.0, 6.0);
	auto Stair = [](double CentreX, double CentreY, double Yaw, double Run, double Width, double FloorHeight = 0.0) {
		FDxfObject Object;
		Object.Role = EDxfLayerRole::Stairs;
		Object.Box.BottomCentre = FVector(CentreX, CentreY, FloorHeight);
		Object.Box.Size = FVector(Run, Width, 0.0);
		Object.Box.Yaw = Yaw;
		return Object;
	};
	auto Resolve = [](TArray<FDxfObject>& Objects, TArray<int32> AreaIndices, TConstArrayView<FWallBox> Slabs) {
		if (AreaIndices.IsEmpty()) {
			AreaIndices.Init(0, Objects.Num());
		}
		return SiteImport::ResolveStairs(Objects, AreaIndices, Slabs);
	};
	TArray<FDxfObject> Objects = {
		Stair(-6.245, 4.3, 180.0, 5.59, 2.8),	// drawn pointing at the platform: turned to point up
		Stair(0.0, 8.705, 90.0, 5.59, 3.0),
		Stair(30.0, 0.0, 0.0, 5.0, 2.0),
	};
	FDxfObject Box;
	Box.Role = EDxfLayerRole::Boxes;
	Objects.Add(Box);
	FStairResolveCounts Counts = Resolve(Objects, {}, { Platform, Landing, Concourse });
	TestEqual(TEXT("The open-floor one laid flat"), Counts.LeftFlat, 1);
	TestTrue(TEXT("Platform to landing: foot 0 m, 3 m up, pointing at the landing (+X)"), FMath::IsNearlyZero(Objects[0].Box.BottomCentre.Z, 1e-6)
		&& FMath::IsNearlyEqual(Objects[0].Box.Size.Z, 3.0, 1e-6) && FMath::IsNearlyZero(FRotator::NormalizeAxis(Objects[0].Box.Yaw), 1e-6)
		&& !Objects[0].bDirectionUnknown);
	TestTrue(TEXT("Landing to concourse: foot 3 m, 3 m up, pointing at the concourse (+Y)"), FMath::IsNearlyEqual(Objects[1].Box.BottomCentre.Z, 3.0, 1e-6)
		&& FMath::IsNearlyEqual(Objects[1].Box.Size.Z, 3.0, 1e-6) && FMath::IsNearlyEqual(Objects[1].Box.Yaw, 90.0, 1e-6));
	TestTrue(TEXT("Open floor: flat, to check"), Objects[2].bDirectionUnknown && FMath::IsNearlyZero(Objects[2].Box.Size.Z, 1e-6));
	TestTrue(TEXT("Other objects left alone"), !Objects[3].bDirectionUnknown && Objects[3].Box.Size.IsZero());

	// The floor above's edge over a flight's top (its void): too steep to be its top, the landing is
	TArray<FDxfObject> UnderVoid = { Stair(-6.245, 4.3, 0.0, 5.59, 2.8) };
	Resolve(UnderVoid, {}, { Platform, Landing, Slab(-3.5, 30.0, 0.0, 10.0, 6.0) });
	TestTrue(TEXT("Under a void's edge: still 0 to 3 m, not 0 to 6 m (47 degrees)"), FMath::IsNearlyEqual(UnderVoid[0].Box.Size.Z, 3.0, 1e-6));

	// Both ends arrive (a 1 m landing at one, the 3 m landing at the other): the higher is the top, the lower its foot
	TArray<FDxfObject> BothEnds = { Stair(-6.245, 4.3, 0.0, 5.59, 2.8) };
	Resolve(BothEnds, {}, { Platform, Landing, Slab(-12.0, -8.8, 2.8, 6.4, 1.0) });
	TestTrue(TEXT("Both ends arrive: 1 to 3 m"), FMath::IsNearlyEqual(BothEnds[0].Box.BottomCentre.Z, 1.0, 1e-6)
		&& FMath::IsNearlyEqual(BothEnds[0].Box.Size.Z, 2.0, 1e-6));

	// Wider than its run (6 m wide, 5 m up the run along Y): settled along its shorter side
	TArray<FDxfObject> Wide = { Stair(0.0, -5.0, 0.0, 6.0, 5.0) };
	Resolve(Wide, {}, { Platform, Slab(-3.0, 3.0, -2.5, 2.0, 3.0) });
	TestTrue(TEXT("Wide: up its shorter side (+Y), 5 m run, 6 m wide"), FMath::IsNearlyEqual(Wide[0].Box.Yaw, 90.0, 1e-6)
		&& FMath::IsNearlyEqual(Wide[0].Box.Size.X, 5.0, 1e-6) && FMath::IsNearlyEqual(Wide[0].Box.Size.Y, 6.0, 1e-6)
		&& FMath::IsNearlyEqual(Wide[0].Box.Size.Z, 3.0, 1e-6));

	// A tread drawn inside the flight's outline: left out. The same flight on the concourse's plan too: the upper's left out
	TArray<FDxfObject> Copies = { Stair(0.0, 8.705, 90.0, 5.59, 3.0), Stair(0.0, 8.0, 90.0, 1.5, 2.8), Stair(0.0, 8.705, 90.0, 5.59, 3.0, 6.0) };
	Counts = Resolve(Copies, { 0, 0, 1 }, { Platform, Landing, Concourse });
	TestTrue(TEXT("The tread and the upper plan's copy left out"), Counts.InnerOutlinesLeftOut == 1 && Counts.CopiesLeftOut == 1 && Copies.Num() == 1
		&& FMath::IsNearlyEqual(Copies[0].Box.BottomCentre.Z, 3.0, 1e-6));
	// The concourse's plan drawing the platform's flight too: its own floor (6 m) over the flight isn't a floor over its
	// opening, so the copy isn't flagged before it's left out, and nothing's said about it
	TArray<FDxfObject> UpperCopy = { Stair(-6.245, 4.3, 0.0, 5.59, 2.8), Stair(-6.245, 4.3, 0.0, 5.59, 2.8, 6.0) };
	Counts = Resolve(UpperCopy, { 0, 1 }, { Platform, Landing, Concourse });
	TestTrue(TEXT("An upper plan's copy: left out, nothing to check"), UpperCopy.Num() == 1 && Counts.CopiesLeftOut == 1 && Counts.DirectionUncertain == 0
		&& Counts.LeftFlat == 0 && !UpperCopy[0].bDirectionUnknown);

	// A floor drawn over the flight with no opening (its foot end and run under it): settled, but its way to check
	TArray<FDxfObject> Covered = { Stair(-6.245, 4.3, 0.0, 5.59, 2.8) };
	Counts = Resolve(Covered, {}, { Platform, Landing, Slab(-20.0, 0.0, 0.0, 10.0, 9.0) });
	TestTrue(TEXT("Covered: sloped, but to check"), Counts.DirectionUncertain == 1 && Covered[0].bDirectionUnknown
		&& FMath::IsNearlyEqual(Covered[0].Box.Size.Z, 3.0, 1e-6));

	// The slab: its top face from the foot to the top, as the team's stairs (a 10 cm Box tipped up its run)
	const FStairPlacement Placement = SiteImport::GetStairPlacement(Objects[0].Box);
	const double Pitch = FMath::DegreesToRadians(Placement.PitchDegrees);
	TestTrue(TEXT("Its slope"), FMath::IsNearlyEqual(Placement.PitchDegrees, FMath::RadiansToDegrees(FMath::Atan2(3.0, 5.59)), 1e-6));
	TestTrue(TEXT("Its size"), FMath::IsNearlyEqual(Placement.SizeMetres.X, FMath::Sqrt(5.59 * 5.59 + 9.0), 1e-6)
		&& FMath::IsNearlyEqual(Placement.SizeMetres.Y, 2.8, 1e-6) && FMath::IsNearlyEqual(Placement.SizeMetres.Z, SiteImport::StairSlabThicknessMetres, 1e-6));
	// The top face's ends: from the slab's middle, half its length along the slope and half its thickness up its normal
	const FVector Along(FMath::Cos(Pitch), 0.0, FMath::Sin(Pitch));
	const FVector Up(-FMath::Sin(Pitch), 0.0, FMath::Cos(Pitch));
	const FVector TopFaceMiddle = Placement.CentreMetres + Up * (Placement.SizeMetres.Z * 0.5);
	const FVector Foot = TopFaceMiddle - Along * (Placement.SizeMetres.X * 0.5);
	const FVector Top = TopFaceMiddle + Along * (Placement.SizeMetres.X * 0.5);
	TestTrue(TEXT("Its top face starts on the platform at its foot"), Foot.Equals(FVector(-6.245 - 2.795, 4.3, 0.0), 1e-6));
	TestTrue(TEXT("...and ends on the landing's edge"), Top.Equals(FVector(-6.245 + 2.795, 4.3, 3.0), 1e-6));
	const FStairPlacement Flat = SiteImport::GetStairPlacement(Objects[2].Box);
	TestTrue(TEXT("A flat one lies on its floor"), FMath::IsNearlyZero(Flat.PitchDegrees, 1e-6)
		&& FMath::IsNearlyEqual(Flat.CentreMetres.Z, -SiteImport::StairSlabThicknessMetres * 0.5, 1e-6));
	return true;
}

#endif	// WITH_DEV_AUTOMATION_TESTS
