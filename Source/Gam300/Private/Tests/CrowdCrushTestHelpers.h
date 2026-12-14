// Helpers shared by the CrowdCrush automation tests (one test file per feature includes this).

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BaseWaypoint.h"
#include "ControllerEndFragment.h"
#include "ControllerFloorFragment.h"
#include "ControllerIndexFragment.h"
#include "CrowdAgentFragment.h"
#include "CrowdLaneZone.h"
#include "CrowdPersonalityLibrary.h"
#include "CrowdReplaySubsystem.h"
#include "CrowdZoneSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "NavigationSystem.h"
#include "RuntimeNavigationSubsystem.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "LayoutEditorSystem.h"
#include "LayoutSaveLoad.h"
#include "MassEntityManager.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SpawnerWaypoint.h"

#define CC_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

namespace CrowdCrushTests {

	/**
	 * While it exists, the shared personality file (UCrowdPersonalityLibrary) is these temporary files instead of the
	 * project's, new and empty: TeamFile, and with bUserFile the game's own copy UserFile (saves go there; without it they
	 * go to TeamFile, as in the editor). Deleted with their folder when it goes out of scope.
	 */
	struct FTempPersonalityFiles {
		const FString Directory = FPaths::AutomationTransientDir() / (TEXT("CrowdCrushPersonalities_") + FGuid::NewGuid().ToString());
		const FString TeamFile = Directory / TEXT("Team/Personalities.json");
		const FString UserFile;

		explicit FTempPersonalityFiles(bool bUserFile = false) : UserFile(bUserFile ? Directory / TEXT("User/Personalities.json") : FString()) {
			UCrowdPersonalityLibrary::SetFileOverride(TeamFile, UserFile);
		}

		static FString Read(const FString& File) {
			FString Text;
			FFileHelper::LoadFileToString(Text, *File);
			return Text;
		}

		static void Write(const FString& File, const FString& Text) {
			FFileHelper::SaveStringToFile(Text, *File);
		}

		~FTempPersonalityFiles() {
			UCrowdPersonalityLibrary::SetFileOverride(FString(), FString());
			IFileManager::Get().DeleteDirectory(*Directory, false, true);
		}
	};

	/** A throw-away game world that has begun play, so subsystems and actors behave as in the packaged game. */
	struct FTestWorld {
		/** Its own empty personality files unless the test set some up: a test never reads or writes the project's */
		TUniquePtr<FTempPersonalityFiles> OwnPersonalityFiles;
		UWorld* World = nullptr;

		/** BeforeBeginPlay runs after the world is set up but before play begins, for actors that a level would already contain. */
		explicit FTestWorld(TFunctionRef<void(UWorld&)> BeforeBeginPlay = [](UWorld&) {}) {
			if (!UCrowdPersonalityLibrary::HasFileOverride()) {
				OwnPersonalityFiles = MakeUnique<FTempPersonalityFiles>();
			}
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

	/** The only object of TypeIndex in the layout, or null if there are none or several. */
	inline AActor* FindOnlyObjectOfType(const ULayoutEditorSystem& Layout, int32 TypeIndex) {
		AActor* Found = nullptr;
		for (const FLayoutObject& Object : Layout.GetObjects()) {
			if (Object.TypeIndex == TypeIndex) {
				if (Found) return nullptr;
				Found = Object.Actor;
			}
		}
		return Found;
	}

	/** The only placed object of the type name, or null */
	inline AActor* FindOnlyObjectOfTypeName(const ULayoutEditorSystem& Layout, const TCHAR* TypeName) {
		return FindOnlyObjectOfType(Layout, Layout.FindObjectType(TypeName));
	}

	/** Spawner agents (entities with steps) in the world */
	inline TArray<FMassEntityHandle> FindStepAgents(UWorld& World) {
		FMassEntityManager& Entities = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
		TArray<FMassEntityHandle> Handles;
		FMassEntityQuery Query;
		Query.Initialize(Entities.AsShared());
		Query.AddRequirement<FControllerIndexFragment>(EMassFragmentAccess::ReadOnly);
		FMassExecutionContext Context = Entities.CreateExecutionContext(0.f);
		Query.ForEachEntityChunk(Context, [&Handles](FMassExecutionContext& Chunk) {
			Handles.Append(Chunk.GetEntities().GetData(), Chunk.GetNumEntities());
		});
		return Handles;
	}

	/**
	 * A run to record: a waypoint "Exit" and a spawner (batches of 3) walking there then despawning. Nothing ticks by
	 * itself in a test world: SpawnBatch runs the spawner past its delay, Advance moves world time and lets the replay record.
	 */
	struct FReplayRun {
		UWorld& World;
		ULayoutEditorSystem* Layout = nullptr;
		UCrowdReplaySubsystem* Replay = nullptr;
		ABaseWaypoint* Exit = nullptr;
		ASpawnerWaypoint* Spawner = nullptr;

		explicit FReplayRun(UWorld& InWorld) : World(InWorld) {
			Layout = World.GetSubsystem<ULayoutEditorSystem>();
			Replay = UCrowdReplaySubsystem::Get(&World);
		}

		void PlaceExit() {
			Exit = Cast<ABaseWaypoint>(Layout->SpawnObjectAt(Layout->GetWaypointType(), FTransform(FVector(1000, 0, 0)), [](AActor& Actor) {
				Cast<ABaseWaypoint>(&Actor)->WaypointName = TEXT("Exit");
			}));
		}

		void PlaceSpawner() {
			Spawner = Cast<ASpawnerWaypoint>(Layout->SpawnObjectAt(Layout->GetSpawnerType(), FTransform::Identity, [this](AActor& Actor) {
				ASpawnerWaypoint& NewSpawner = *Cast<ASpawnerWaypoint>(&Actor);
				NewSpawner.WaypointName = TEXT("Entrance");
				NewSpawner.batchCount = 3;
				FControllerEntry& Walk = NewSpawner.controllers.AddDefaulted_GetRef();
				Walk.Fragment.InitializeAs<FControllerFloorFragment>();
				Walk.ActorClass = Exit->GetRegisteredClass();
				Walk.Mode = EControllerNameMode::NAME;
				Walk.Name = TEXT("Exit");
				NewSpawner.controllers.AddDefaulted_GetRef().Fragment.InitializeAs<FControllerEndFragment>();
			}));
		}

		/** One batch now; agents get the exit as their target, as Claim Waypoint would give them */
		void SpawnBatch() {
			// The timer is checked before the tick counts, so a fresh spawner needs two ticks, a running one just one
			const int32 Before = Spawner->GetAgentCount();
			Spawner->Tick(Spawner->spawnDelay + 0.1f);
			if (Spawner->GetAgentCount() == Before) {
				Spawner->Tick(Spawner->spawnDelay + 0.1f);
			}
			FMassEntityManager& Entities = World.GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();
			for (const FMassEntityHandle Handle : FindStepAgents(World)) {
				if (FCrowdAgentFragment* Crowd = Entities.GetFragmentDataPtr<FCrowdAgentFragment>(Handle); Crowd && !Crowd->TargetWaypoint.IsValid()) {
					Crowd->TargetWaypoint = Exit;
					Crowd->Destination = Exit->GetActorLocation();
				}
			}
		}

		/** World time moves on to Seconds (on the replay's axis) and the replay records, layout included */
		void Advance(double Seconds) {
			World.TimeSeconds = Replay->GetClock().SimToWorld(Seconds);
			Replay->Tick(1.f);
		}
	};

	/**
	 * While it exists, named layouts are saved in a new temporary folder (FLayoutSaveLoad::SetLayoutDirectoryOverride)
	 * instead of StationLayouts/, where they would be stations; deleted with everything in it when it goes out of scope.
	 * Write puts a layout file there by hand.
	 */
	struct FTempLayoutFiles {
		const FString Directory = FPaths::AutomationTransientDir() / (TEXT("CrowdCrushTest_") + FGuid::NewGuid().ToString()) / TEXT("Layouts");

		FTempLayoutFiles() { FLayoutSaveLoad::SetLayoutDirectoryOverride(Directory); }

		void Write(const FString& Name, const FString& Json) {
			FFileHelper::SaveStringToFile(Json, *(FLayoutSaveLoad::GetLayoutDirectory() / (Name + TEXT(".json"))));
		}

		/** Only names a layout the test saves itself or expects not to exist; nothing to clean up beyond the folder */
		FString Reserve(const FString& Name) { return Name; }

		~FTempLayoutFiles() {
			FLayoutSaveLoad::SetLayoutDirectoryOverride(FString());
			IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Directory), false, true);
		}
	};

	/**
	 * Settles the world's lane zones (gantries, escalators, ...: as if they had stood still) and ticks the runtime navmesh, the navigation
	 * system and the zone subsystem until the navmesh is built and every zone made, then applies the zones' changes. By hand: ticking the
	 * world draws the layout editor's ImGui panels, which it refuses twice in a frame once an earlier test made its context. False if that
	 * didn't happen within MaxFrames (0.05 s each).
	 */
	inline bool BuildNavAndZones(UWorld& World, int32 MaxFrames = 6000) {
		TArray<ACrowdLaneZone*> LaneZones;
		for (ACrowdLaneZone* Zone : TActorRange<ACrowdLaneZone>(&World)) LaneZones.Add(Zone);
		for (ACrowdLaneZone* Zone : LaneZones) Zone->Tick(ACrowdLaneZone::SettleTime + 0.1f);
		UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World) };
		URuntimeNavigationSubsystem* RuntimeNavigation{ World.GetSubsystem<URuntimeNavigationSubsystem>() };
		UCrowdZoneSubsystem* Zones{ World.GetSubsystem<UCrowdZoneSubsystem>() };
		if (!NavSys || !RuntimeNavigation || !Zones) return false;
		const auto Built = [&]() { return NavSys->GetDefaultNavDataInstance() && !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == LaneZones.Num(); };
		for (int32 Frame{}; Frame < MaxFrames; ++Frame) {
			RuntimeNavigation->Tick(0.05f);
			NavSys->Tick(0.05f);
			Zones->Tick(0.05f);
			if (Frame > 40 && Built()) break;
			FPlatformProcess::Sleep(0.005f);
		}
		if (!Built()) return false;
		Zones->ApplyChanges();
		return true;
	}
}

#endif
