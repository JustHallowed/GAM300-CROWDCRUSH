#include "AgentTools.h"
#include "CrowdEscalator.h"
#include "CrowdGantry.h"
#include "CrowdLiftActor.h"
#include "CrowdLiftSubsystem.h"
#include "CrowdZoneSubsystem.h"
#include "DensityArea.h"

#include "BaseWaypoint.h"
#include "ControllerEndFragment.h"
#include "ControllerFloorFragment.h"
#include "ControllerLoopFragment.h"
#include "ControllerQueueFragment.h"
#include "CrowdReplaySubsystem.h"
#include "CrowdPersonalityLibrary.h"
#include "CrowdPersonalityProfile.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "ImGuiSystem.h"
#include "LayoutEditorSystem.h"
#include "LayoutObjectState.h"
#include "MainMenuGameMode.h"
#include "NavigationSystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SpawnerWaypoint.h"
#include "ThroughputTrigger.h"
#include "Waypoint.h"
#include "WaypointHandlerSubsystem.h"

namespace {
	// Step kinds by the name the agent uses
	struct FStepKind {
		const TCHAR* Name;
		const UScriptStruct* Struct;
	};

	// A reference to one array that lives for the whole run: StepFromJson keeps a pointer to an entry after its loop
	// (returning the array by value made that a pointer into a destroyed temporary, which crashed packaged builds)
	const TArray<FStepKind>& GetStepKinds() {
		static const TArray<FStepKind> Kinds = {
			{ TEXT("walk"), FControllerFloorFragment::StaticStruct() },
			{ TEXT("end"), FControllerEndFragment::StaticStruct() },
			{ TEXT("loop"), FControllerLoopFragment::StaticStruct() },
			{ TEXT("queue"), FControllerQueueFragment::StaticStruct() },
		};
		return Kinds;
	}
}

void AgentTools::AddTool(FMcpServer& Server, const TCHAR* Name, const TCHAR* Description, const TCHAR* SchemaJson, FLayoutAgentToolRun Run) {
	TSharedPtr<FJsonObject> Schema;
	const bool bParsed = FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(SchemaJson), Schema) && Schema;
	checkf(bParsed, TEXT("Layout agent tool %s: its input schema isn't valid JSON"), Name);
	Server.AddTool({ Name, Description, Schema, MoveTemp(Run) });
}

void AgentTools::AddLayoutTool(FMcpServer& Server, const TCHAR* Name, const TCHAR* Description, const TCHAR* SchemaJson, FLayoutToolRun Run) {
	AddTool(Server, Name, Description, SchemaJson, [Run = MoveTemp(Run)](UWorld& World, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		FString Error;
		if (ULayoutEditorSystem* Layout = GetLayout(World, Error)) {
			// Replay playback seeks every frame, which would put back what the tool changes (and clear the undo history).
			// Every tool stops it, reads too: simpler than sorting them, and an agent rarely works while the user watches one
			if (UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(&World)) {
				Replay->StopPlayback();
			}
			Run(World, *Layout, Args, MoveTemp(Done));
		} else {
			Done(FLayoutAgentToolResult::Error(Error));
		}
	});
}

ULayoutEditorSystem* AgentTools::GetLayout(UWorld& World, FString& OutError) {
	if (Cast<AMainMenuGameMode>(World.GetAuthGameMode())) {
		OutError = TEXT("The start menu is showing: open a station or project first (open_project).");
		return nullptr;
	}
	ULayoutEditorSystem* Layout = World.GetSubsystem<ULayoutEditorSystem>();
	if (!Layout) {
		OutError = TEXT("This level has no layout editor.");
	}
	return Layout;
}

const FLayoutObject* AgentTools::FindObject(const ULayoutEditorSystem& Layout, const FString& Id) {
	const TArray<FLayoutObject>& Objects = Layout.GetObjects();
	// The list name first: waypoint names could be anything, including another object's list name
	if (const FLayoutObject* Found = Objects.FindByPredicate([&Id](const FLayoutObject& Object) { return Object.Name == Id; })) {
		return Found;
	}
	return Objects.FindByPredicate([&Layout, &Id](const FLayoutObject& Object) { return Layout.GetObjectName(Object) == Id; });
}

FString AgentTools::GetObjectId(const ULayoutEditorSystem& Layout, const AActor* Actor) {
	const int32 Index = Layout.FindObject(Actor);
	return Index != INDEX_NONE ? Layout.GetObjects()[Index].Name : FString();
}

namespace {
	const TCHAR* GetCabinPhaseName(CrowdLift::EPhase Phase) {
		switch (Phase) {
			case CrowdLift::EPhase::Idle: return TEXT("idle");
			case CrowdLift::EPhase::DoorsOpen: return TEXT("doors_open");
			case CrowdLift::EPhase::DoorsClosing: return TEXT("doors_closing");
			case CrowdLift::EPhase::Travelling: return TEXT("travelling");
			case CrowdLift::EPhase::DoorsOpening: return TEXT("doors_opening");
		}
		return TEXT("unknown");
	}

	/** The stops (0-based) whose flag is set */
	TArray<TSharedPtr<FJsonValue>> GetFlaggedStops(const TArray<bool>& Flags) {
		TArray<TSharedPtr<FJsonValue>> Stops;
		for (int32 Stop = 0; Stop < Flags.Num(); ++Stop) {
			if (Flags[Stop]) {
				Stops.Add(MakeShared<FJsonValueNumber>(Stop));
			}
		}
		return Stops;
	}

	/** What a lift's cabin and lobbies are doing now, or null without a running lift */
	TSharedPtr<FJsonObject> DescribeLiftNow(const ACrowdLift& Lift) {
		const UCrowdLiftSubsystem* Lifts = Lift.GetWorld() ? Lift.GetWorld()->GetSubsystem<UCrowdLiftSubsystem>() : nullptr;
		FCrowdLiftStatus Status;
		if (!Lifts || !Lifts->GetStatus(Lift.GetLiftId(), Status)) {
			return nullptr;
		}
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("phase"), GetCabinPhaseName(Status.Phase));
		Json->SetNumberField(TEXT("stop"), Status.Stop);
		Json->SetNumberField(TEXT("target_stop"), Status.TargetStop);
		Json->SetField(TEXT("height"), AgentTools::Number(Status.HeightCm / AgentTools::CmPerMetre, 2));
		Json->SetBoolField(TEXT("in_service"), Status.bInService);
		Json->SetArrayField(TEXT("called_from"), GetFlaggedStops(Status.CalledAtStop));
		Json->SetArrayField(TEXT("requested"), GetFlaggedStops(Status.RequestedAtStop));
		Json->SetArrayField(TEXT("queued"), AgentTools::ToJson(Status.QueuedPerStop));
		Json->SetArrayField(TEXT("boarding"), AgentTools::ToJson(Status.BoardingPerStop));
		Json->SetNumberField(TEXT("riders"), Status.RiderCount);
		return Json;
	}

	/** What a zone with a gate (Max inside) or a way that turns is doing now, or null for one with neither or not built */
	TSharedPtr<FJsonObject> DescribeZoneNow(const ACrowdLaneZone& Zone) {
		if (Zone.MaxAgentsInside <= 0 && Zone.Flow != ECrowdLaneFlow::Alternating) {
			return nullptr;
		}
		const UCrowdZoneSubsystem* Zones = Zone.GetWorld() ? Zone.GetWorld()->GetSubsystem<UCrowdZoneSubsystem>() : nullptr;
		FCrowdZoneStatus Status;
		if (!Zones || !Zones->GetZoneStatus(Zone.GetZoneId(), Status)) {
			return nullptr;
		}
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetNumberField(TEXT("inside"), Status.AgentsInside);
		Json->SetNumberField(TEXT("gate_load"), Status.GateLoad);
		Json->SetNumberField(TEXT("queued"), Status.QueuedCount);
		if (Zone.Flow == ECrowdLaneFlow::Alternating) {
			Json->SetStringField(TEXT("way"), Status.FlowDirection > 0 ? TEXT("along_line") : TEXT("against_line"));
			Json->SetBoolField(TEXT("turning"), Status.bSwitchRequested);
		}
		return Json;
	}
}

AStaticMeshActor* AgentTools::FindDefaultPlatform(const ULayoutEditorSystem& Layout) {
	// How far from the ground (z 0) a level floor's top may be to be taken as the default platform, in cm
	constexpr double GroundToleranceCm = 50.0;
	AStaticMeshActor* BestPlatform = nullptr;
	double BestArea = 0.0;
	for (const FLayoutObject& Object : Layout.GetObjects()) {
		AStaticMeshActor* Block = Cast<AStaticMeshActor>(Object.Actor);
		if (!Block || !Layout.IsLevelObject(Block)) {
			continue;
		}
		const FBox Bounds = Block->GetComponentsBoundingBox(true);
		const double Area = Bounds.GetSize().X * Bounds.GetSize().Y;
		if (Bounds.IsValid && FMath::Abs(Bounds.Max.Z) <= GroundToleranceCm && Area > BestArea) {
			BestPlatform = Block;
			BestArea = Area;
		}
	}
	return BestPlatform;
}

bool AgentTools::IsLayoutPastDefaultPlatform(const ULayoutEditorSystem& Layout) {
	const AStaticMeshActor* Platform = FindDefaultPlatform(Layout);
	const FBox LayoutBounds = Layout.GetLayoutBounds();
	if (!Platform || !LayoutBounds.IsValid) {
		return false;
	}
	const FBox PlatformBounds = Platform->GetComponentsBoundingBox(true);
	return !PlatformBounds.IsInsideOrOnXY(LayoutBounds.Min) || !PlatformBounds.IsInsideOrOnXY(LayoutBounds.Max);
}

FString AgentTools::GetActorLabel(const ULayoutEditorSystem& Layout, const AActor* Actor) {
	if (!Actor) {
		return FString();
	}
	const int32 Index = Layout.FindObject(Actor);
	if (Index != INDEX_NONE) {
		return Layout.GetObjectName(Layout.GetObjects()[Index]);
	}
	const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Actor);
	return Waypoint ? Waypoint->GetWaypointName() : Actor->GetName();
}

FString AgentTools::GetKind(const ULayoutEditorSystem& Layout, int32 TypeIndex) {
	if (Layout.IsSpawnerType(TypeIndex)) {
		return TEXT("spawner");
	}
	if (Layout.IsWaypointType(TypeIndex)) {
		return TEXT("waypoint");
	}
	if (Layout.IsGateType(TypeIndex)) {
		return TEXT("gate");
	}
	if (TypeIndex == Layout.GetDensityAreaType()) {
		return TEXT("density_area");
	}
	if (!Layout.IsPlaceableType(TypeIndex)) {
		return TEXT("level");
	}
	// Escalators and gantries are lane zones too: the more particular first
	const UClass* Class = Layout.GetObjectTypes()[TypeIndex].ActorClass;
	if (Class && Class->IsChildOf<ACrowdEscalator>()) {
		return TEXT("escalator");
	}
	if (Class && Class->IsChildOf<ACrowdGantry>()) {
		return TEXT("gantry");
	}
	if (Class && Class->IsChildOf<ACrowdLaneZone>()) {
		return TEXT("lane_zone");
	}
	if (Class && Class->IsChildOf<ACrowdLift>()) {
		return TEXT("lift");
	}
	return TEXT("block");
}

namespace {
	// In ECrowdLaneFlow's order (the index is the value)
	const TCHAR* const FlowNames[] = { TEXT("two_way"), TEXT("one_way"), TEXT("alternating") };
	constexpr int32 FlowCount = UE_ARRAY_COUNT(FlowNames);
	static_assert(FlowCount == int32(ECrowdLaneFlow::Alternating) + 1, "A name for each ECrowdLaneFlow, in its order");
}

const TCHAR* AgentTools::GetFlowName(ECrowdLaneFlow Flow) {
	return FlowNames[FMath::Min(int32(Flow), FlowCount - 1)];
}

TOptional<ECrowdLaneFlow> AgentTools::FindFlow(const FString& Name) {
	for (int32 Index = 0; Index < FlowCount; ++Index) {
		if (Name.Equals(FlowNames[Index], ESearchCase::IgnoreCase)) {
			return ECrowdLaneFlow(Index);
		}
	}
	return {};
}

TSharedRef<FJsonObject> AgentTools::DescribeObject(const ULayoutEditorSystem& Layout, const FLayoutObject& Object) {
	TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	const AActor* Actor = Object.Actor;
	Json->SetStringField(TEXT("id"), Object.Name);
	Json->SetStringField(TEXT("type"), Layout.GetObjectTypes()[Object.TypeIndex].Name);
	Json->SetStringField(TEXT("kind"), GetKind(Layout, Object.TypeIndex));
	if (!Actor) {
		return Json;
	}

	Json->SetArrayField(TEXT("location"), ToJson(GetBaseLocation(*Actor) / CmPerMetre));
	const FRotator Rotation = Actor->GetActorRotation();
	Json->SetField(TEXT("yaw"), Number(Rotation.Yaw, 2));
	if (!FMath::IsNearlyZero(Rotation.Pitch, 0.01) || !FMath::IsNearlyZero(Rotation.Roll, 0.01)) {
		Json->SetField(TEXT("pitch"), Number(Rotation.Pitch, 2));
		Json->SetField(TEXT("roll"), Number(Rotation.Roll, 2));
	}

	if (const AStaticMeshActor* Block = Cast<AStaticMeshActor>(Actor)) {
		Json->SetArrayField(TEXT("size"), ToJson(ULayoutEditorSystem::GetBlockSize(*Block)));
	}
	// Made by the floorplan importer: its next Generate or Clear replaces it (only said when true)
	if (FLayoutObjectState::IsFromFloorplan(*Actor)) {
		Json->SetBoolField(TEXT("from_floorplan"), true);
	}
	if (const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Actor)) {
		Json->SetStringField(TEXT("name"), Waypoint->GetWaypointName());
		Json->SetArrayField(TEXT("sets"), ToJson(Waypoint->WaypointSets));
		Json->SetArrayField(TEXT("arrival_area"), ToJson(FVector2D(Waypoint->despawnLength, Waypoint->despawnWidth)));
		Json->SetField(TEXT("arrival_tolerance"), Number(Waypoint->arrivalTolerance, 2));
	}
	if (const ACrowdLift* Lift = Cast<ACrowdLift>(Actor)) {
		// Its scale X and Y are the cabin's length (door on +X) and width in metres
		Json->SetArrayField(TEXT("size"), ToJson(Lift->GetActorScale3D().GetAbs()));
		Json->SetNumberField(TEXT("stops"), Lift->StopCount);
		Json->SetField(TEXT("stop_spacing"), Number(Lift->StopSpacingMetres, 2));
		Json->SetField(TEXT("speed"), Number(Lift->SpeedMetresPerSecond, 2));
		Json->SetNumberField(TEXT("capacity"), Lift->GetCapacity());
		// The floors (0 = the first) whose door is at the back of the cabin
		TArray<TSharedPtr<FJsonValue>> Rear;
		for (int32 Stop{}; Stop < Lift->StopCount; ++Stop) {
			if (Lift->HasRearDoor(Stop)) Rear.Add(MakeShared<FJsonValueNumber>(Stop));
		}
		Json->SetArrayField(TEXT("rear_door_stops"), Rear);
		// Where agents wait at each stop (its link's ends): it must be on that floor's navmesh, or no route takes the lift
		TArray<TSharedPtr<FJsonValue>> Lobbies;
		for (int32 Stop = 0; Stop < Lift->StopCount; ++Stop) {
			Lobbies.Add(MakeShared<FJsonValueArray>(ToJson(Lift->GetLobbyLocation(Stop) / CmPerMetre)));
		}
		Json->SetArrayField(TEXT("lobbies"), Lobbies);
		if (const TSharedPtr<FJsonObject> Now = DescribeLiftNow(*Lift)) {
			Json->SetObjectField(TEXT("live"), Now.ToSharedRef());
		}
	}
	if (const ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(Actor)) {
		// Its scale is its size in metres (an escalator's: run, width, rise from its foot)
		Json->SetArrayField(TEXT("size"), ToJson(Zone->GetActorScale3D().GetAbs()));
		Json->SetStringField(TEXT("flow"), GetFlowName(Zone->Flow));
		Json->SetBoolField(TEXT("flow_fixed"), Zone->IsFlowFixed());
		Json->SetBoolField(TEXT("flow_mandatory"), Zone->bFlowMandatory);
		Json->SetNumberField(TEXT("lanes"), Zone->LaneCount);
		Json->SetNumberField(TEXT("effective_lanes"), Zone->GetEffectiveLaneCount());
		Json->SetField(TEXT("belt_speed"), Number(Zone->BeltSpeed, 2));
		Json->SetField(TEXT("max_hold"), Number(Zone->MaxHoldSeconds, 1));
		Json->SetNumberField(TEXT("max_inside"), Zone->MaxAgentsInside);
		Json->SetBoolField(TEXT("accessible"), Zone->IsAccessible());
		if (const ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(Zone)) {
			Json->SetBoolField(TEXT("runs_down"), Escalator->bRunsDown);
			Json->SetField(TEXT("min_width"), Number(Escalator->GetMinWidth() / CmPerMetre, 2));
		}
		if (const TSharedPtr<FJsonObject> Now = DescribeZoneNow(*Zone)) {
			Json->SetObjectField(TEXT("live"), Now.ToSharedRef());
		}
	}
	if (const ADensityArea* DensityArea = Cast<ADensityArea>(Actor)) {
		// Its scale is its size in metres
		Json->SetArrayField(TEXT("size"), ToJson(DensityArea->GetActorScale3D().GetAbs()));
		Json->SetStringField(TEXT("area_type"), FString(GetFruinAreaTypeName(DensityArea->AreaType)).ToLower());
	}
	if (const AThroughputTrigger* Gate = Cast<AThroughputTrigger>(Actor)) {
		// Width and height before the actor's scale, as update_objects sets it (gates placed by tools keep scale 1)
		Json->SetArrayField(TEXT("plane_size"), ToJson(Gate->PlaneSize / CmPerMetre));
	}
	if (const ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Actor)) {
		Json->SetNumberField(TEXT("batch_count"), Spawner->batchCount);
		Json->SetField(TEXT("spawn_delay"), Number(Spawner->spawnDelay, 2));
		Json->SetArrayField(TEXT("spawn_area"), ToJson(FVector2D(Spawner->spawnLength, Spawner->spawnWidth)));
		Json->SetStringField(TEXT("personality"), Spawner->personality ? Spawner->personality->GetDisplayName() : FString());
		if (!Spawner->personalityMix.IsEmpty()) {
			TArray<TSharedPtr<FJsonValue>> Mix;
			for (const FPersonalityMixEntry& Entry : Spawner->personalityMix) {
				if (!Entry.Profile) continue;
				TSharedPtr<FJsonObject> EntryJson = MakeShared<FJsonObject>();
				EntryJson->SetStringField(TEXT("personality"), Entry.Profile->GetDisplayName());
				EntryJson->SetNumberField(TEXT("percent"), Entry.Weight);
				Mix.Add(MakeShared<FJsonValueObject>(EntryJson));
			}
			Json->SetArrayField(TEXT("personality_mix"), Mix);
		}
		Json->SetBoolField(TEXT("spawning_paused"), Spawner->bSpawningPaused);
		TArray<TSharedPtr<FJsonValue>> Steps;
		for (const FControllerEntry& Step : Spawner->controllers) {
			Steps.Add(MakeShared<FJsonValueObject>(StepToJson(Step)));
		}
		Json->SetArrayField(TEXT("steps"), Steps);
	}
	return Json;
}

FVector AgentTools::GetBaseLocation(const AActor& Actor) {
	return Actor.GetActorLocation() - FVector(0.0, 0.0, ULayoutEditorSystem::GetPivotHeightAboveBase(Actor));
}

void AgentTools::SetBaseLocation(AActor& Actor, const FVector& Base) {
	Actor.SetActorLocation(Base + FVector(0.0, 0.0, ULayoutEditorSystem::GetPivotHeightAboveBase(Actor)));
}

TSharedRef<FJsonValue> AgentTools::Number(double Value, int32 Decimals) {
	const double Scale = FMath::Pow(10.0, Decimals);
	const double Rounded = FMath::RoundToDouble(Value * Scale) / Scale;
	// Written as raw text: the JSON writer prints a double with 17 digits
	return MakeShared<FJsonValueNumberString>(FString::SanitizeFloat(Rounded == 0.0 ? 0.0 : Rounded, 0));
}

TArray<TSharedPtr<FJsonValue>> AgentTools::ToJson(const FVector& Metres) {
	return { Number(Metres.X), Number(Metres.Y), Number(Metres.Z) };
}

TArray<TSharedPtr<FJsonValue>> AgentTools::ToJson(const FVector2D& Metres) {
	return { Number(Metres.X), Number(Metres.Y) };
}

TArray<TSharedPtr<FJsonValue>> AgentTools::ToJson(const TArray<FString>& Strings) {
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const FString& String : Strings) {
		Values.Add(MakeShared<FJsonValueString>(String));
	}
	return Values;
}

TArray<TSharedPtr<FJsonValue>> AgentTools::ToJson(const TArray<int32>& Numbers) {
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const int32 Value : Numbers) {
		Values.Add(MakeShared<FJsonValueNumber>(Value));
	}
	return Values;
}

namespace {
	// Field as N numbers (MinCount..MaxCount of them), or false: absent (OutError empty) or malformed (OutError set)
	bool ReadNumbers(const FJsonObject& Args, const TCHAR* Field, int32 MinCount, int32 MaxCount, TArray<double>& Out, FString& OutError) {
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Args.HasField(Field)) {
			return false;
		}
		if (!Args.TryGetArrayField(Field, Values) || Values->Num() < MinCount || Values->Num() > MaxCount) {
			OutError = FString::Printf(TEXT("'%s' must be an array of %d%s numbers."), Field, MinCount, MinCount != MaxCount ? *FString::Printf(TEXT(" or %d"), MaxCount) : TEXT(""));
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Values) {
			double Number = 0.0;
			if (!Value || !Value->TryGetNumber(Number) || !FMath::IsFinite(Number)) {
				OutError = FString::Printf(TEXT("'%s' must contain only numbers."), Field);
				return false;
			}
			Out.Add(Number);
		}
		return true;
	}
}

bool AgentTools::ReadVector(const FJsonObject& Args, const TCHAR* Field, FVector& Out, FString& OutError, bool bAllowXY) {
	TArray<double> Numbers;
	if (!ReadNumbers(Args, Field, bAllowXY ? 2 : 3, 3, Numbers, OutError)) {
		return false;
	}
	Out = FVector(Numbers[0], Numbers[1], Numbers.Num() > 2 ? Numbers[2] : 0.0);
	return true;
}

bool AgentTools::ReadVectorValue(const TSharedPtr<FJsonValue>& Value, FVector& Out) {
	const TArray<TSharedPtr<FJsonValue>>* Coordinates = nullptr;
	if (!Value || !Value->TryGetArray(Coordinates) || Coordinates->Num() != 3) {
		return false;
	}
	for (int32 Axis = 0; Axis < 3; ++Axis) {
		double Coordinate = 0.0;
		if (!(*Coordinates)[Axis] || !(*Coordinates)[Axis]->TryGetNumber(Coordinate) || !FMath::IsFinite(Coordinate)) {
			return false;
		}
		Out[Axis] = Coordinate;
	}
	return true;
}

bool AgentTools::IsNavmeshRebuilding(UNavigationSystemV1* Nav) {
	return Nav && (Nav->IsNavigationBuildInProgress() || Nav->HasDirtyAreasQueued());
}

bool AgentTools::ReadVector2D(const FJsonObject& Args, const TCHAR* Field, FVector2D& Out, FString& OutError) {
	TArray<double> Numbers;
	if (!ReadNumbers(Args, Field, 2, 2, Numbers, OutError)) {
		return false;
	}
	Out = FVector2D(Numbers[0], Numbers[1]);
	return true;
}

bool AgentTools::ReadStrings(const FJsonObject& Args, const TCHAR* Field, TArray<FString>& Out) {
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Args.TryGetArrayField(Field, Values)) {
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Values) {
		FString Text;
		if (!Value || !Value->TryGetString(Text)) {
			return false;
		}
		Out.Add(Text);
	}
	return true;
}

void AgentTools::ReleaseEditorSelection(UWorld& World) {
	if (UImGuiSystem* Editor = World.GetSubsystem<UImGuiSystem>()) {
		Editor->ReleaseSelection();
	}
}

TSharedRef<FJsonObject> AgentTools::StepToJson(const FControllerEntry& Step) {
	TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	FString Type = TEXT("unknown");
	for (const FStepKind& Kind : GetStepKinds()) {
		if (Step.Fragment.GetScriptStruct() == Kind.Struct) {
			Type = Kind.Name;
		}
	}
	Json->SetStringField(TEXT("type"), Type);
	// Without a target (a step added in the editor and not set yet) there's only the type, which StepFromJson takes back
	if (Step.HasTarget()) {
		Json->SetStringField(TEXT("mode"), Step.Mode == EControllerNameMode::SET ? TEXT("SET") : TEXT("NAME"));
		Json->SetStringField(TEXT("target"), Step.Name);
		Json->SetStringField(TEXT("target_class"), Step.ActorClass->IsChildOf<ASpawnerWaypoint>() ? TEXT("spawner") : TEXT("waypoint"));
	}
	return Json;
}

bool AgentTools::StepFromJson(UWorld& World, const FJsonObject& Json, FControllerEntry& OutStep, FString& OutError) {
	FString Type;
	Json.TryGetStringField(TEXT("type"), Type);
	const FStepKind* Kind = nullptr;
	for (const FStepKind& Candidate : GetStepKinds()) {
		if (Type.Equals(Candidate.Name, ESearchCase::IgnoreCase)) {
			Kind = &Candidate;
		}
	}
	if (!Kind) {
		OutError = FString::Printf(TEXT("Unknown step type '%s' (walk, end, loop or queue)."), *Type);
		return false;
	}

	OutStep = FControllerEntry();
	OutStep.Fragment.InitializeAsScriptStruct(Kind->Struct);
	if (Kind->Struct == FControllerEndFragment::StaticStruct()) {
		return true;	// Despawn: no target
	}

	FString Mode = TEXT("NAME");
	Json.TryGetStringField(TEXT("mode"), Mode);
	if (!Mode.Equals(TEXT("NAME"), ESearchCase::IgnoreCase) && !Mode.Equals(TEXT("SET"), ESearchCase::IgnoreCase)) {
		OutError = FString::Printf(TEXT("Step mode '%s' must be NAME or SET."), *Mode);
		return false;
	}
	OutStep.Mode = Mode.Equals(TEXT("SET"), ESearchCase::IgnoreCase) ? EControllerNameMode::SET : EControllerNameMode::NAME;
	Json.TryGetStringField(TEXT("target"), OutStep.Name);
	OutStep.Name.TrimStartAndEndInline();
	if (OutStep.Name.IsEmpty()) {
		return true;	// No target yet: the spawner waits until it has one (validate_layout says so)
	}

	FString TargetClass;
	if (Json.TryGetStringField(TEXT("target_class"), TargetClass)) {
		if (TargetClass.Equals(TEXT("spawner"), ESearchCase::IgnoreCase)) {
			OutStep.ActorClass = ASpawnerWaypoint::StaticClass();
		} else if (TargetClass.Equals(TEXT("waypoint"), ESearchCase::IgnoreCase)) {
			OutStep.ActorClass = AWaypoint::StaticClass();
		} else {
			OutError = FString::Printf(TEXT("target_class '%s' must be waypoint or spawner."), *TargetClass);
			return false;
		}
	} else {
		// Names and sets are per class: a name only a spawner has means the spawner
		const UWaypointHandlerSubsystem* Waypoints = World.GetSubsystem<UWaypointHandlerSubsystem>();
		const bool bSpawnerOnly = Waypoints && OutStep.Mode == EControllerNameMode::NAME
			&& !Waypoints->GetWaypointByName<AWaypoint>(OutStep.Name) && Waypoints->GetWaypointByName<ASpawnerWaypoint>(OutStep.Name);
		OutStep.ActorClass = bSpawnerOnly ? ASpawnerWaypoint::StaticClass() : AWaypoint::StaticClass();
	}
	return true;
}

UCrowdPersonalityProfile* AgentTools::FindPersonality(UWorld& World, const FString& NameOrId) {
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(&World);
	if (!Library) {
		return nullptr;
	}
	FGuid Id;
	if (FGuid::Parse(NameOrId, Id)) {
		return Library->FindById(Id);
	}
	UCrowdPersonalityProfile* Named = Library->FindByName(NameOrId);
	if (Named) {
		return Named;
	}
	// An asset's name or path, as before personalities could be edited
	const FString Trimmed = NameOrId.TrimStartAndEnd();
	for (UCrowdPersonalityProfile* Profile : Library->GetAll()) {
		if (!Profile->SourceAsset.IsNull() && (Profile->SourceAsset.GetAssetName().Equals(Trimmed, ESearchCase::IgnoreCase)
			|| Profile->SourceAsset.ToString().Equals(Trimmed, ESearchCase::IgnoreCase))) {
			return Profile;
		}
	}
	return nullptr;
}
