// get_layout, list_object_types, place_objects, update_objects, delete_objects, undo, redo, fit_floor
#include "AgentTools.h"

#include "BaseWaypoint.h"
#include "CrowdEscalator.h"
#include "CrowdLaneZone.h"
#include "CrowdLiftActor.h"
#include "DensityArea.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "LayoutEditorSystem.h"
#include "LayoutObjectState.h"
#include "LayoutUndoRedoSystem.h"
#include "LayoutWaypointNames.h"
#include "SpawnerWaypoint.h"
#include "ThroughputTrigger.h"
#include "WaypointHandlerSubsystem.h"

using namespace AgentTools;

namespace {
	// Smallest gate plane, in metres
	constexpr double MinPlaneSize = 0.1;

	// Smallest side of an object sized by its scale (Density Areas, lane zones, escalators, gantries, lifts), in metres
	constexpr double MinScaledSize = 0.1;

	/** What an object can be given, which decides the fields an item may have */
	struct FObjectKind {
		bool bBlock = false;	// size
		bool bGate = false;	// plane_size
		bool bWaypoint = false;	// name, sets, arrival_area, arrival_tolerance (waypoints and spawners)
		bool bDensityArea = false;	// size, area_type
		bool bLaneZone = false;	// size (its scale), lanes, flow_mandatory, belt_speed, max_hold, max_inside (lane zones, escalators, gantries)
		bool bFlowFixed = false;	// a zone whose flow is part of what it is (an escalator): no flow
		bool bEscalator = false;	// runs_down
		bool bLift = false;	// size (its scale), stops, stop_spacing, speed, rear_door_stops
		int32 LiftStops = 0;	// A lift's floors now (its class's for a new one): what rear_door_stops is checked against without 'stops'
	};

	// Fills in the zone and lift fields from Actor (an object, or its class's default object)
	void AddZoneAndLiftKind(FObjectKind& Kind, const AActor* Actor) {
		const ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(Actor);
		Kind.bLaneZone = Zone != nullptr;
		Kind.bFlowFixed = Zone && Zone->IsFlowFixed();
		Kind.bEscalator = Actor && Actor->IsA<ACrowdEscalator>();
		const ACrowdLift* Lift = Cast<ACrowdLift>(Actor);
		Kind.bLift = Lift != nullptr;
		Kind.LiftStops = Lift ? Lift->StopCount : 0;
	}

	FObjectKind GetTypeKind(const ULayoutEditorSystem& Layout, int32 TypeIndex) {
		FObjectKind Kind{ Layout.IsMeshType(TypeIndex), Layout.IsGateType(TypeIndex), Layout.IsWaypointType(TypeIndex) || Layout.IsSpawnerType(TypeIndex),
			TypeIndex == Layout.GetDensityAreaType() };
		const UClass* Class = Layout.GetObjectTypes()[TypeIndex].ActorClass;
		AddZoneAndLiftKind(Kind, Class ? Class->GetDefaultObject<AActor>() : nullptr);
		return Kind;
	}

	FObjectKind GetActorKind(const AActor& Actor) {
		FObjectKind Kind{ Actor.IsA<AStaticMeshActor>(), Actor.IsA<AThroughputTrigger>(), Actor.IsA<ABaseWaypoint>(), Actor.IsA<ADensityArea>() };
		AddZoneAndLiftKind(Kind, &Actor);
		return Kind;
	}

	/** One item of place_objects or update_objects, read and checked before anything changes */
	struct FItemEdit {
		TOptional<FVector> LocationCm;
		bool bLocationXYOnly = false;	// Only x and y were given
		TOptional<double> Yaw;
		TOptional<double> Pitch;
		TOptional<double> Roll;
		TOptional<FVector> SizeM;
		TOptional<FVector2D> PlaneSizeCm;
		TOptional<TArray<FString>> Sets;
		TOptional<FString> Name;
		TOptional<FVector2D> ArrivalAreaM;	// Length, width
		TOptional<double> ArrivalToleranceM;
		TOptional<EFruinAreaType> AreaType;

		// Lane zones (escalators, gantries); clamped by the zone's setters, as the panel's are
		TOptional<ECrowdLaneFlow> Flow;
		TOptional<bool> bFlowMandatory;
		TOptional<double> LaneCount;
		TOptional<double> BeltSpeed;	// m/s
		TOptional<double> MaxHoldSeconds;
		TOptional<double> MaxAgentsInside;
		TOptional<bool> bRunsDown;	// Escalators

		// Lifts; clamped by the lift's setters
		TOptional<double> LiftStops;
		TOptional<double> LiftSpacingM;
		TOptional<double> LiftSpeed;	// m/s
		TOptional<int32> RearDoorStops;	// A bit per floor whose door is at the back
	};

	bool ReadOptionalNumber(const FJsonObject& Item, const TCHAR* Field, TOptional<double>& Out, FString& OutError) {
		if (!Item.HasField(Field)) {
			return true;
		}
		double Value = 0.0;
		if (!Item.TryGetNumberField(Field, Value) || !FMath::IsFinite(Value)) {
			OutError = FString::Printf(TEXT("'%s' must be a number."), Field);
			return false;
		}
		Out = Value;
		return true;
	}

	// ReadOptionalNumber, and an error if it's given to an object it doesn't apply to (bApplies false; AppliesTo names those it does)
	bool ReadNumberFor(const FJsonObject& Item, const TCHAR* Field, bool bApplies, const TCHAR* AppliesTo, TOptional<double>& Out, FString& OutError) {
		if (!ReadOptionalNumber(Item, Field, Out, OutError)) {
			return false;
		}
		if (Out && !bApplies) {
			OutError = FString::Printf(TEXT("'%s' only applies to %s."), Field, AppliesTo);
			return false;
		}
		return true;
	}

	// As ReadNumberFor, for a true / false field
	bool ReadBoolFor(const FJsonObject& Item, const TCHAR* Field, bool bApplies, const TCHAR* AppliesTo, TOptional<bool>& Out, FString& OutError) {
		if (!Item.HasField(Field)) {
			return true;
		}
		bool bValue = false;
		if (!Item.TryGetBoolField(Field, bValue)) {
			OutError = FString::Printf(TEXT("'%s' must be true or false."), Field);
			return false;
		}
		if (!bApplies) {
			OutError = FString::Printf(TEXT("'%s' only applies to %s."), Field, AppliesTo);
			return false;
		}
		Out = bValue;
		return true;
	}

	// The lane zone and lift fields of Item into OutEdit (ReadItemEdit's part for them)
	bool ReadZoneAndLiftEdit(const FJsonObject& Item, const FObjectKind& Kind, FItemEdit& OutEdit, FString& OutError) {
		const TCHAR* const ZoneTypesText = TEXT("lane zones, escalators and gantries");
		if (Item.HasField(TEXT("flow"))) {
			FString FlowName;
			if (!Kind.bLaneZone || Kind.bFlowFixed) {
				OutError = Kind.bFlowFixed ? TEXT("An escalator's flow is always one-way: give 'runs_down' to turn it round.")
					: TEXT("'flow' only applies to lane zones and gantries.");
				return false;
			}
			OutEdit.Flow = Item.TryGetStringField(TEXT("flow"), FlowName) ? FindFlow(FlowName) : TOptional<ECrowdLaneFlow>();
			if (!OutEdit.Flow) {
				OutError = TEXT("'flow' must be two_way, one_way or alternating.");
				return false;
			}
		}
		if (!ReadBoolFor(Item, TEXT("flow_mandatory"), Kind.bLaneZone, ZoneTypesText, OutEdit.bFlowMandatory, OutError)
			|| !ReadNumberFor(Item, TEXT("lanes"), Kind.bLaneZone, ZoneTypesText, OutEdit.LaneCount, OutError)
			|| !ReadNumberFor(Item, TEXT("belt_speed"), Kind.bLaneZone, ZoneTypesText, OutEdit.BeltSpeed, OutError)
			|| !ReadNumberFor(Item, TEXT("max_hold"), Kind.bLaneZone, ZoneTypesText, OutEdit.MaxHoldSeconds, OutError)
			|| !ReadNumberFor(Item, TEXT("max_inside"), Kind.bLaneZone, ZoneTypesText, OutEdit.MaxAgentsInside, OutError)
			|| !ReadBoolFor(Item, TEXT("runs_down"), Kind.bEscalator, TEXT("escalators"), OutEdit.bRunsDown, OutError)
			|| !ReadNumberFor(Item, TEXT("stops"), Kind.bLift, TEXT("lifts"), OutEdit.LiftStops, OutError)
			|| !ReadNumberFor(Item, TEXT("stop_spacing"), Kind.bLift, TEXT("lifts"), OutEdit.LiftSpacingM, OutError)
			|| !ReadNumberFor(Item, TEXT("speed"), Kind.bLift, TEXT("lifts"), OutEdit.LiftSpeed, OutError)) {
			return false;
		}
		if (Item.HasField(TEXT("rear_door_stops"))) {
			const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
			if (!Kind.bLift) {
				OutError = TEXT("'rear_door_stops' only applies to lifts.");
				return false;
			}
			// Its floors after this edit (SetStops clamps them so): SetRearDoorStops would drop a floor past the last without a word
			const int32 Stops = OutEdit.LiftStops ? FMath::Clamp(FMath::RoundToInt(*OutEdit.LiftStops), ACrowdLift::MinStops, ACrowdLift::MaxStops) : Kind.LiftStops;
			int32 Mask = 0;
			bool bValid = Item.TryGetArrayField(TEXT("rear_door_stops"), Values);
			for (int32 Index = 0; bValid && Index < Values->Num(); ++Index) {
				double Floor = -1.0;
				bValid = (*Values)[Index] && (*Values)[Index]->TryGetNumber(Floor) && Floor >= 0.0 && Floor < Stops && Floor == FMath::FloorToDouble(Floor);
				Mask |= bValid ? 1 << int32(Floor) : 0;
			}
			if (!bValid) {
				OutError = FString::Printf(TEXT("'rear_door_stops' must be an array of floor numbers, 0 (the lowest) to %d (it has %d floors)."), Stops - 1, Stops);
				return false;
			}
			OutEdit.RearDoorStops = Mask;
		}
		return true;
	}

	/**
	 * Reads Item into OutEdit, checking every field is well formed and applies to Kind. False with OutError otherwise.
	 * CurrentName: an existing object's name (an item repeating it changes nothing; another one renames it); null for a new object.
	 */
	bool ReadItemEdit(const FJsonObject& Item, const FObjectKind& Kind, const FString* CurrentName, FItemEdit& OutEdit, FString& OutError) {
		FVector Vector;
		if (ReadVector(Item, TEXT("location"), Vector, OutError, /*bAllowXY*/ true)) {
			const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
			OutEdit.bLocationXYOnly = Item.TryGetArrayField(TEXT("location"), Values) && Values->Num() == 2;
			OutEdit.LocationCm = Vector * CmPerMetre;
		}
		if (!OutError.IsEmpty() || !ReadOptionalNumber(Item, TEXT("yaw"), OutEdit.Yaw, OutError)
			|| !ReadOptionalNumber(Item, TEXT("pitch"), OutEdit.Pitch, OutError) || !ReadOptionalNumber(Item, TEXT("roll"), OutEdit.Roll, OutError)) {
			return false;
		}

		if (ReadVector(Item, TEXT("size"), Vector, OutError)) {
			if (!Kind.bBlock && !Kind.bDensityArea && !Kind.bLaneZone && !Kind.bLift) {
				OutError = TEXT("'size' only applies to blocks (walls, floors, boxes...), Density Areas, lane zones, escalators, gantries and lifts.");
				return false;
			}
			OutEdit.SizeM = Vector;
		} else if (!OutError.IsEmpty()) {
			return false;
		}

		if (Item.HasField(TEXT("area_type"))) {
			FString AreaTypeName;
			if (!Kind.bDensityArea || !Item.TryGetStringField(TEXT("area_type"), AreaTypeName)) {
				OutError = Kind.bDensityArea ? TEXT("'area_type' must be a string.") : TEXT("'area_type' only applies to Density Areas.");
				return false;
			}
			OutEdit.AreaType = FindFruinAreaType(AreaTypeName);
			if (!OutEdit.AreaType) {
				OutError = TEXT("'area_type' must be walkway, stairway or queuing.");
				return false;
			}
		}

		FVector2D PlaneSize;
		if (ReadVector2D(Item, TEXT("plane_size"), PlaneSize, OutError)) {
			if (!Kind.bGate) {
				OutError = TEXT("'plane_size' only applies to throughput gates.");
				return false;
			}
			OutEdit.PlaneSizeCm = PlaneSize.ComponentMax(FVector2D(MinPlaneSize)) * CmPerMetre;
		} else if (!OutError.IsEmpty()) {
			return false;
		}

		if (Item.HasField(TEXT("sets"))) {
			TArray<FString> Sets;
			if (!Kind.bWaypoint || !ReadStrings(Item, TEXT("sets"), Sets)) {
				OutError = Kind.bWaypoint ? TEXT("'sets' must be an array of strings.") : TEXT("'sets' only applies to waypoints and spawners.");
				return false;
			}
			OutEdit.Sets = MoveTemp(Sets);
		}

		FVector2D ArrivalArea;
		if (ReadVector2D(Item, TEXT("arrival_area"), ArrivalArea, OutError)) {
			if (!Kind.bWaypoint) {
				OutError = TEXT("'arrival_area' only applies to waypoints and spawners.");
				return false;
			}
			OutEdit.ArrivalAreaM = ArrivalArea;	// Clamped when applied (ABaseWaypoint::SetArrivalArea)
		} else if (!OutError.IsEmpty()) {
			return false;
		}
		if (!ReadNumberFor(Item, TEXT("arrival_tolerance"), Kind.bWaypoint, TEXT("waypoints and spawners"), OutEdit.ArrivalToleranceM, OutError)
			|| !ReadZoneAndLiftEdit(Item, Kind, OutEdit, OutError)) {
			return false;
		}

		if (Item.HasField(TEXT("name"))) {
			FString Name;
			if (!Kind.bWaypoint || !Item.TryGetStringField(TEXT("name"), Name)) {
				OutError = !Kind.bWaypoint ? TEXT("'name' only applies to waypoints and spawners.") : TEXT("'name' must be a string.");
				return false;
			}
			Name.TrimStartAndEndInline();
			if (CurrentName && Name.IsEmpty()) {
				OutError = TEXT("'name' can't be empty.");
				return false;
			}
			// An existing object repeating its name changes nothing (case counts: a rename may only change it)
			if (!CurrentName || !Name.Equals(*CurrentName, ESearchCase::CaseSensitive)) {
				OutEdit.Name = Name;
			}
		}
		return true;
	}

	/**
	 * Gives a lane zone or lift the edit's settings: a photo of it with the edit on top, put back as undo and the layout
	 * files do (FLayoutObjectState::ApplyLaneZoneSettings / ApplyLiftSettings: only what differs is set, through the panel's
	 * clamping setters). Also before BeginPlay (place_objects), so lanes and lift links are first built with them
	 */
	void ApplyZoneAndLiftEdit(AActor& Actor, const FItemEdit& Edit) {
		ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(&Actor);
		ACrowdLift* Lift = Cast<ACrowdLift>(&Actor);
		if (!Zone && !Lift) {
			return;
		}
		FLayoutObjectState State;
		State.Refresh(Actor);
		State.LaneFlow = Edit.Flow.Get(State.LaneFlow);
		State.bFlowMandatory = Edit.bFlowMandatory.Get(State.bFlowMandatory);
		State.LaneCount = Edit.LaneCount ? FMath::RoundToInt(*Edit.LaneCount) : State.LaneCount;
		State.BeltSpeed = float(Edit.BeltSpeed.Get(State.BeltSpeed));
		State.MaxHoldSeconds = float(Edit.MaxHoldSeconds.Get(State.MaxHoldSeconds));
		State.MaxAgentsInside = Edit.MaxAgentsInside ? FMath::RoundToInt(*Edit.MaxAgentsInside) : State.MaxAgentsInside;
		State.bEscalatorDown = Edit.bRunsDown.Get(State.bEscalatorDown);
		State.LiftStops = Edit.LiftStops ? FMath::RoundToInt(*Edit.LiftStops) : State.LiftStops;
		State.LiftSpacing = float(Edit.LiftSpacingM.Get(State.LiftSpacing));
		State.LiftSpeed = float(Edit.LiftSpeed.Get(State.LiftSpeed));
		State.LiftRearDoors = Edit.RearDoorStops.Get(State.LiftRearDoors);
		if (Zone) {
			State.ApplyLaneZoneSettings(*Zone);
		}
		if (Lift) {
			State.ApplyLiftSettings(*Lift);
		}
	}

	/** Applies everything but the name to Actor, then stands it on Base (cm) */
	void ApplyItemEdit(AActor& Actor, const FItemEdit& Edit, const FVector& Base) {
		FRotator Rotation = Actor.GetActorRotation();
		Rotation.Yaw = Edit.Yaw.Get(Rotation.Yaw);
		Rotation.Pitch = Edit.Pitch.Get(Rotation.Pitch);
		Rotation.Roll = Edit.Roll.Get(Rotation.Roll);
		Actor.SetActorRotation(Rotation);
		if (AStaticMeshActor* Block = Cast<AStaticMeshActor>(&Actor); Block && Edit.SizeM) {
			ULayoutEditorSystem::SetBlockSize(*Block, *Edit.SizeM);
		}
		if (ADensityArea* DensityArea = Cast<ADensityArea>(&Actor)) {
			if (Edit.SizeM) {
				DensityArea->SetActorScale3D(Edit.SizeM->ComponentMax(FVector(MinScaledSize)));	// Its scale is its size in metres
			}
			if (Edit.AreaType) {
				DensityArea->SetAreaType(*Edit.AreaType);
			}
		}
		if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(&Actor); Gate && Edit.PlaneSizeCm) {
			Gate->SetPlaneSize(*Edit.PlaneSizeCm);
		}
		ApplyZoneAndLiftEdit(Actor, Edit);
		// A lane zone's, an escalator's, a gantry's or a lift's scale is its size in metres (a mirrored one stays mirrored).
		// A lift's height is its floors', so its Z is kept. An escalator is never narrower than its lanes need (after the lane
		// count above): its Tick would widen it a frame later, after the undo step has recorded the narrow one
		ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(&Actor);
		if ((Edit.SizeM && (Actor.IsA<ACrowdLaneZone>() || Actor.IsA<ACrowdLift>())) || Escalator) {
			const FVector OldScale = Actor.GetActorScale3D();
			const FVector Sign(OldScale.X < 0.0 ? -1.0 : 1.0, OldScale.Y < 0.0 ? -1.0 : 1.0, OldScale.Z < 0.0 ? -1.0 : 1.0);
			FVector Size = Edit.SizeM ? Edit.SizeM->ComponentMax(FVector(MinScaledSize)) : OldScale.GetAbs();
			if (Actor.IsA<ACrowdLift>()) {
				Size.Z = FMath::Abs(OldScale.Z);
			}
			if (Escalator) {
				Size.Y = FMath::Max(Size.Y, double(Escalator->GetMinWidth()) / CmPerMetre);
			}
			if (!(Size * Sign).Equals(OldScale)) {
				Actor.SetActorScale3D(Size * Sign);
			}
		}
		ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&Actor);
		if (Waypoint && Edit.Sets && Waypoint->WaypointSets != ABaseWaypoint::CleanSetNames(*Edit.Sets)) {
			Waypoint->SetWaypointSets(*Edit.Sets);
		}
		if (Waypoint && Edit.ArrivalAreaM) {
			Waypoint->SetArrivalArea(float(Edit.ArrivalAreaM->X), float(Edit.ArrivalAreaM->Y));
		}
		if (Waypoint && Edit.ArrivalToleranceM) {
			Waypoint->SetArrivalTolerance(float(*Edit.ArrivalToleranceM));
		}
		// Last: a new size or plane changes how high the pivot must be
		SetBaseLocation(Actor, Base);
		if (ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(&Actor)) {
			Spawner->UpdateSpawnAreaDisplay();	// Its Tick does it, but not while paused
		}
	}

	// Objects of an array field of Args (place_objects, update_objects), or false if it isn't an array of objects
	bool ReadObjectArray(const FJsonObject& Args, const TCHAR* Field, TArray<TSharedPtr<FJsonObject>>& Out) {
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Args.TryGetArrayField(Field, Values)) {
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Values) {
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (!Value || !Value->TryGetObject(Object)) {
				return false;
			}
			Out.Add(*Object);
		}
		return true;
	}

	TSharedRef<FJsonValue> MakeItemError(int32 Index, const FString& Message) {
		TSharedRef<FJsonObject> Error = MakeShared<FJsonObject>();
		Error->SetNumberField(TEXT("index"), Index);
		Error->SetStringField(TEXT("error"), Message);
		return MakeShared<FJsonValueObject>(Error);
	}

	/** A batch tool's answer: what worked, what didn't (an error only if nothing worked) */
	FLayoutAgentToolResult MakeBatchResult(const TCHAR* DoneField, TArray<TSharedPtr<FJsonValue>>&& DoneItems, TArray<TSharedPtr<FJsonValue>>&& Errors) {
		const bool bNothingDone = DoneItems.IsEmpty() && !Errors.IsEmpty();
		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetArrayField(DoneField, DoneItems);
		Result->SetArrayField(TEXT("errors"), Errors);
		FLayoutAgentToolResult ToolResult = FLayoutAgentToolResult::Ok(Result);
		ToolResult.bError = bNothingDone;
		return ToolResult;
	}

	void RunGetLayout(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		bool bIncludeLevel = true;
		Args.TryGetBoolField(TEXT("include_level_objects"), bIncludeLevel);

		TArray<TSharedPtr<FJsonValue>> Objects;
		for (const FLayoutObject& Object : Layout.GetObjects()) {
			if (Object.Actor && (bIncludeLevel || Layout.IsPlaceableType(Object.TypeIndex))) {
				Objects.Add(MakeShared<FJsonValueObject>(DescribeObject(Layout, Object)));
			}
		}
		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetArrayField(TEXT("objects"), Objects);
		const FBox Bounds = Layout.GetLayoutBounds();
		if (Bounds.IsValid) {
			TSharedRef<FJsonObject> BoundsJson = MakeShared<FJsonObject>();
			BoundsJson->SetArrayField(TEXT("min"), ToJson(Bounds.Min / CmPerMetre));
			BoundsJson->SetArrayField(TEXT("max"), ToJson(Bounds.Max / CmPerMetre));
			Result->SetObjectField(TEXT("bounds"), BoundsJson);
		}
		Done(FLayoutAgentToolResult::Ok(Result));
	}

	void RunListObjectTypes(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		TArray<TSharedPtr<FJsonValue>> Types;
		const TArray<FLayoutObjectType>& ObjectTypes = Layout.GetObjectTypes();
		for (int32 TypeIndex = 0; TypeIndex < ObjectTypes.Num(); ++TypeIndex) {
			if (!Layout.IsPlaceableType(TypeIndex)) {
				continue;
			}
			TSharedRef<FJsonObject> Type = MakeShared<FJsonObject>();
			Type->SetStringField(TEXT("name"), ObjectTypes[TypeIndex].Name);
			Type->SetStringField(TEXT("kind"), GetKind(Layout, TypeIndex));
			if (Layout.IsMeshType(TypeIndex)) {
				Type->SetArrayField(TEXT("default_size"), ToJson(Layout.GetDefaultSize(TypeIndex)));
			} else if (const FObjectKind Kind = GetTypeKind(Layout, TypeIndex); Kind.bLaneZone || Kind.bLift || Kind.bDensityArea) {
				// Their size is their scale, in metres: what a new one gets without a size (a lift's Z is its class's scale, not a height:
				// its height comes from its stops)
				Type->SetArrayField(TEXT("default_size"), ToJson(Layout.GetSpawnTransform(TypeIndex, FVector::ZeroVector).GetScale3D().GetAbs()));
			}
			Types.Add(MakeShared<FJsonValueObject>(Type));
		}
		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetArrayField(TEXT("types"), Types);
		Done(FLayoutAgentToolResult::Ok(Result));
	}

	void RunPlaceObjects(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		TArray<TSharedPtr<FJsonObject>> Items;
		if (!ReadObjectArray(Args, TEXT("objects"), Items)) {
			Done(FLayoutAgentToolResult::Error(TEXT("'objects' must be an array of objects.")));
			return;
		}

		TArray<AActor*> Placed;
		TArray<TSharedPtr<FJsonValue>> PlacedJson;
		TArray<TSharedPtr<FJsonValue>> Errors;
		for (int32 Index = 0; Index < Items.Num(); ++Index) {
			const FJsonObject& Item = *Items[Index];
			FString TypeName;
			Item.TryGetStringField(TEXT("type"), TypeName);
			const int32 TypeIndex = Layout.FindObjectType(TypeName);
			if (TypeIndex == INDEX_NONE || !Layout.IsPlaceableType(TypeIndex)) {
				Errors.Add(MakeItemError(Index, FString::Printf(TEXT("Unknown object type '%s' (see list_object_types)."), *TypeName)));
				continue;
			}
			FItemEdit Edit;
			FString ItemError;
			const FObjectKind Kind = GetTypeKind(Layout, TypeIndex);
			if (!ReadItemEdit(Item, Kind, /*CurrentName*/ nullptr, Edit, ItemError) || !Edit.LocationCm) {
				Errors.Add(MakeItemError(Index, ItemError.IsEmpty() ? TEXT("'location' is required.") : ItemError));
				continue;
			}

			auto BeforeBeginPlay = [&Edit](AActor& NewActor) {
				// Registered under this name in BeginPlay
				if (ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&NewActor); Waypoint && Edit.Name) {
					Waypoint->WaypointName = *Edit.Name;
				}
				// Lanes and lift links are first built with them
				ApplyZoneAndLiftEdit(NewActor, Edit);
			};
			// At its type's own size (a Lane Zone's box is 10 m by 3 m by its class's scale), or one sized by its scale at
			// the size given (a lift's height is its class's own: Z 0). ApplyItemEdit below gives the rest; the size and
			// settings already given change nothing there
			AActor* Actor = nullptr;
			if (Edit.SizeM && (Kind.bLaneZone || Kind.bLift)) {
				const FVector Size = Edit.SizeM->ComponentMax(FVector(MinScaledSize));
				Actor = Layout.SpawnObjectScaled(TypeIndex, *Edit.LocationCm, 0.f, Kind.bLift ? FVector(Size.X, Size.Y, 0.0) : Size, BeforeBeginPlay);
			} else {
				Actor = Layout.SpawnObject(TypeIndex, *Edit.LocationCm, 0.f, FVector::OneVector, BeforeBeginPlay);
			}
			if (!Actor) {
				Errors.Add(MakeItemError(Index, TEXT("Couldn't spawn it.")));
				continue;
			}
			ApplyItemEdit(*Actor, Edit, *Edit.LocationCm);	// z = 0 when only x, y are given
			Placed.Add(Actor);

			TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetNumberField(TEXT("index"), Index);
			Entry->SetStringField(TEXT("id"), GetObjectId(Layout, Actor));
			if (const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Actor)) {
				Entry->SetStringField(TEXT("name"), Waypoint->GetWaypointName());
				if (Edit.Name && Waypoint->GetWaypointName() != *Edit.Name) {
					Entry->SetStringField(TEXT("warning"), FString::Printf(TEXT("The name '%s' was taken; it's called '%s'."), **Edit.Name, *Waypoint->GetWaypointName()));
				}
			}
			PlacedJson.Add(MakeShared<FJsonValueObject>(Entry));
		}

		if (ULayoutUndoRedoSystem* Undo = World.GetSubsystem<ULayoutUndoRedoSystem>(); Undo && !Placed.IsEmpty()) {
			Undo->RecordPlaced(Placed);
		}
		Done(MakeBatchResult(TEXT("placed"), MoveTemp(PlacedJson), MoveTemp(Errors)));
	}

	void RunUpdateObjects(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		TArray<TSharedPtr<FJsonObject>> Items;
		if (!ReadObjectArray(Args, TEXT("objects"), Items)) {
			Done(FLayoutAgentToolResult::Error(TEXT("'objects' must be an array of objects.")));
			return;
		}

		// Read and check every item first: one with an error changes nothing, and the undo step has every object's "before"
		TArray<AActor*> Actors;
		TArray<FItemEdit> Edits;
		TArray<int32> ItemIndices;	// Per edit: its index in objects, for errors found while applying
		TArray<AActor*> UndoActors;	// Actors and the spawners whose steps go to a renamed one by its old name
		TArray<TSharedPtr<FJsonValue>> Errors;
		const UWaypointHandlerSubsystem* Waypoints = World.GetSubsystem<UWaypointHandlerSubsystem>();
		for (int32 Index = 0; Index < Items.Num(); ++Index) {
			FString Id;
			Items[Index]->TryGetStringField(TEXT("id"), Id);
			const FLayoutObject* Object = FindObject(Layout, Id);
			if (!Object || !Object->Actor) {
				Errors.Add(MakeItemError(Index, FString::Printf(TEXT("No object with id '%s'."), *Id)));
				continue;
			}
			FItemEdit Edit;
			FString ItemError;
			const FString& CurrentName = Layout.GetObjectName(*Object);
			if (!ReadItemEdit(*Items[Index], GetActorKind(*Object->Actor), &CurrentName, Edit, ItemError)) {
				Errors.Add(MakeItemError(Index, ItemError));
				continue;
			}
			TArray<ASpawnerWaypoint*> Spawners;
			if (const ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Object->Actor); Waypoint && Edit.Name) {
				// Another waypoint of its class holds the name (a waypoint's old names don't count: GetWaypointsOfType has only names in use)
				const TMap<FString, AActor*>* Named = Waypoints ? Waypoints->GetWaypointsOfType(Waypoint->GetRegisteredClass()) : nullptr;
				AActor* const* Holder = Named ? Named->Find(*Edit.Name) : nullptr;
				if (Holder && *Holder != Waypoint) {
					Errors.Add(MakeItemError(Index, FString::Printf(TEXT("The name '%s' is in use."), **Edit.Name)));
					continue;
				}
				Spawners = LayoutWaypointNames::FindSpawnersTargeting(Layout, Waypoint->GetRegisteredClass(), Waypoint->GetWaypointName());
			}
			Actors.Add(Object->Actor);
			UndoActors.AddUnique(Object->Actor);
			for (ASpawnerWaypoint* Spawner : Spawners) {
				UndoActors.AddUnique(Spawner);
			}
			Edits.Add(MoveTemp(Edit));
			ItemIndices.Add(Index);
		}

		TArray<int32> RefusedNames;	// Edits whose name an earlier item of the batch took
		auto ApplyAll = [&Layout, &Actors, &Edits, &RefusedNames]() {
			for (int32 Index = 0; Index < Actors.Num(); ++Index) {
				// A rename takes the spawner steps going to the waypoint by name with it (their "before" is in UndoActors)
				ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Actors[Index]);
				if (Waypoint && Edits[Index].Name && !LayoutWaypointNames::RenameWaypointUnrecorded(Layout, *Waypoint, *Edits[Index].Name)) {
					RefusedNames.Add(Index);
				}
				FVector Base = GetBaseLocation(*Actors[Index]);
				if (const TOptional<FVector>& Location = Edits[Index].LocationCm) {
					// Only x and y: it stays at its height (e.g. on an upper floor)
					Base = Edits[Index].bLocationXYOnly ? FVector(Location->X, Location->Y, Base.Z) : *Location;
				}
				ApplyItemEdit(*Actors[Index], Edits[Index], Base);
			}
		};
		if (ULayoutUndoRedoSystem* Undo = World.GetSubsystem<ULayoutUndoRedoSystem>()) {
			Undo->RecordChange(UndoActors, ApplyAll);
		} else {
			ApplyAll();
		}
		for (const int32 Refused : RefusedNames) {
			Errors.Add(MakeItemError(ItemIndices[Refused], FString::Printf(TEXT("The name '%s' is in use (taken by an earlier item); its other changes were applied."),
				**Edits[Refused].Name)));
		}

		TArray<TSharedPtr<FJsonValue>> Updated;
		for (const AActor* Actor : Actors) {
			Updated.Add(MakeShared<FJsonValueObject>(DescribeObject(Layout, Layout.GetObjects()[Layout.FindObject(Actor)])));
		}
		Done(MakeBatchResult(TEXT("updated"), MoveTemp(Updated), MoveTemp(Errors)));
	}

	void RunDeleteObjects(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		bool bAll = false;
		Args.TryGetBoolField(TEXT("all"), bAll);
		TArray<FString> Ids;
		const bool bHasIds = ReadStrings(Args, TEXT("ids"), Ids);
		if (bAll == bHasIds) {
			Done(FLayoutAgentToolResult::Error(TEXT("Give either 'ids' (an array of ids) or 'all': true.")));
			return;
		}

		TArray<AActor*> ToDelete;
		TArray<FString> Missing;
		if (bAll) {
			ToDelete = Layout.GetPlacedActors();
		} else {
			for (const FString& Id : Ids) {
				const FLayoutObject* Object = FindObject(Layout, Id);
				if (Object && Object->Actor) {
					ToDelete.AddUnique(Object->Actor);
				} else {
					Missing.Add(Id);
				}
			}
		}

		ReleaseEditorSelection(World);
		if (ULayoutUndoRedoSystem* Undo = World.GetSubsystem<ULayoutUndoRedoSystem>()) {
			Undo->RecordDeleting(ToDelete);
		}
		TArray<FString> Deleted;
		for (AActor* Actor : ToDelete) {
			const FString Id = GetObjectId(Layout, Actor);
			if (Layout.DeleteObject(Actor)) {
				Deleted.Add(Id);
			}
		}
		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetArrayField(TEXT("deleted"), ToJson(Deleted));
		Result->SetArrayField(TEXT("not_found"), ToJson(Missing));
		Done(FLayoutAgentToolResult::Ok(Result));
	}

	// fit_floor: how far round the placed objects the floor reaches by default and at most, in metres
	constexpr double DefaultFitMargin = 5.0;
	constexpr double MaxFitMargin = 50.0;

	void RunFitFloor(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		TOptional<double> MarginArg;
		FString Error;
		if (!ReadOptionalNumber(Args, TEXT("margin"), MarginArg, Error)) {
			Done(FLayoutAgentToolResult::Error(Error));
			return;
		}
		const double MarginCm = FMath::Clamp(MarginArg.Get(DefaultFitMargin), 0.0, MaxFitMargin) * CmPerMetre;

		AStaticMeshActor* Floor = nullptr;
		FString Id;
		if (Args.TryGetStringField(TEXT("id"), Id)) {
			// Only the level's own: the layout's footprint (GetLayoutBounds) leaves out only those, so a placed floor would be
			// fitted round itself and grow by the margin on every call
			const FLayoutObject* Object = FindObject(Layout, Id);
			Floor = Object ? Cast<AStaticMeshActor>(Object->Actor) : nullptr;
			if (!Floor || !Layout.IsLevelObject(Floor)) {
				Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("'%s' isn't one of the level's own floors (kind 'level'): resize a placed floor with update_objects."), *Id)));
				return;
			}
		} else {
			Floor = FindDefaultPlatform(Layout);
			if (!Floor) {
				Done(FLayoutAgentToolResult::Error(TEXT("The level has no floor at the ground (a level object whose top is at z 0): give the floor's id.")));
				return;
			}
		}
		const FRotator Rotation = Floor->GetActorRotation();
		if (!FMath::IsNearlyZero(Rotation.Pitch, 0.1) || !FMath::IsNearlyZero(Rotation.Roll, 0.1)) {
			Done(FLayoutAgentToolResult::Error(TEXT("That floor isn't flat (it has a pitch or roll).")));
			return;
		}
		// Every object but the level's own, this floor among them
		const FBox LayoutBounds = Layout.GetLayoutBounds();
		if (!LayoutBounds.IsValid) {
			Done(FLayoutAgentToolResult::Error(TEXT("Nothing is placed yet: build the layout first, then fit the floor to it.")));
			return;
		}

		const FVector OldSize = ULayoutEditorSystem::GetBlockSize(*Floor);
		const FVector OldBase = GetBaseLocation(*Floor);
		const FVector2D FloorMin = FVector2D(LayoutBounds.Min) - FVector2D(MarginCm);
		const FVector2D FloorMax = FVector2D(LayoutBounds.Max) + FVector2D(MarginCm);
		// Its thickness, and so its top, stay; turned square to the world, as the footprint is
		const FVector NewSize((FloorMax.X - FloorMin.X) / CmPerMetre, (FloorMax.Y - FloorMin.Y) / CmPerMetre, OldSize.Z);
		const FVector NewBase((FloorMin.X + FloorMax.X) * 0.5, (FloorMin.Y + FloorMax.Y) * 0.5, OldBase.Z);
		auto Fit = [Floor, &NewSize, &NewBase]() {
			Floor->SetActorRotation(FRotator::ZeroRotator);
			ULayoutEditorSystem::SetBlockSize(*Floor, NewSize);
			SetBaseLocation(*Floor, NewBase);
		};
		if (ULayoutUndoRedoSystem* Undo = World.GetSubsystem<ULayoutUndoRedoSystem>()) {
			const TArray<AActor*> Changed{ Floor };
			Undo->RecordChange(Changed, Fit);
		} else {
			Fit();
		}

		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetStringField(TEXT("id"), GetObjectId(Layout, Floor));
		Result->SetArrayField(TEXT("old_size"), ToJson(OldSize));
		Result->SetArrayField(TEXT("new_size"), ToJson(ULayoutEditorSystem::GetBlockSize(*Floor)));
		Result->SetArrayField(TEXT("location"), ToJson(GetBaseLocation(*Floor) / CmPerMetre));
		Done(FLayoutAgentToolResult::Ok(Result));
	}

	void RunUndoOrRedo(UWorld& World, ULayoutEditorSystem& Layout, FLayoutAgentToolDone Done, bool bUndo) {
		ULayoutUndoRedoSystem* Undo = World.GetSubsystem<ULayoutUndoRedoSystem>();
		if (!Undo) {
			Done(FLayoutAgentToolResult::Error(TEXT("This level has no undo history.")));
			return;
		}
		// Undo may delete or make again any object, including the one the gizmo is on
		ReleaseEditorSelection(World);
		// The objects there before and after: the step's own list names only those still there
		const auto CollectObjectIds = [&Layout]() {
			TSet<FString> Ids;
			for (const FLayoutObject& Object : Layout.GetObjects()) {
				Ids.Add(Object.Name);
			}
			return Ids;
		};
		const TSet<FString> IdsBefore = CollectObjectIds();
		const FLayoutUndoResult StepResult = bUndo ? Undo->Undo() : Undo->Redo();
		const TSet<FString> IdsAfter = CollectObjectIds();
		TArray<FString> Changed;
		for (const AActor* Actor : StepResult.Changed) {
			const FString Id = GetObjectId(Layout, Actor);
			if (!Id.IsEmpty() && IdsBefore.Contains(Id)) {
				Changed.Add(Id);
			}
		}
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetBoolField(TEXT("applied"), StepResult.bApplied);
		Json->SetArrayField(TEXT("changed"), ToJson(Changed));
		Json->SetArrayField(TEXT("added"), ToJson(IdsAfter.Difference(IdsBefore).Array()));
		Json->SetArrayField(TEXT("deleted"), ToJson(IdsBefore.Difference(IdsAfter).Array()));
		Done(FLayoutAgentToolResult::Ok(Json));
	}
}

namespace {
	// The lane zone and lift fields of place_objects' and update_objects' items (inside their "properties"), with the limits
	// the zones' and lifts' setters clamp to
	FString MakeZoneAndLiftProperties() {
		return FString::Printf(TEXT(R"(
		"flow":{"type":"string","enum":["two_way","one_way","alternating"]},
		"flow_mandatory":{"type":"boolean"},
		"lanes":{"type":"integer","minimum":0,"maximum":%d},
		"belt_speed":{"type":"number","minimum":0,"maximum":%g},
		"max_hold":{"type":"number","minimum":%g,"maximum":%g},
		"max_inside":{"type":"integer","minimum":0,"maximum":%d},
		"runs_down":{"type":"boolean"},
		"stops":{"type":"integer","minimum":%d,"maximum":%d},
		"stop_spacing":{"type":"number","minimum":%g,"maximum":%g},
		"speed":{"type":"number","minimum":%g,"maximum":%g},
		"rear_door_stops":{"type":"array","items":{"type":"integer","minimum":0,"maximum":%d}})"),
			ACrowdLaneZone::MaxLaneCountLimit, ACrowdLaneZone::MaxBeltSpeedLimit, ACrowdLaneZone::MinHoldLimit, ACrowdLaneZone::MaxHoldLimit,
			ACrowdLaneZone::MaxAgentsInsideLimit, ACrowdLift::MinStops, ACrowdLift::MaxStops, ACrowdLift::MinSpacingMetres, ACrowdLift::MaxSpacingMetres,
			ACrowdLift::MinSpeedMetresPerSecond, ACrowdLift::MaxSpeedMetresPerSecond, ACrowdLift::MaxStops - 1);
	}

	// What those fields do, for both tools' descriptions
	FString MakeZoneAndLiftHelp() {
		return FString::Printf(TEXT(
			"Lane zones, escalators and gantries (corridors where agents walk in lanes): size [length,width,height] m is their scale "
			"(a lane zone 10x3x0.2 by default; an escalator's run, width and rise from its foot, which it stands on: line its landings "
			"up with the floors, its width at least its min_width; a gantry's passage, 1.5x1 m), flow two_way/one_way (along +X of its "
			"yaw)/alternating (one way at a time; not for escalators, which are one-way: runs_down turns them round), flow_mandatory "
			"(off: agents with Defiance may go against it), lanes (0 = as many as fit, at most %d), belt_speed m/s (0-%g: an escalator "
			"or travelator carries agents), max_hold s (%g-%g; alternating: how long it keeps its way once others wait), max_inside "
			"(0-%d: how many at once, a gantry 1; 0 = no limit: others queue at its mouth). Lifts: size [length,width,_] m of the cabin "
			"(door on +X; Z is ignored: its height comes from its floors), stops (%d-%d floors, the first on the floor it stands on), "
			"stop_spacing m (%g-%g), speed m/s (%g-%g), rear_door_stops (floor numbers, 0 = lowest, whose door is at the back, -X). "
			"Out-of-range values are clamped, as in the editor's panel."),
			ACrowdLaneZone::MaxLaneCountLimit, ACrowdLaneZone::MaxBeltSpeedLimit, ACrowdLaneZone::MinHoldLimit, ACrowdLaneZone::MaxHoldLimit,
			ACrowdLaneZone::MaxAgentsInsideLimit, ACrowdLift::MinStops, ACrowdLift::MaxStops, ACrowdLift::MinSpacingMetres, ACrowdLift::MaxSpacingMetres,
			ACrowdLift::MinSpeedMetresPerSecond, ACrowdLift::MaxSpeedMetresPerSecond);
	}
}

void AgentTools::RegisterLayoutTools(FMcpServer& Server) {
	AddLayoutTool(Server, TEXT("get_layout"),
		TEXT("Lists every object in the open layout: id, type, kind (block/waypoint/spawner/gate/density_area/lane_zone/escalator/"
			"gantry/lift/level), location (the point it stands on, metres), yaw, size (blocks and density areas, metres: length X, width Y, "
			"height Z before rotation; lane zones, escalators, gantries and lifts: their scale, in metres), name, sets, arrival_area "
			"and arrival_tolerance (waypoints, spawners), plane_size (gates), area_type (density areas), a zone's flow, flow_fixed, "
			"flow_mandatory, lanes (effective_lanes: what it gets), belt_speed, max_hold, max_inside, accessible (and an escalator's "
			"runs_down and min_width), a lift's stops, stop_spacing, speed, capacity and rear_door_stops, and spawner settings with "
			"their steps. Also the layout's bounds."),
		TEXT(R"({"type":"object","properties":{
			"include_level_objects":{"type":"boolean","description":"Include the level's own objects (kind 'level'). Default true."}
		}})"),
		RunGetLayout);

	AddLayoutTool(Server, TEXT("list_object_types"),
		TEXT("Lists the object types place_objects can place: name, kind, and default_size in metres (blocks, and the types whose size "
			"is their scale: lane zones, escalators, gantries, lifts, density areas). Imported models "
			"appear here too. Blocks, lane zones, escalators, gantries, lifts and density areas can be given a size (a lift's "
			"third number is unused); waypoints, spawners and gates "
			"can't (gates have plane_size)."),
		TEXT(R"({"type":"object","properties":{}})"),
		RunListObjectTypes);

	AddLayoutTool(Server, TEXT("place_objects"), *FString::Printf(
		TEXT("Places objects (one undo step for all). Each needs type and location [x,y] or [x,y,z] in metres: the point it stands "
			"on (z = floor height; 0 when only x, y are given). Optional: yaw/pitch/roll in degrees (pitch for ramps: keep them steep, "
			"no roll), size [length,width,height] m for blocks (a wall's length is along its yaw), name and sets for waypoints/spawners "
			"(names are what spawner steps target; a taken name gets <Class>_<n> instead), arrival_area [length,width] m (0-50; each "
			"agent walking there picks its own spot in it, length along its yaw; default 1x1) and arrival_tolerance m (0.1-5: how close "
			"to its spot an agent has arrived; default 0.2) for waypoints/spawners, plane_size [width,height] m for gates "
			"(agents are counted crossing it along +X of its yaw), size m and area_type walkway/stairway/queuing for a Density Area (the "
			"heatmap judges the density under it by that kind's Fruin table: mark platforms and queues as queuing; escalators are "
			"stairways already; default 5x5x2 m queuing; it marks the levels its height reaches). Floors are 10x10 m by default. The navmesh agent radius is 0.4 m: "
			"gaps under about 0.9 m block agents. An item with an error isn't placed; the others are. Returns the new ids. %s"),
			*MakeZoneAndLiftHelp()),
		*FString::Printf(TEXT(R"({"type":"object","required":["objects"],"properties":{
			"objects":{"type":"array","items":{"type":"object","required":["type","location"],"properties":{
				"type":{"type":"string","description":"An object type name from list_object_types, e.g. Wall, Floor, Waypoint, Spawner, Throughput Gate, Lane Zone, Escalator (2 lanes), Gantry, Lift."},
				"location":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":3},
				"yaw":{"type":"number"},"pitch":{"type":"number"},"roll":{"type":"number"},
				"size":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3},
				"name":{"type":"string"},
				"sets":{"type":"array","items":{"type":"string"}},
				"arrival_area":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2},
				"arrival_tolerance":{"type":"number"},
				"plane_size":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2},
				"area_type":{"type":"string","enum":["walkway","stairway","queuing"]},%s
			}}}
		}})"), *MakeZoneAndLiftProperties()),
		RunPlaceObjects);

	AddLayoutTool(Server, TEXT("update_objects"), *FString::Printf(
		TEXT("Changes objects by id (one undo step for all). Any of: location (the point it stands on, m; [x,y] keeps its height), "
			"yaw/pitch/roll, size (blocks, density areas, lane zones, escalators, gantries, lifts; m), plane_size (gates, m), area_type (density areas: walkway/stairway/queuing), sets (waypoints/spawners; replaces their sets), arrival_area "
			"[length,width] m and arrival_tolerance m (waypoints/spawners; a new area is for agents that claim it afterwards, a new tolerance counts for agents already walking there too). An item with "
			"an error changes nothing; the others are applied. name (waypoints/spawners) renames it: every spawner step going to it by "
			"name follows (part of the same undo step), and agents already on their way still arrive; a name another waypoint of its "
			"kind has is an error. Spawner settings and steps: configure_spawner. %s"), *MakeZoneAndLiftHelp()),
		*FString::Printf(TEXT(R"({"type":"object","required":["objects"],"properties":{
			"objects":{"type":"array","items":{"type":"object","required":["id"],"properties":{
				"id":{"type":"string"},
				"location":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":3},
				"yaw":{"type":"number"},"pitch":{"type":"number"},"roll":{"type":"number"},
				"size":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3},
				"name":{"type":"string"},
				"sets":{"type":"array","items":{"type":"string"}},
				"arrival_area":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2},
				"arrival_tolerance":{"type":"number"},
				"plane_size":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2},
				"area_type":{"type":"string","enum":["walkway","stairway","queuing"]},%s
			}}}
		}})"), *MakeZoneAndLiftProperties()),
		RunUpdateObjects);

	AddLayoutTool(Server, TEXT("delete_objects"),
		TEXT("Deletes objects by id, or every placed object with all=true (the level's own objects stay); give one or the other. "
			"One undo step brings them back; deleted level objects (kind 'level') can't come back. Deleting a spawner removes its agents."),
		TEXT(R"({"type":"object","properties":{
			"ids":{"type":"array","items":{"type":"string"}},
			"all":{"type":"boolean"}
		}})"),
		RunDeleteObjects);

	AddLayoutTool(Server, TEXT("undo"),
		TEXT("Undoes the last layout change, the agent's or the user's (the same history as Ctrl+Z in the editor). Returns the ids "
			"it changed (changed), made again (added: re-created objects get new ids) and removed (deleted)."),
		TEXT(R"({"type":"object","properties":{}})"),
		[](UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) { RunUndoOrRedo(World, Layout, MoveTemp(Done), /*bUndo*/ true); });

	AddLayoutTool(Server, TEXT("redo"),
		TEXT("Redoes the last undone layout change (Ctrl+Y in the editor). Returns changed, added and deleted ids, as undo."),
		TEXT(R"({"type":"object","properties":{}})"),
		[](UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) { RunUndoOrRedo(World, Layout, MoveTemp(Done), /*bUndo*/ false); });

	AddLayoutTool(Server, TEXT("fit_floor"), *FString::Printf(
		TEXT("Fits the level's default platform (a new station's 300 x 300 m floor, kind 'level') to the layout: its length and width "
			"become the placed objects' footprint plus margin m on every side (default %g, at most %g), centred on them; its thickness "
			"and top stay. Call it once a new station's layout is finished (before run_simulation and save_layout), and again if you "
			"later build outside it. One undo step. id picks another of the level's own flat floors (kind 'level'; resize a placed "
			"floor with update_objects). Returns its id, old_size, new_size and location."), DefaultFitMargin, MaxFitMargin),
		*FString::Printf(TEXT(R"({"type":"object","properties":{
			"margin":{"type":"number","minimum":0,"maximum":%g,"description":"Metres of floor kept round the placed objects. Default %g."},
			"id":{"type":"string","description":"Another of the level's own flat floors (kind 'level') to fit instead of its default platform."}
		}})"), MaxFitMargin, DefaultFitMargin),
		RunFitFloor);
}
