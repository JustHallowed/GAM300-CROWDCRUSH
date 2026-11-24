// get_layout, list_object_types, place_objects, update_objects, delete_objects, undo, redo
#include "AgentTools.h"

#include "BaseWaypoint.h"
#include "DensityArea.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "LayoutEditorSystem.h"
#include "LayoutObjectState.h"
#include "LayoutUndoRedoSystem.h"
#include "SpawnerWaypoint.h"
#include "ThroughputTrigger.h"
#include "WaypointHandlerSubsystem.h"

using namespace AgentTools;

namespace {
	// Smallest gate plane, in metres
	constexpr double MinPlaneSize = 0.1;

	// Smallest Density Area side, in metres
	constexpr double MinDensityAreaSize = 0.1;

	/** What an object can be given, which decides the fields an item may have */
	struct FObjectKind {
		bool bBlock = false;	// size
		bool bGate = false;	// plane_size
		bool bWaypoint = false;	// name, sets, arrival_area, arrival_tolerance (waypoints and spawners)
		bool bDensityArea = false;	// size, area_type
	};

	FObjectKind GetTypeKind(const ULayoutEditorSystem& Layout, int32 TypeIndex) {
		return { Layout.IsMeshType(TypeIndex), Layout.IsGateType(TypeIndex), Layout.IsWaypointType(TypeIndex) || Layout.IsSpawnerType(TypeIndex),
			TypeIndex == Layout.GetDensityAreaType() };
	}

	FObjectKind GetActorKind(const AActor& Actor) {
		return { Actor.IsA<AStaticMeshActor>(), Actor.IsA<AThroughputTrigger>(), Actor.IsA<ABaseWaypoint>(), Actor.IsA<ADensityArea>() };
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
	};

	bool ReadOptionalNumber(const FJsonObject& Item, const TCHAR* Field, TOptional<double>& Out, FString& OutError) {
		if (!Item.HasField(Field)) {
			return true;
		}
		double Value = 0.0;
		if (!Item.TryGetNumberField(Field, Value)) {
			OutError = FString::Printf(TEXT("'%s' must be a number."), Field);
			return false;
		}
		Out = Value;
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
			if (!Kind.bBlock && !Kind.bDensityArea) {
				OutError = TEXT("'size' only applies to blocks (walls, floors, boxes...) and Density Areas.");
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
		if (!ReadOptionalNumber(Item, TEXT("arrival_tolerance"), OutEdit.ArrivalToleranceM, OutError)) {
			return false;
		}
		if (OutEdit.ArrivalToleranceM && !Kind.bWaypoint) {
			OutError = TEXT("'arrival_tolerance' only applies to waypoints and spawners.");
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
				DensityArea->SetActorScale3D(Edit.SizeM->ComponentMax(FVector(MinDensityAreaSize)));	// Its scale is its size in metres
			}
			if (Edit.AreaType) {
				DensityArea->SetAreaType(*Edit.AreaType);
			}
		}
		if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(&Actor); Gate && Edit.PlaneSizeCm) {
			Gate->SetPlaneSize(*Edit.PlaneSizeCm);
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
			if (!ReadItemEdit(Item, GetTypeKind(Layout, TypeIndex), /*CurrentName*/ nullptr, Edit, ItemError) || !Edit.LocationCm) {
				Errors.Add(MakeItemError(Index, ItemError.IsEmpty() ? TEXT("'location' is required.") : ItemError));
				continue;
			}

			const FTransform Transform(FRotator::ZeroRotator, *Edit.LocationCm, Layout.GetObjectTypes()[TypeIndex].Scale);
			AActor* Actor = Layout.SpawnObjectAt(TypeIndex, Transform, [&Edit](AActor& NewActor) {
				// Registered under this name in BeginPlay
				if (ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(&NewActor); Waypoint && Edit.Name) {
					Waypoint->WaypointName = *Edit.Name;
				}
			});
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
		TArray<TArray<ASpawnerWaypoint*>> RetargetedSpawners;	// Per edit: the spawners whose steps go to it by its old name (a rename)
		TArray<AActor*> UndoActors;	// Actors and those spawners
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
				Spawners = FLayoutObjectState::FindSpawnersTargeting(Layout, Waypoint->GetRegisteredClass(), Waypoint->GetWaypointName());
			}
			Actors.Add(Object->Actor);
			UndoActors.AddUnique(Object->Actor);
			for (ASpawnerWaypoint* Spawner : Spawners) {
				UndoActors.AddUnique(Spawner);
			}
			Edits.Add(MoveTemp(Edit));
			ItemIndices.Add(Index);
			RetargetedSpawners.Add(MoveTemp(Spawners));
		}

		TArray<int32> RefusedNames;	// Edits whose name an earlier item of the batch took
		auto ApplyAll = [&Actors, &Edits, &RetargetedSpawners, &RefusedNames]() {
			for (int32 Index = 0; Index < Actors.Num(); ++Index) {
				// A rename takes the spawner steps going to the waypoint by name with it
				ABaseWaypoint* Waypoint = Cast<ABaseWaypoint>(Actors[Index]);
				if (Waypoint && Edits[Index].Name) {
					const FString OldName = Waypoint->GetWaypointName();
					if (Waypoint->SetWaypointName(*Edits[Index].Name)) {
						FLayoutObjectState::RetargetSteps(RetargetedSpawners[Index], Waypoint->GetRegisteredClass(), OldName, *Edits[Index].Name);
					} else {
						RefusedNames.Add(Index);
					}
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

	void RunUndoOrRedo(UWorld& World, ULayoutEditorSystem& Layout, FLayoutAgentToolDone Done, bool bUndo) {
		ULayoutUndoRedoSystem* Undo = World.GetSubsystem<ULayoutUndoRedoSystem>();
		if (!Undo) {
			Done(FLayoutAgentToolResult::Error(TEXT("This level has no undo history.")));
			return;
		}
		// Undo may delete or make again any object, including the one the gizmo is on
		ReleaseEditorSelection(World);
		const FLayoutUndoResult Result = bUndo ? Undo->Undo() : Undo->Redo();
		TArray<FString> Changed;
		for (const AActor* Actor : Result.Changed) {
			Changed.Add(GetObjectId(Layout, Actor));
		}
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetBoolField(TEXT("applied"), Result.bApplied);
		Json->SetArrayField(TEXT("changed"), ToJson(Changed));
		Done(FLayoutAgentToolResult::Ok(Json));
	}
}

void AgentTools::RegisterLayoutTools(FMcpServer& Server) {
	AddLayoutTool(Server, TEXT("get_layout"),
		TEXT("Lists every object in the open layout: id, type, kind (block/waypoint/spawner/gate/density_area/level), location (the point it "
			"stands on, metres), yaw, size (blocks and density areas, metres: length X, width Y, height Z before rotation), name, sets, arrival_area "
			"and arrival_tolerance (waypoints, spawners), plane_size (gates), area_type (density areas), and spawner settings with their steps. "
			"Also the layout's bounds."),
		TEXT(R"({"type":"object","properties":{
			"include_level_objects":{"type":"boolean","description":"Include the level's own objects (kind 'level'). Default true."}
		}})"),
		RunGetLayout);

	AddLayoutTool(Server, TEXT("list_object_types"),
		TEXT("Lists the object types place_objects can place: name, kind, and default size in metres (blocks). Imported models "
			"appear here too. Blocks can be given any size; waypoints, spawners and gates can't (gates have plane_size)."),
		TEXT(R"({"type":"object","properties":{}})"),
		RunListObjectTypes);

	AddLayoutTool(Server, TEXT("place_objects"),
		TEXT("Places objects (one undo step for all). Each needs type and location [x,y] or [x,y,z] in metres: the point it stands "
			"on (z = floor height; 0 when only x, y are given). Optional: yaw/pitch/roll in degrees (pitch for ramps: keep them steep, "
			"no roll), size [length,width,height] m for blocks (a wall's length is along its yaw), name and sets for waypoints/spawners "
			"(names are what spawner steps target; a taken name gets <Class>_<n> instead), arrival_area [length,width] m (0-50; each "
			"agent walking there picks its own spot in it, length along its yaw; default 1x1) and arrival_tolerance m (0.1-5: how close "
			"to its spot an agent has arrived; default 0.2) for waypoints/spawners, plane_size [width,height] m for gates "
			"(agents are counted crossing it along +X of its yaw), size m and area_type walkway/stairway/queuing for a Density Area (the "
			"heatmap judges the density under it by that kind's Fruin table: mark platforms and queues as queuing; escalators are "
			"stairways already; default 5x5x2 m queuing; it marks the levels its height reaches). Floors are 10x10 m by default. The navmesh agent radius is 0.4 m: "
			"gaps under about 0.9 m block agents. An item with an error isn't placed; the others are. Returns the new ids."),
		TEXT(R"({"type":"object","required":["objects"],"properties":{
			"objects":{"type":"array","items":{"type":"object","required":["type","location"],"properties":{
				"type":{"type":"string","description":"An object type name from list_object_types, e.g. Wall, Floor, Waypoint, Spawner, Throughput Gate."},
				"location":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":3},
				"yaw":{"type":"number"},"pitch":{"type":"number"},"roll":{"type":"number"},
				"size":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3},
				"name":{"type":"string"},
				"sets":{"type":"array","items":{"type":"string"}},
				"arrival_area":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2},
				"arrival_tolerance":{"type":"number"},
				"plane_size":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2},
				"area_type":{"type":"string","enum":["walkway","stairway","queuing"]}
			}}}
		}})"),
		RunPlaceObjects);

	AddLayoutTool(Server, TEXT("update_objects"),
		TEXT("Changes objects by id (one undo step for all). Any of: location (the point it stands on, m; [x,y] keeps its height), "
			"yaw/pitch/roll, size (blocks, density areas, m), plane_size (gates, m), area_type (density areas: walkway/stairway/queuing), sets (waypoints/spawners; replaces their sets), arrival_area "
			"[length,width] m and arrival_tolerance m (waypoints/spawners; a new area is for agents that claim it afterwards, a new tolerance counts for agents already walking there too). An item with "
			"an error changes nothing; the others are applied. name (waypoints/spawners) renames it: every spawner step going to it by "
			"name follows (part of the same undo step), and agents already on their way still arrive; a name another waypoint of its "
			"kind has is an error. Spawner settings and steps: configure_spawner."),
		TEXT(R"({"type":"object","required":["objects"],"properties":{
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
				"area_type":{"type":"string","enum":["walkway","stairway","queuing"]}
			}}}
		}})"),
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
			"it changed or brought back (re-created objects get new ids)."),
		TEXT(R"({"type":"object","properties":{}})"),
		[](UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) { RunUndoOrRedo(World, Layout, MoveTemp(Done), /*bUndo*/ true); });

	AddLayoutTool(Server, TEXT("redo"),
		TEXT("Redoes the last undone layout change (Ctrl+Y in the editor)."),
		TEXT(R"({"type":"object","properties":{}})"),
		[](UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) { RunUndoOrRedo(World, Layout, MoveTemp(Done), /*bUndo*/ false); });
}
