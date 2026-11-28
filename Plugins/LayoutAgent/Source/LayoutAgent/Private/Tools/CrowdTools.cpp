// configure_spawner, list_personalities, validate_layout
#include "AgentTools.h"

#include "ControllerEndFragment.h"
#include "ControllerFloorFragment.h"
#include "CrowdPersonalityLibrary.h"
#include "CrowdPersonalityProfile.h"
#include "JsonObjectConverter.h"
#include "Engine/World.h"
#include "LayoutEditorSystem.h"
#include "LayoutUndoRedoSystem.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "SpawnerWaypoint.h"
#include "WaypointHandlerSubsystem.h"

using namespace AgentTools;

namespace {
	// How far from a point the navmesh may be for it to count as on the navmesh: agents stand within about this of a waypoint
	const FVector NavmeshSearchExtent(100.0, 100.0, 300.0);

	// Most start-target pairs validate_layout checks per step (SET steps can fan out)
	constexpr int32 MaxPathChecksPerStep = 64;

	// Smallest spawn area side, in metres. The editor's panel allows 0, but an agent asking for 0 would stack every agent
	// of a batch on one point
	constexpr float MinSpawnAreaSize = 0.1f;

	/** The waypoints a step can send an agent to: the named one, or every member of the set. */
	TArray<AActor*> ResolveTargets(const UWaypointHandlerSubsystem& Waypoints, const FControllerEntry& Step) {
		if (Step.Mode == EControllerNameMode::NAME) {
			AActor* Target = Waypoints.GetWaypointByName(Step.ActorClass, Step.Name);
			return Target ? TArray<AActor*>{ Target } : TArray<AActor*>();
		}
		const TArray<AActor*>* Set = Waypoints.GetWaypointsOfSet(Step.ActorClass, Step.Name);
		return Set ? *Set : TArray<AActor*>();
	}

	FString DescribeStepTarget(const FControllerEntry& Step) {
		return Step.Mode == EControllerNameMode::SET ? FString::Printf(TEXT("set '%s'"), *Step.Name) : FString::Printf(TEXT("'%s'"), *Step.Name);
	}

	/** What's wrong with a spawner's steps that will stop agents (problems) or is probably unintended (warnings). */
	void CheckSteps(const UWaypointHandlerSubsystem* Waypoints, const TArray<FControllerEntry>& Steps, TArray<FString>& Problems, TArray<FString>& Warnings) {
		if (Steps.IsEmpty()) {
			Problems.Add(TEXT("It has no steps: it spawns nobody."));
			return;
		}
		bool bHasEnd = false;
		for (int32 Index = 0; Index < Steps.Num(); ++Index) {
			const FControllerEntry& Step = Steps[Index];
			bHasEnd |= Step.IsStep<FControllerEndFragment>();
			if (Step.IsStep<FControllerFloorFragment>()) {
				if (!Step.HasTarget()) {
					Problems.Add(FString::Printf(TEXT("Step %d walks to no waypoint: the spawner waits until every walk step has one."), Index + 1));
				} else if (Waypoints && ResolveTargets(*Waypoints, Step).IsEmpty()) {
					Problems.Add(FString::Printf(TEXT("Step %d targets %s, which doesn't exist (names and sets are per class: waypoint or spawner)."), Index + 1, *DescribeStepTarget(Step)));
				}
			} else if (!Step.IsStep<FControllerEndFragment>()) {
				Warnings.Add(FString::Printf(TEXT("Step %d is a loop or queue step, which only waits for now."), Index + 1));
			}
		}
		if (!bHasEnd) {
			Warnings.Add(TEXT("No end step: its agents never despawn and pile up at the last waypoint."));
		}
	}

	FString GetLabel(const ULayoutEditorSystem& Layout, const AActor* Actor) {
		const int32 Index = Layout.FindObject(Actor);
		return Index != INDEX_NONE ? Layout.GetObjectName(Layout.GetObjects()[Index]) : Actor->GetName();
	}

	void RunConfigureSpawner(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		FString Id;
		Args.TryGetStringField(TEXT("id"), Id);
		const FLayoutObject* Object = FindObject(Layout, Id);
		ASpawnerWaypoint* Spawner = Object ? Cast<ASpawnerWaypoint>(Object->Actor) : nullptr;
		if (!Spawner) {
			Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("No spawner with id '%s'."), *Id)));
			return;
		}

		// Read and check everything before changing anything
		int32 BatchCount = Spawner->batchCount;
		double SpawnDelay = Spawner->spawnDelay;
		FVector2D SpawnArea(Spawner->spawnLength, Spawner->spawnWidth);
		UCrowdPersonalityProfile* Personality = Spawner->personality;
		TArray<FPersonalityMixEntry> Mix = Spawner->personalityMix;
		TArray<FControllerEntry> Steps = Spawner->controllers;
		FString Error;
		Args.TryGetNumberField(TEXT("batch_count"), BatchCount);
		Args.TryGetNumberField(TEXT("spawn_delay"), SpawnDelay);
		if (!ReadVector2D(Args, TEXT("spawn_area"), SpawnArea, Error) && !Error.IsEmpty()) {
			Done(FLayoutAgentToolResult::Error(Error));
			return;
		}
		if (FString PersonalityName; Args.TryGetStringField(TEXT("personality"), PersonalityName)) {
			Personality = PersonalityName.IsEmpty() ? nullptr : FindPersonality(World, PersonalityName);
			if (!PersonalityName.IsEmpty() && !Personality) {
				Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("No personality '%s' (see list_personalities)."), *PersonalityName)));
				return;
			}
		}
		// A mix: [{personality, percent}, ...]; replaces a single personality (an empty list goes back to the single one)
		if (const TArray<TSharedPtr<FJsonValue>>* MixValues = nullptr; Args.TryGetArrayField(TEXT("personality_mix"), MixValues)) {
			Mix.Reset();
			for (int32 Index = 0; Index < MixValues->Num(); ++Index) {
				const TSharedPtr<FJsonObject>* EntryJson = nullptr;
				FString Name;
				double Percent = 0.;
				if (!(*MixValues)[Index]->TryGetObject(EntryJson) || !(*EntryJson)->TryGetStringField(TEXT("personality"), Name) || !(*EntryJson)->TryGetNumberField(TEXT("percent"), Percent) || !FMath::IsFinite(Percent) || Percent < 0.) {
					Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("personality_mix entry %d needs a personality name and a percent of 0 or more."), Index + 1)));
					return;
				}
				UCrowdPersonalityProfile* Profile = FindPersonality(World, Name);
				if (!Profile) {
					Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("No personality '%s' (see list_personalities)."), *Name)));
					return;
				}
				FPersonalityMixEntry& Entry = Mix.AddDefaulted_GetRef();
				Entry.Profile = Profile;
				Entry.Weight = FMath::Clamp(float(Percent), 0.f, 100.f);
			}
			if (!Mix.IsEmpty()) Personality = nullptr;
		} else if (Args.HasField(TEXT("personality"))) {
			// A single personality set on its own ends a mix
			Mix.Reset();
		}
		if (const TArray<TSharedPtr<FJsonValue>>* StepValues = nullptr; Args.TryGetArrayField(TEXT("steps"), StepValues)) {
			Steps.Reset();
			for (int32 Index = 0; Index < StepValues->Num(); ++Index) {
				const TSharedPtr<FJsonObject>* StepJson = nullptr;
				FControllerEntry& Step = Steps.AddDefaulted_GetRef();
				if (!(*StepValues)[Index]->TryGetObject(StepJson) || !StepFromJson(World, **StepJson, Step, Error)) {
					Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("Step %d: %s"), Index + 1, Error.IsEmpty() ? TEXT("not an object.") : *Error)));
					return;
				}
			}
		}

		// The editor's limits: an agent mustn't be able to swamp the game either
		auto Apply = [&]() {
			Spawner->batchCount = FMath::Clamp(BatchCount, 1, ASpawnerWaypoint::MaxBatchCount);
			Spawner->spawnDelay = FMath::Clamp(float(SpawnDelay), ASpawnerWaypoint::MinEditableSpawnDelay, ASpawnerWaypoint::MaxEditableSpawnDelay);
			Spawner->spawnLength = FMath::Clamp(float(SpawnArea.X), MinSpawnAreaSize, ASpawnerWaypoint::MaxSpawnAreaSize);
			Spawner->spawnWidth = FMath::Clamp(float(SpawnArea.Y), MinSpawnAreaSize, ASpawnerWaypoint::MaxSpawnAreaSize);
			Spawner->personality = Personality;
			Spawner->personalityMix = Mix;
			Spawner->controllers = Steps;
			Spawner->UpdateSpawnAreaDisplay();
		};
		if (ULayoutUndoRedoSystem* Undo = World.GetSubsystem<ULayoutUndoRedoSystem>()) {
			AActor* SpawnerActor = Spawner;
			Undo->RecordChange(MakeArrayView(&SpawnerActor, 1), Apply);
		} else {
			Apply();
		}
		Args.TryGetBoolField(TEXT("spawning_paused"), Spawner->bSpawningPaused);	// Not undoable, as in the editor

		TArray<FString> Problems;
		TArray<FString> Warnings;
		CheckSteps(World.GetSubsystem<UWaypointHandlerSubsystem>(), Spawner->controllers, Problems, Warnings);
		TSharedRef<FJsonObject> Result = DescribeObject(Layout, Layout.GetObjects()[Layout.FindObject(Spawner)]);
		Result->SetArrayField(TEXT("problems"), ToJson(Problems));
		Result->SetArrayField(TEXT("warnings"), ToJson(Warnings));
		Done(FLayoutAgentToolResult::Ok(Result));
	}

	/** WalkSpeed -> walk_speed, as the tools' other fields */
	FString ToSnakeCase(const FString& Name) {
		FString Out;
		for (int32 Index = 0; Index < Name.Len(); ++Index) {
			const TCHAR Char = Name[Index];
			if (Index > 0 && FChar::IsUpper(Char)) {
				Out.AppendChar(TEXT('_'));
			}
			Out.AppendChar(FChar::ToLower(Char));
		}
		return Out;
	}

	/** A personality value as list_personalities gives it: a range as [min, max], anything else as Unreal writes it */
	TSharedPtr<FJsonValue> ValueToJson(FProperty& Property, const UCrowdPersonalityProfile& Profile) {
		const void* Value = Property.ContainerPtrToValuePtr<void>(&Profile);
		const FStructProperty* StructProperty = CastField<FStructProperty>(&Property);
		if (StructProperty && StructProperty->Struct == FCrowdFloatRange::StaticStruct()) {
			const FCrowdFloatRange& Range = *static_cast<const FCrowdFloatRange*>(Value);
			return MakeShared<FJsonValueArray>(ToJson(FVector2D(Range.Min, Range.Max)));
		}
		if (StructProperty && StructProperty->Struct == TBaseStructure<FFloatInterval>::Get()) {
			const FFloatInterval& Range = *static_cast<const FFloatInterval*>(Value);
			return MakeShared<FJsonValueArray>(ToJson(FVector2D(Range.Min, Range.Max)));
		}
		return FJsonObjectConverter::UPropertyToJsonValue(&Property, Value);
	}

	void RunListPersonalities(UWorld& World, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		TArray<TSharedPtr<FJsonValue>> List;
		const UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(&World);
		const TArray<UCrowdPersonalityProfile*> Profiles = Library ? Library->GetAll() : TArray<UCrowdPersonalityProfile*>();
		const TArray<FProperty*> ValueProperties = UCrowdPersonalityProfile::GetValueProperties();
		for (const UCrowdPersonalityProfile* Profile : Profiles) {
			TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("id"), Profile->Id.ToString(EGuidFormats::DigitsWithHyphens));
			Entry->SetStringField(TEXT("name"), Profile->GetDisplayName());
			Entry->SetStringField(TEXT("source"), Profile->SourceAsset.GetAssetName());
			// Every value the class has (UCrowdPersonalityProfile::GetValueProperties), ranges as [min, max]
			for (FProperty* Property : ValueProperties) {
				Entry->SetField(ToSnakeCase(Property->GetName()), ValueToJson(*Property, *Profile));
			}
			List.Add(MakeShared<FJsonValueObject>(Entry));
		}
		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetArrayField(TEXT("personalities"), List);
		Done(FLayoutAgentToolResult::Ok(Result));
	}

	/** validate_layout's check of one spawner: its steps, and a path from each step's waypoints to the next's */
	void ValidateSpawner(UWorld& World, const ULayoutEditorSystem& Layout, const ASpawnerWaypoint& Spawner, UNavigationSystemV1* Nav,
		TSet<const AActor*>& Targeted, TArray<FString>& Problems, TArray<FString>& Warnings) {
		const UWaypointHandlerSubsystem* Waypoints = World.GetSubsystem<UWaypointHandlerSubsystem>();
		CheckSteps(Waypoints, Spawner.controllers, Problems, Warnings);
		auto IsOnNavmesh = [Nav](const AActor& Actor) {
			FNavLocation Projected;
			return Nav && Nav->ProjectPointToNavigation(GetBaseLocation(Actor), Projected, NavmeshSearchExtent);
		};
		if (Nav && !IsOnNavmesh(Spawner)) {
			Problems.Add(TEXT("It isn't on the navmesh (no floor under it, or inside a wall)."));
		}

		// Agents go from the spawner to step 1's waypoints, from those to step 2's, ...
		TArray<const AActor*> From = { &Spawner };
		for (int32 Index = 0; Waypoints && Index < Spawner.controllers.Num(); ++Index) {
			const FControllerEntry& Step = Spawner.controllers[Index];
			if (!Step.IsStep<FControllerFloorFragment>() || !Step.HasTarget()) {
				continue;
			}
			const TArray<AActor*> Targets = ResolveTargets(*Waypoints, Step);
			if (Targets.IsEmpty()) {
				break;	// Reported by CheckSteps; nothing to walk on from
			}
			int32 Checks = 0;
			for (const AActor* Target : Targets) {
				Targeted.Add(Target);
				if (!Nav) {
					continue;
				}
				if (!IsOnNavmesh(*Target)) {
					Problems.Add(FString::Printf(TEXT("Step %d: '%s' isn't on the navmesh."), Index + 1, *GetLabel(Layout, Target)));
					continue;
				}
				for (const AActor* Start : From) {
					if (++Checks > MaxPathChecksPerStep || Start == Target) {
						continue;
					}
					const UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(&World, GetBaseLocation(*Start), GetBaseLocation(*Target));
					if (!Path || !Path->IsValid() || Path->IsPartial()) {
						Problems.Add(FString::Printf(TEXT("Step %d: no path from '%s' to '%s' (walled off, or a gap under 0.9 m)."),
							Index + 1, *GetLabel(Layout, Start), *GetLabel(Layout, Target)));
					}
				}
			}
			From = TArray<const AActor*>(Targets);
		}
	}

	void RunValidateLayout(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
		const bool bHasNavmesh = Nav && Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate);
		TArray<FString> Problems;
		TArray<FString> Warnings;
		if (!bHasNavmesh) {
			Problems.Add(TEXT("There's no navmesh: place a Floor (agents walk only on the navmesh), then validate again."));
		}

		TSet<const AActor*> Targeted;
		int32 SpawnerCount = 0;
		for (const FLayoutObject& Object : Layout.GetObjects()) {
			if (const ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Object.Actor)) {
				++SpawnerCount;
				TArray<FString> SpawnerProblems;
				TArray<FString> SpawnerWarnings;
				ValidateSpawner(World, Layout, *Spawner, bHasNavmesh ? Nav : nullptr, Targeted, SpawnerProblems, SpawnerWarnings);
				const FString SpawnerName = Layout.GetObjectName(Object);
				for (const FString& Problem : SpawnerProblems) {
					Problems.Add(FString::Printf(TEXT("Spawner '%s': %s"), *SpawnerName, *Problem));
				}
				for (const FString& Warning : SpawnerWarnings) {
					Warnings.Add(FString::Printf(TEXT("Spawner '%s': %s"), *SpawnerName, *Warning));
				}
			}
		}
		if (SpawnerCount == 0) {
			Warnings.Add(TEXT("There are no spawners: nobody will walk."));
		}
		for (const FLayoutObject& Object : Layout.GetObjects()) {
			if (Layout.IsWaypointType(Object.TypeIndex) && !Layout.IsSpawnerType(Object.TypeIndex) && !Targeted.Contains(Object.Actor)) {
				Warnings.Add(FString::Printf(TEXT("Waypoint '%s' isn't the target of any step."), *Layout.GetObjectName(Object)));
			}
		}

		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetBoolField(TEXT("ok"), Problems.IsEmpty());
		Result->SetBoolField(TEXT("navmesh_rebuilding"), Nav && Nav->IsNavigationBuildInProgress());
		Result->SetArrayField(TEXT("problems"), ToJson(Problems));
		Result->SetArrayField(TEXT("warnings"), ToJson(Warnings));
		Done(FLayoutAgentToolResult::Ok(Result));
	}
}

void AgentTools::RegisterCrowdTools(FMcpServer& Server) {
	// The limits come from ASpawnerWaypoint, so the description and schema can't drift from what the editor allows
	const int32 MaxBatch = ASpawnerWaypoint::MaxBatchCount;
	const float MinDelay = ASpawnerWaypoint::MinEditableSpawnDelay;
	const float MaxDelay = ASpawnerWaypoint::MaxEditableSpawnDelay;
	const float MaxArea = ASpawnerWaypoint::MaxSpawnAreaSize;
	AddLayoutTool(Server, TEXT("configure_spawner"), *FString::Printf(
		TEXT("Sets up a spawner (one undo step). Any of: batch_count (agents per batch, 1-%d), spawn_delay (seconds between "
			"batches, %g-%g), spawn_area [length,width] m (where agents appear, around the spawner, up to %g), personality (a name "
			"from list_personalities, empty for none), personality_mix (a mixed crowd: a list of {personality, percent}; each agent gets one of them by its share, the percents over their sum; replaces personality, and an empty list or setting personality goes back to a single one), spawning_paused, and steps, which replace all its steps. Each step: {type: "
			"walk|end, mode: NAME|SET, target, target_class: waypoint|spawner}. walk goes to the waypoint named target, or in SET mode "
			"to a random member of that set (e.g. one of several gantries); end despawns the agent where it is, so finish with "
			"walk-to-exit then end. loop and queue are placeholders that only wait. New steps apply to agents spawned afterwards "
			"(simulation restart for a clean run). Returns problems (e.g. a target that doesn't exist yet) and warnings."),
			MaxBatch, MinDelay, MaxDelay, MaxArea),
		*FString::Printf(TEXT(R"({"type":"object","required":["id"],"properties":{
			"id":{"type":"string"},
			"batch_count":{"type":"integer","minimum":1,"maximum":%d},
			"spawn_delay":{"type":"number","minimum":%g,"maximum":%g},
			"spawn_area":{"type":"array","items":{"type":"number","minimum":%g,"maximum":%g},"minItems":2,"maxItems":2},
			"personality":{"type":"string"},
			"personality_mix":{"type":"array","items":{"type":"object","required":["personality","percent"],"properties":{"personality":{"type":"string"},"percent":{"type":"number","minimum":0,"maximum":100}}}},
			"spawning_paused":{"type":"boolean"},
			"steps":{"type":"array","items":{"type":"object","required":["type"],"properties":{
				"type":{"type":"string","enum":["walk","end","loop","queue"]},
				"mode":{"type":"string","enum":["NAME","SET"]},
				"target":{"type":"string"},
				"target_class":{"type":"string","enum":["waypoint","spawner"]}
			}}}
		}})"), MaxBatch, MinDelay, MaxDelay, MinSpawnAreaSize, MaxArea),
		RunConfigureSpawner);

	AddTool(Server, TEXT("list_personalities"),
		TEXT("Lists the crowd personalities a spawner can use, shared by every station (Edit > Personalities in the editor, saved in their own file): "
			"id, name, the PP_* asset it was made from (empty: made in the editor), each trait's [min, max] (0-1; sociability and "
			"nervousness not used yet), walking speed in m/s, personal space radius in m. configure_spawner takes the name or id."),
		TEXT(R"({"type":"object","properties":{}})"),
		RunListPersonalities);

	AddLayoutTool(Server, TEXT("validate_layout"),
		TEXT("Checks the layout before running it: every spawner has steps, its targets exist, and each step's waypoints can be "
			"reached on the navmesh from the previous step's (and from the spawner). Lists problems (agents will get stuck or "
			"never spawn) and warnings. If the navmesh is still rebuilding after a change, call it again in a moment."),
		TEXT(R"({"type":"object","properties":{}})"),
		RunValidateLayout);
}
