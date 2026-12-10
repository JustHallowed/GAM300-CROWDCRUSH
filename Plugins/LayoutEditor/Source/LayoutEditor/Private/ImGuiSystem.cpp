#include "ImGuiSystem.h"
#include "ImGuiTheme.h"
#include "Algo/Count.h"
#include "Algo/Sort.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/ActorComponent.h"
#include "Components/BoxComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "ControllerEndFragment.h"
#include "ControllerFloorFragment.h"
#include "CrowdAudioSubsystem.h"
#include "CrowdEscalator.h"
#include "CrowdLiftActor.h"
#include "CrowdLaneZone.h"
#include "CrowdZoneFlow.h"
#include "CrowdPersonalityLibrary.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdReplaySubsystem.h"
#include "CrowdReportStyle.h"
#include "CrowdReportSubsystem.h"
#include "CrowdSettingsSubsystem.h"
#include "CrowdSimulationSubsystem.h"
#include "DensityArea.h"
#include "DensityHeatmap.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/ViewportSplitScreen.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FolderUtils.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameInstance.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LayoutClipboard.h"
#include "LayoutEditorSystem.h"
#include "LayoutSaveLoad.h"
#include "LayoutSimulation.h"
#include "LayoutUndoRedoSystem.h"
#include "LayoutWaypointNames.h"
#include "MainMenuGameMode.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeExit.h"
#include "ModelImportSubsystem.h"
#include "NavRefinementSubsystem.h"
#include "NavigationSystem.h"
#include "ProjectSystem.h"
#include "ShortcutKeyFilter.h"
#include "SpawnerWaypoint.h"
#include "StationBrowserSubsystem.h"
#include "ThirdParty/IconsFontAwesome6.h"
#include "ThroughputTrigger.h"
#include "UObject/ConstructorHelpers.h"
#include "WaypointHandlerSubsystem.h"

#include "Avoidance/MassAvoidanceTrait.h"

#include <imgui.h>
#include <imgui_internal.h> // DockBuilder, to set up the default panel layout

DEFINE_LOG_CATEGORY_STATIC(LogImGuiSystem, Log, All);

namespace {
	constexpr double TraceDistance = 1000000.0; // 10 km

	// Panel (window) names. Also the keys ImGui.ini saves their docked places under, so renaming one resets its place.
	const char* const PlaceEditWindowName = "Place / Edit";
	const char* const ObjectsWindowName = "Objects";
	// Shown as Crowd Settings; the ID after ### is its old name, so its docked place is kept
	const char* const CrowdSettingsWindowName = "Crowd Settings###Crowd & Ambient Settings";
	const char* const SaveLoadWindowName = "Save / Load###LayoutsDialog";
	const char* const PerformanceWindowName = "Performance";
	const char* const SimulationWindowName = "Simulation";
	const char* const FilePopupName = "FileMenu";
	const char* const EditPopupName = "EditMenu";
	const char* const CreatePopupName = "CreateMenu";
	const char* const ViewPopupName = "ViewMenu";
	const char* const HelpPopupName = "HelpMenu";	// Its items and the Controls window: ImGuiHelp.cpp
	const char* const SnapPopupName = "SnapMenu";
	const char* const NewProjectPopupName = "New Project";
	// The popup Confirm opens; its title is shown before the ###
	const char* const ConfirmPopupId = "###ConfirmPopup";

	// Renamed when the default layout changes, so layouts saved in ImGui.ini before are replaced by the new default
	// (v2 was an unfinished mock-up layout, still in some ImGui.ini files; v4 made the Simulation bar taller for the replay timeline)
	const char* const DockspaceName = "CrowdCrushDockSpace_v4";

	constexpr float TopBarHeight = 64.f;
	constexpr float ScreenMargin = 10.f;	// Gap between the panels and the edges of the game window
	constexpr float TopBarInset = ScreenMargin + 6.f;	// Left and right edge of the top bar's contents
	constexpr float TopBarButtonGap = 12.f;	// Between the top bar's buttons
	constexpr float LogoGap = 24.f;	// After the logo, and before the save / load message
	constexpr int32 RecentProjectsInMenu = 5;	// Fetched for File > Open Recent (the open one isn't listed)
	constexpr float LogoSize = 46.f;
	constexpr float BlockTileSize = 58.f;
	constexpr double TopBarMessageSeconds = 4.0;

	// How long "Recording cut at ..." stays in the Simulation bar
	constexpr double RecordingCutMessageSeconds = 10.0;

	// The timeline head this close to the recording's end has nothing after it that Run from Here could drop (half a
	// sample at the replay's 10 Hz)
	constexpr double HeadAtEndSeconds = 0.05;
	const char* const BackToMenuLabel = "Back to Menu";
	const char* const BackToMapLabel = "Back to Map";
	const char* const ExitLabel = "Exit";

	const char* const AxisLabels[3] = { "X", "Y", "Z" };
	const char* const SizeLabels[3] = { "Width (m)", "Length (m)", "Height (m)" };

	/**
	 * An area's length and width side by side, X and Y like Position, each dragged from 0 to Max (m): a spawner's spawn area,
	 * a point's arrival area. Returns which one changed (0 or 1), or INDEX_NONE.
	 */
	int32 DragAreaSize(const char* TableId, float (&Sizes)[2], float Max) {
		int32 Changed = INDEX_NONE;
		if (ImGui::BeginTable(TableId, 2, ImGuiTableFlags_SizingStretchSame)) {
			for (int32 Index = 0; Index < 2; ++Index) {
				ImGui::TableNextColumn();
				ImGui::PushID(Index);
				ImGui::AlignTextToFramePadding();
				ImGui::TextUnformatted(AxisLabels[Index]);
				ImGui::SameLine();
				ImGui::SetNextItemWidth(-FLT_MIN);
				if (ImGui::DragFloat("##Size", &Sizes[Index], 0.05f, 0.f, Max, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
					Changed = Index;
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		return Changed;
	}

	/**
	 * Icon of an object type, on its Place / Edit tile and in the Create menu. Blocks go by the names ULayoutEditorSystem's
	 * constructor gives them (a renamed type gets the plain cube), gates and crowd points by their class.
	 */
	const char* GetTypeIcon(const ULayoutEditorSystem& Layout, int32 TypeIndex, bool bImported) {
		const FString& TypeName = Layout.GetObjectTypes()[TypeIndex].Name;
		if (bImported) return ICON_FA_SHAPES;
		if (Layout.IsGateType(TypeIndex)) return ICON_FA_DOOR_OPEN;
		if (Layout.IsWaypointType(TypeIndex) || Layout.IsSpawnerType(TypeIndex)) return ICON_FA_LOCATION_DOT;
		if (TypeName == TEXT("Wall")) return ICON_FA_BORDER_ALL;
		if (TypeName == TEXT("Pillar")) return ICON_FA_GRIP_LINES_VERTICAL;
		if (TypeName == TEXT("Barrier")) return ICON_FA_ROAD_BARRIER;
		if (TypeName == TEXT("Floor")) return ICON_FA_LAYER_GROUP;
		return ICON_FA_CUBE;	// Box, and any type not listed here
	}

	/** "Start Point" for spawners, "End Point" for waypoints, null for other types. */
	const TCHAR* GetPointKindLabel(const ULayoutEditorSystem& Layout, int32 TypeIndex) {
		return Layout.IsSpawnerType(TypeIndex) ? TEXT("Start Point") : Layout.IsWaypointType(TypeIndex) ? TEXT("End Point") : nullptr;
	}

	/** A name as an ImGui label: "##" would end the visible text there (and change the ID), so every "##" is split. */
	FString EscapeLabel(const FString& Name) {
		FString Label = Name;
		while (Label.Contains(TEXT("##"))) {
			Label.ReplaceInline(TEXT("##"), TEXT("# #"));
		}
		return Label;
	}

	/** A button in the top bar after the previous one. Gap is the space before it. */
	bool TopBarButton(const char* Label, float ButtonY, float Gap = TopBarButtonGap) {
		ImGui::SameLine(0.f, Gap);
		ImGui::SetCursorPosY(ButtonY);
		return ImGuiTheme::TextButton(Label);
	}

	/** True if File, Edit, Create, View, Help or Snap is open. Call inside the top bar, where they are opened. */
	bool IsTopBarMenuOpen() {
		return ImGui::IsPopupOpen(FilePopupName) || ImGui::IsPopupOpen(EditPopupName) || ImGui::IsPopupOpen(CreatePopupName) || ImGui::IsPopupOpen(ViewPopupName)
			|| ImGui::IsPopupOpen(HelpPopupName) || ImGui::IsPopupOpen(SnapPopupName);
	}

	/**
	 * A top-bar button that opens a dropdown under it, like a menu bar's menu. Returns true while the dropdown is open:
	 * draw its items, then call ImGui::EndPopup.
	 * - A click opens it; a click on the button of the open menu closes it.
	 * - While another top-bar menu is open, hovering this one switches to it, and the first click after that keeps it open.
	 */
	bool BeginTopBarMenu(const char* Label, const char* PopupId, float ButtonY, float Gap = TopBarButtonGap) {
		const bool bWasOpen = ImGui::IsPopupOpen(PopupId);
		const bool bPressed = TopBarButton(Label, ButtonY, Gap);
		const bool bHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup);
		const bool bOtherMenuOpen = IsTopBarMenuOpen() && !bWasOpen;

		// ImGui closes an open popup on any click outside it at the end of the frame (and the button can't be pressed
		// meanwhile), so a click that should open or keep a menu opens it again next frame (Reopen, in the bar window's storage)
		ImGui::PushID(PopupId);
		const ImGuiID ReopenKey = ImGui::GetID("Reopen");
		const ImGuiID OpenedByHoverKey = ImGui::GetID("OpenedByHover");
		ImGui::PopID();
		ImGuiStorage* Storage = ImGui::GetStateStorage();
		const bool bReopen = Storage->GetBool(ReopenKey);
		const bool bMouseDownOnButton = bHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
		const bool bOpenedByHover = bWasOpen && Storage->GetBool(OpenedByHoverKey);
		Storage->SetBool(ReopenKey, bMouseDownOnButton && (bOtherMenuOpen || bOpenedByHover));

		const bool bSwitchTo = bOtherMenuOpen && bHovered;
		if (bSwitchTo || bMouseDownOnButton) {
			Storage->SetBool(OpenedByHoverKey, bSwitchTo && !bMouseDownOnButton);
		}
		if (bPressed || bReopen || bSwitchTo) {
			ImGui::OpenPopup(PopupId);
		}
		ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y), ImGuiCond_Appearing);
		return ImGui::BeginPopup(PopupId);
	}

	/** Turns Custom Depth on or off for every primitive of Actor, which adds or removes it from the selection outline */
	void SetOutlined(AActor* Actor, bool bOutlined) {
		if (!IsValid(Actor)) {
			return;
		}
		Actor->ForEachComponent<UPrimitiveComponent>(false, [bOutlined](UPrimitiveComponent* Primitive) {
			Primitive->SetRenderCustomDepth(bOutlined);
		});
	}

	// The transform gizmo is driven by the camera pawn (BP_CCPawn): its TargetActor variable is the object being edited,
	// and the gizmo (BP_TransformGizmo, spawned by the pawn) reports every drag to the pawn's OnGizmoMoved event, which
	// moves TargetActor. Both are Blueprints, so they are driven through reflection using these names.
	// The gizmo's World / Local and Move / Rotate / Scale settings are Blueprint enums, found by their names (World, Local, Scale)
	const FName PawnTargetVariable(TEXT("TargetActor"));
	const FName PawnGizmoVariable(TEXT("Gizmo"));
	const FName PawnGizmoMovedEvent(TEXT("OnGizmoMoved"));
	const FName PawnDeselectFunction(TEXT("Deselect"));
	const FName GizmoActivateFunction(TEXT("ActivateGizmo"));
	const FName GizmoAlignSpaceVariable(TEXT("AlignSpace"));
	const FName GizmoTransformModeVariable(TEXT("ActiveTransformMode"));
	const FName GizmoSetAlignSpaceFunction(TEXT("SetAlignSpace"));
	const FName GizmoMoveSnapVariable(TEXT("bEnableLocationSnap"));
	const FName GizmoMoveStepVariable(TEXT("LocationGridSize"));
	const FName GizmoRotateSnapVariable(TEXT("bEnableRotationSnap"));
	const FName GizmoRotateStepVariable(TEXT("RotationGridSize"));
	const TCHAR* const GizmoWorldSpace = TEXT("World");
	const TCHAR* const GizmoLocalSpace = TEXT("Local");
	const TCHAR* const GizmoScaleMode = TEXT("Scale");

	APawn* GetEditorPawn(const UWorld* World) {
		const APlayerController* PlayerController = World ? World->GetFirstPlayerController() : nullptr;
		return PlayerController ? PlayerController->GetPawn() : nullptr;
	}

	/** The gizmo the pawn spawned (BP_CCPawn's Gizmo variable), or null. */
	UObject* GetGizmo(const APawn* Pawn) {
		const FObjectProperty* GizmoProperty = Pawn ? FindFProperty<FObjectProperty>(Pawn->GetClass(), PawnGizmoVariable) : nullptr;
		return GizmoProperty ? GizmoProperty->GetObjectPropertyValue_InContainer(Pawn) : nullptr;
	}

	/** Puts the gizmo on Target the same way BP_CCPawn does when an object is clicked in the world. */
	void ActivateGizmo(APawn* Pawn, AActor* Target) {
		if (!Pawn || !Target) {
			return;
		}

		FObjectProperty* TargetProperty = FindFProperty<FObjectProperty>(Pawn->GetClass(), PawnTargetVariable);
		UObject* Gizmo = GetGizmo(Pawn);
		UFunction* Function = Gizmo ? Gizmo->FindFunction(GizmoActivateFunction) : nullptr;
		if (!TargetProperty || !Function || !Pawn->FindFunction(PawnGizmoMovedEvent) || !Target->IsA(TargetProperty->PropertyClass)) {
			UE_LOG(LogImGuiSystem, Warning, TEXT("%s or its gizmo changed, the gizmo can't be put on objects selected in the list"), *Pawn->GetClass()->GetName());
			return;
		}

		// ActivateGizmo(Initial Transform, Transform Event): each parameter is filled in by its type
		uint8* Params = static_cast<uint8*>(FMemory_Alloca(Function->ParmsSize));
		FMemory::Memzero(Params, Function->ParmsSize);
		int32 FilledCount = 0;
		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It) {
			It->InitializeValue_InContainer(Params);
			if (const FStructProperty* StructParam = CastField<FStructProperty>(*It); StructParam && StructParam->Struct == TBaseStructure<FTransform>::Get()) {
				*StructParam->ContainerPtrToValuePtr<FTransform>(Params) = Target->GetActorTransform();
				++FilledCount;
			} else if (const FDelegateProperty* DelegateParam = CastField<FDelegateProperty>(*It)) {
				DelegateParam->GetPropertyValuePtr_InContainer(Params)->BindUFunction(Pawn, PawnGizmoMovedEvent);
				++FilledCount;
			}
		}

		if (FilledCount == Function->NumParms) {
			TargetProperty->SetObjectPropertyValue_InContainer(Pawn, Target);
			Gizmo->ProcessEvent(Function, Params);
		} else {
			UE_LOG(LogImGuiSystem, Warning, TEXT("%s::ActivateGizmo no longer takes (Transform, Event), gizmo not moved"), *Gizmo->GetClass()->GetName());
		}

		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It) {
			It->DestroyValue_InContainer(Params);
		}
	}

	/** Calls BP_CCPawn::Deselect(), which hides the gizmo and clears TargetActor. */
	void DeactivateGizmo(APawn* Pawn) {
		UFunction* Function = Pawn ? Pawn->FindFunction(PawnDeselectFunction) : nullptr;
		if (!Function) {
			return;
		}

		if (Function->NumParms != 0) {
			UE_LOG(LogImGuiSystem, Warning, TEXT("%s::Deselect now takes parameters, gizmo not hidden"), *Pawn->GetClass()->GetName());
			return;
		}

		Pawn->ProcessEvent(Function, nullptr);
	}

	/**
	 * True if the mouse is over one of the gizmo's handles. The gizmo picks its handles with its own pointer component,
	 * not the Visibility channel, so the ray is tested against each visible handle directly.
	 */
	bool IsMouseOverGizmo(const APawn* Pawn) {
		const AActor* Gizmo = Cast<AActor>(GetGizmo(Pawn));
		const APlayerController* PlayerController = Cast<APlayerController>(Pawn ? Pawn->GetController() : nullptr);
		FVector RayOrigin;
		FVector RayDirection;
		if (!Gizmo || Gizmo->IsHidden() || !PlayerController || !PlayerController->DeprojectMousePositionToWorld(RayOrigin, RayDirection)) {
			return false;
		}

		const FVector RayEnd = RayOrigin + RayDirection * TraceDistance;
		const FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ImGuiGizmoUnderMouse), true);
		bool bOverHandle = false;
		Gizmo->ForEachComponent<UPrimitiveComponent>(false, [&](UPrimitiveComponent* Handle) {
			FHitResult Hit;
			if (!bOverHandle && Handle->IsVisible() && Handle->IsQueryCollisionEnabled()) {
				bOverHandle = Handle->LineTraceComponent(Hit, RayOrigin, RayEnd, QueryParams);
			}
		});
		return bOverHandle;
	}

	/** Reads the actor the gizmo is on (BP_CCPawn's TargetActor). Returns false if that variable can't be read. */
	bool GetGizmoTarget(const APawn* Pawn, const AActor*& OutTarget) {
		const FObjectProperty* TargetProperty = Pawn ? FindFProperty<FObjectProperty>(Pawn->GetClass(), PawnTargetVariable) : nullptr;
		if (!TargetProperty) {
			return false;
		}

		OutTarget = Cast<AActor>(TargetProperty->GetObjectPropertyValue_InContainer(Pawn));
		return true;
	}

	/** The current value of a Blueprint enum variable as text, e.g. "Local" for the gizmo's AlignSpace. Empty if it can't be read. */
	FString GetEnumValueName(const UObject& Object, FName Variable) {
		const FByteProperty* Property = FindFProperty<FByteProperty>(Object.GetClass(), Variable);
		if (!Property || !Property->Enum) {
			return FString();
		}
		const uint8 Value = Property->GetPropertyValue_InContainer(&Object);
		return Property->Enum->GetAuthoredNameStringByValue(Value);
	}

	/** The value of Enum's entry called Name (as GetEnumValueName gives it), or INDEX_NONE if there is none. */
	int64 FindEnumValueByName(const UEnum& Enum, const TCHAR* Name) {
		// The last entry is the hidden _MAX
		for (int32 Index = 0; Index < Enum.NumEnums() - 1; ++Index) {
			if (Enum.GetAuthoredNameStringByIndex(Index) == Name) {
				return Enum.GetValueByIndex(Index);
			}
		}
		return INDEX_NONE;
	}

	/** Calls the gizmo's SetAlignSpace with the entry called SpaceName (GizmoWorldSpace or GizmoLocalSpace). False if it can't. */
	bool SetGizmoAlignSpace(UObject& Gizmo, const TCHAR* SpaceName) {
		UFunction* Function = Gizmo.FindFunction(GizmoSetAlignSpaceFunction);
		if (!Function || Function->NumParms != 1) {
			return false;
		}
		FByteProperty* Param = nullptr;
		for (TFieldIterator<FByteProperty> It(Function); It; ++It) {
			if (It->HasAnyPropertyFlags(CPF_Parm)) {
				Param = *It;
				break;
			}
		}
		const UEnum* Enum = Param ? Param->Enum.Get() : nullptr;
		if (!Enum) {
			return false;
		}
		const int64 Value = FindEnumValueByName(*Enum, SpaceName);
		if (Value == INDEX_NONE) {
			return false;
		}

		uint8* Params = static_cast<uint8*>(FMemory_Alloca(Function->ParmsSize));
		FMemory::Memzero(Params, Function->ParmsSize);
		Param->SetPropertyValue_InContainer(Params, static_cast<uint8>(Value));
		Gizmo.ProcessEvent(Function, Params);
		return true;
	}

	/** Sets a pair of the gizmo's snap variables: snapping on or off, and its step. False if they don't exist (any more). */
	bool SetGizmoSnap(UObject& Gizmo, FName SnapVariable, bool bSnap, FName StepVariable, double Step) {
		const FBoolProperty* SnapProperty = FindFProperty<FBoolProperty>(Gizmo.GetClass(), SnapVariable);
		const FNumericProperty* StepProperty = FindFProperty<FNumericProperty>(Gizmo.GetClass(), StepVariable);
		if (!SnapProperty || !StepProperty || !StepProperty->IsFloatingPoint()) {
			return false;
		}
		SnapProperty->SetPropertyValue_InContainer(&Gizmo, bSnap);
		StepProperty->SetFloatingPointPropertyValue(StepProperty->ContainerPtrToValuePtr<void>(&Gizmo), Step);
		return true;
	}

	/** Tooltip of a personality in the spawner's list: what it changes about the agents */
	void SetPersonalityTooltip(const UCrowdPersonalityProfile* Profile) {
		if (!Profile) {
			ImGui::SetItemTooltip("Neutral traits (0.5 each), the agent config's walking speed and the Personal space setting (Crowd & Ambient Settings).");
			return;
		}
		ImGui::SetItemTooltip("Walks %.2f-%.2f m/s, personal space %.2f-%.2f m.\nCuriosity %.1f-%.1f (stops and looks around), patience %.1f-%.1f (how long it lingers).",
			Profile->WalkSpeed.Min, Profile->WalkSpeed.Max, Profile->PersonalSpace.Min, Profile->PersonalSpace.Max,
			Profile->Curiosity.Min, Profile->Curiosity.Max, Profile->Patience.Min, Profile->Patience.Max);
	}

	/** What the buttons of a spawner step's row asked for. Applied after the list is drawn, so it isn't changed while drawing it. */
	enum class ESpawnerStepAction { None, MoveUp, Remove };

	/** A set of points in the layout (ABaseWaypoint::WaypointSets): a SET step sends each agent to a random one of its Count points. Sets are per class, like names. */
	struct FStepTargetSet {
		UClass* Class = nullptr;
		FString Name;
		int32 Count = 0;
	};

	/** Every set the layout's points are in, sorted by name */
	TArray<FStepTargetSet> FindStepTargetSets(const ULayoutEditorSystem& Layout) {
		TArray<FStepTargetSet> Sets;
		for (const FLayoutObject& Object : Layout.GetObjects()) {
			const ABaseWaypoint* Point = Cast<ABaseWaypoint>(Object.Actor);
			if (!IsValid(Point)) {
				continue;
			}
			UClass* Class = Point->GetRegisteredClass();
			for (const FString& SetName : Point->WaypointSets) {
				FStepTargetSet* Set = Sets.FindByPredicate([Class, &SetName](const FStepTargetSet& Each) { return Each.Class == Class && Each.Name == SetName; });
				if (!Set) {
					Set = &Sets.Add_GetRef({ Class, SetName, 0 });
				}
				++Set->Count;
			}
		}
		Algo::SortBy(Sets, &FStepTargetSet::Name);
		return Sets;
	}

	/** How a set shows in a step's target list: its name and how many points are in it, e.g. "Gantry (4)" */
	FString GetStepSetLabel(const FStepTargetSet& Set) {
		const bool bStartPoints = Set.Class && Set.Class->IsChildOf(ASpawnerWaypoint::StaticClass());
		return FString::Printf(TEXT("%s [%d%s points]"), *Set.Name, Set.Count, bStartPoints ? TEXT(" start") : TEXT(""));
	}

	/** Whether agents find somewhere to walk at this step now: the named point, or any point of the set. Asks the subsystem,
	 *  where Claim Waypoint looks, without picking a random point every frame */
	bool StepFindsTarget(const FControllerEntry& Step, const UWaypointHandlerSubsystem& Waypoints) {
		if (Step.Mode == EControllerNameMode::NAME) {
			return Waypoints.GetWaypointByName(Step.ActorClass, Step.Name) != nullptr;
		}
		const TArray<AActor*>* Members = Waypoints.GetWaypointsOfSet(Step.ActorClass, Step.Name);
		return Members && !Members->IsEmpty();
	}

	/**
	 * One row of the selected spawner's step list: number, kind (Walk to / Despawn), target, up and remove buttons, and a
	 * warning under it if a walk has no target. Targets are the waypoints and spawners a walk can be sent to, Sets the sets
	 * of points it can be sent to a random member of.
	 */
	ESpawnerStepAction DrawSpawnerStep(int32 StepIndex, FControllerEntry& Step, TConstArrayView<const ABaseWaypoint*> Targets,
		TConstArrayView<FStepTargetSet> Sets, const UWaypointHandlerSubsystem* Waypoints) {
		ESpawnerStepAction Action = ESpawnerStepAction::None;
		const bool bWalk = Step.IsStep<FControllerFloorFragment>();
		const bool bDespawn = Step.IsStep<FControllerEndFragment>();
		const ImGuiStyle& Style = ImGui::GetStyle();

		ImGui::PushID(StepIndex);
		ImGui::AlignTextToFramePadding();
		ImGui::Text("%d.", StepIndex + 1);
		ImGui::SameLine();

		// Loop and Queue steps don't work yet, so only Walk to and Despawn are offered; others show their struct's name
		const UScriptStruct* StepStruct = Step.Fragment.GetScriptStruct();
		const FString OtherKind = StepStruct ? StepStruct->GetName() : FString(TEXT("(none)"));
		ImGui::SetNextItemWidth(ImGui::CalcTextSize("Despawn").x + ImGui::GetFrameHeight() + 2.f * Style.FramePadding.x);
		if (ImGui::BeginCombo("##Kind", bWalk ? "Walk to" : bDespawn ? "Despawn" : TCHAR_TO_UTF8(*OtherKind))) {
			if (ImGui::Selectable("Walk to", bWalk) && !bWalk) {
				Step.Fragment.InitializeAs<FControllerFloorFragment>();
			}
			if (ImGui::Selectable("Despawn", bDespawn) && !bDespawn) {
				Step.Fragment.InitializeAs<FControllerEndFragment>();
			}
			ImGui::EndCombo();
		}

		const char* Warning = nullptr;
		if (bWalk) {
			ImGui::SameLine();
			// NAME: walk to that point. SET: each agent walks to a random point of the set
			const bool bNamed = Step.Mode == EControllerNameMode::NAME;
			if (!Step.HasTarget()) {
				Warning = "Pick where to walk to (nothing spawns until then)";
			} else if (!Waypoints || !StepFindsTarget(Step, *Waypoints)) {
				Warning = bNamed ? "Not in the layout: agents wait at this step" : "No point is in this set: agents wait at this step";
			}

			const FStepTargetSet* StepSet = bNamed ? nullptr : Sets.FindByPredicate([&Step](const FStepTargetSet& Set) {
				return Set.Class == Step.ActorClass && Set.Name == Step.Name;
			});
			const FString Preview = Step.Name.IsEmpty() ? FString(TEXT("(pick a point or set)"))
				: bNamed ? Step.Name : GetStepSetLabel(StepSet ? *StepSet : FStepTargetSet{ Step.ActorClass, Step.Name, 0 });
			const float ButtonsWidth = 2.f * ImGui::GetFrameHeight() + 2.f * Style.ItemSpacing.x;
			ImGui::SetNextItemWidth(FMath::Max(ImGui::GetContentRegionAvail().x - ButtonsWidth, 4.f * ImGui::GetFrameHeight()));
			if (ImGui::BeginCombo("##Target", TCHAR_TO_UTF8(*Preview))) {
				ImGui::SeparatorText("Sets / Groups");
				for (int32 SetIndex = 0; SetIndex < Sets.Num(); ++SetIndex) {
					const FStepTargetSet& Set = Sets[SetIndex];
					ImGui::PushID(SetIndex);	// A waypoint set and a spawner set can have the same name
					const bool bSelected = !bNamed && Step.ActorClass == Set.Class && Step.Name == Set.Name;
					if (ImGui::Selectable(TCHAR_TO_UTF8(*GetStepSetLabel(Set)), bSelected)) {
						Step.ActorClass = Set.Class;
						Step.Mode = EControllerNameMode::SET;
						Step.Name = Set.Name;
					}
					ImGui::SetItemTooltip("Each agent walks to one of these %d points, picked at random.", Set.Count);
					ImGui::PopID();
				}
				if (Sets.IsEmpty()) {
					ImGui::TextDisabled("No sets: type a set name in a point's Sets box");
				}
				ImGui::SeparatorText("Points");
				for (const ABaseWaypoint* Target : Targets) {
					const bool bSelected = bNamed && Step.ActorClass == Target->GetRegisteredClass() && Step.Name == Target->GetWaypointName();
					if (ImGui::Selectable(TCHAR_TO_UTF8(*Target->GetWaypointName()), bSelected)) {
						Step.ActorClass = Target->GetRegisteredClass();
						Step.Mode = EControllerNameMode::NAME;
						Step.Name = Target->GetWaypointName();
					}
				}
				if (Targets.IsEmpty()) {
					ImGui::TextDisabled("No waypoints: place one first");
				}
				ImGui::EndCombo();
			}
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(StepIndex == 0);
		if (ImGui::ArrowButton("##Up", ImGuiDir_Up)) {
			Action = ESpawnerStepAction::MoveUp;
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0.f))) {
			Action = ESpawnerStepAction::Remove;
		}
		ImGui::SetItemTooltip("Remove this step");

		if (Warning) {
			ImGui::TextColored(ImGuiTheme::WarningColor, "    %s", Warning);
		}
		ImGui::PopID();
		return Action;
	}
}

UImGuiSystem::UImGuiSystem() {
	// Loaded in the constructor so the material is always included in packaged builds
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> OutlineMaterial(TEXT("/Game/CrowdCrush/M_SelectionOutline.M_SelectionOutline"));
	SelectionOutlineMaterial = OutlineMaterial.Object;
	// The placement ghost's cube (actor types) and see-through material, as UHeatmapLayoutSubsystem's area planes
	static ConstructorHelpers::FObjectFinder<UStaticMesh> GhostCube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> GhostMaterial(TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent"));
	PlacementGhostCube = GhostCube.Object;
	PlacementGhostMaterial = GhostMaterial.Object;
}

void UImGuiSystem::OnWorldBeginPlay(UWorld& InWorld) {
	Super::OnWorldBeginPlay(InWorld);

	// A station's layout is the named layout of its name, so the Save / Load dialog starts on it.
	// Project folders save into their folder with File > Save instead.
	const UProjectSystem* Projects = UProjectSystem::Get(&InWorld);
	if (Projects && Projects->IsCurrentProjectStation()) {
		FCStringAnsi::Strncpy(LayoutNameBuffer, TCHAR_TO_UTF8(*Projects->GetCurrentProjectName()), UE_ARRAY_COUNT(LayoutNameBuffer));
	}
	Thumbnails = MakeUnique<FLayoutThumbnails>();
	ShortcutKeyFilter = FShortcutKeyFilter::Register(InWorld);

	if (UModelImportSubsystem* ModelImport = InWorld.GetSubsystem<UModelImportSubsystem>()) {
		ModelImport->OnModelImported.AddUObject(this, &UImGuiSystem::HandleModelImported);
	}
	if (ULayoutEditorSystem* Layout = InWorld.GetSubsystem<ULayoutEditorSystem>()) {
		Layout->OnObjectTypeRemoved.AddUObject(this, &UImGuiSystem::HandleObjectTypeRemoved);
	}
	// A run following the recording is about to put recorded edits back, which may delete or make again objects
	if (UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(&InWorld)) {
		Replay->OnGuidedLayoutChanging.AddUObject(this, &UImGuiSystem::ReleaseSelection);
		Replay->OnRecordingCut.AddUObject(this, &UImGuiSystem::HandleRecordingCut);
	}

	if (!SelectionOutlineMaterial) {
		UE_LOG(LogImGuiSystem, Warning, TEXT("M_SelectionOutline not found, selected objects won't be outlined"));
		return;
	}

	// An unbound post-process volume applies the outline material everywhere, in every level, without placing anything
	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags |= RF_Transient;
	if (APostProcessVolume* Volume = InWorld.SpawnActor<APostProcessVolume>(SpawnParams)) {
		Volume->bUnbound = true;
		Volume->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.f, SelectionOutlineMaterial));
	}
}

void UImGuiSystem::Deinitialize() {
	if (UWorld* World = GetWorld()) {
		if (UModelImportSubsystem* ModelImport = World->GetSubsystem<UModelImportSubsystem>()) {
			ModelImport->OnModelImported.RemoveAll(this);
		}
		if (ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>()) {
			Layout->OnObjectTypeRemoved.RemoveAll(this);
		}
		if (UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(World)) {
			Replay->OnGuidedLayoutChanging.RemoveAll(this);
			Replay->OnRecordingCut.RemoveAll(this);
		}
	}

	// Give the whole window back to the 3D view, e.g. for the next level
	SetGameViewRect(FVector2f::ZeroVector, FVector2f::UnitVector);
	// Destroys the preview world along with the game world
	Thumbnails.Reset();
	FShortcutKeyFilter::Unregister(ShortcutKeyFilter);
	if (AStaticMeshActor* Ghost = PlacementGhost.Get()) {
		Ghost->Destroy();
	}
	PlacementGhost.Reset();

	Super::Deinitialize();
}

void UImGuiSystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);
	// Last, in every world (the start menu and the station map too): after whatever this frame asked to open a level
	ON_SCOPE_EXIT {
		DrawLevelOpeningOverlay();
	};

	// The start menu is UMG; the editor is only for stations and projects
	if (Cast<AMainMenuGameMode>(GetWorld()->GetAuthGameMode())) return;

	// The station map (OSM) has no layout to edit
	const UStationBrowserSubsystem* Browser = GetWorld()->GetSubsystem<UStationBrowserSubsystem>();
	if (Browser && Browser->IsStationMap()) return;

	// Checked after everything this frame that can move the gizmo (list clicks, Ctrl+click sync), see IsGizmoClick
	ON_SCOPE_EXIT {
		TrackGizmoTarget();
	};

	// Drop selected objects that were destroyed (deleted, or removed by loading a layout)
	SelectedActors.RemoveAll([](const TWeakObjectPtr<AActor>& Actor) { return !Actor.IsValid(); });
	MoveSelectionWithGizmoObject();
	UpdateSelectionOutline();

	const ImGui::FScopedContext ScopedContext;
	if (!ScopedContext) {
		return;
	}

	// Keep every ImGui window inside the game window. The plugin turns multi-viewports on, which lets windows
	// be dragged out as separate OS windows and saves their positions in desktop space, so they turned up
	// somewhere else whenever the game window moved. In single-viewport mode positions are relative to the
	// game window and are saved to Saved/Config/<Platform>/ImGui.ini, so a window stays where it was dragged.
	ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_ViewportsEnable;

	// Keyboard navigation of a focused panel must not claim the keyboard. The plugin's overlay (SImGuiOverlay) takes every
	// key while IO.WantCaptureKeyboard is set, and ImGui sets it whenever a panel merely has focus (NavActive), so after
	// clicking a panel WASD and R stopped reaching the camera pawn. Text boxes and widgets in use still take the keys.
	ImGui::GetIO().ConfigNavCaptureKeyboard = false;

	// Colours, sizes and fonts (once per ImGui context, i.e. per game or PIE session)
	ImGuiTheme::ApplyOnce();

	ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>();
	if (!Layout) {
		return;
	}
	// The open project's layout has just been loaded (or couldn't be)
	ShowPendingLayoutLoadResult();

	// The top bar comes first: it takes its height off the top of the main viewport's work area, which the dockspace fills
	DrawTopBar(*Layout);

	// Dockspace over the whole game window. Panels dock around its edges; the middle (central node) stays empty and
	// see-through, so the 3D view shows there and clicks in it go to the game. Nothing can be docked over the middle.
	const ImGuiID DockspaceId = ImGui::GetID(DockspaceName);
	if (bResetDockLayout || !ImGui::DockBuilderGetNode(DockspaceId)) {
		// First launch (nothing saved in ImGui.ini yet) or View > Reset Layout
		BuildDefaultDockLayout(DockspaceId);
		bResetDockLayout = false;
	}
	// The dockspace draws the gaps between panels (its splitters) in the Border colour: keep them background-coloured
	ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.f, 0.f, 0.f, 0.f));
	ImGui::DockSpaceOverViewport(DockspaceId, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode | ImGuiDockNodeFlags_NoDockingOverCentralNode);
	ImGui::PopStyleColor();
	FitGameViewToCentralNode(DockspaceId);

#if !UE_BUILD_SHIPPING
	if (bShowDemoWindow) {
		ImGui::ShowDemoWindow(&bShowDemoWindow);
	}
	if (bShowCrowdAudioWindow) {
		DrawCrowdAudioWindow();
	}
#endif

	DrawPlaceEditWindow(*Layout);
	DrawCrowdSettingsWindow();
	DrawObjectsWindow(*Layout);
	DrawSimulationBar();
	DrawSaveLoadWindow(*Layout);
	DrawHeatmapWindow();
	DrawPersonalitiesWindow();
	DrawReplayWindow();
	DrawReportWindow();
	DrawPerformanceWindow();
	ShowControlsOnFirstRun();
	DrawControlsWindow();
	DrawConfirmPopup();
	DrawProjectPopups();
	// After the popups: one that leaves the level (Don't save, Create) does it this frame, and the panel then closes
	// instead of drawing its pictures into the frame left on screen while the next level loads
	DrawSiteImportWindow();
	// After the panels: a click in the world first ends any typing in Place / Edit (applied to the object being edited),
	// then changes the selection
	HandleWorldInput(*Layout);
	UpdatePlacementGhost(*Layout);
	DrawSelectionHighlight(*Layout);
	DrawArrivalAreas(*Layout);
	// Not mid-drag: changing the gizmo's axes or steps under the mouse would break the drag
	if (!IsUserEditing()) {
		ApplyGizmoSpace();
		ApplyGizmoSnap();
	}

	// After everything this frame that can change the layout: records finished moves and edits of the selection for Ctrl+Z
	if (ULayoutUndoRedoSystem* UndoRedoSystem = GetUndoRedoSystem()) {
		UndoRedoSystem->Update(SelectedActors, IsUserEditing());
	}
}

void UImGuiSystem::DrawTopBar(ULayoutEditorSystem& Layout) {
	ImGuiViewport* MainViewport = ImGui::GetMainViewport();
	constexpr ImGuiWindowFlags BarFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
	if (ImGui::BeginViewportSideBar("##TopBar", MainViewport, ImGuiDir_Up, TopBarHeight, BarFlags)) {
		const float CentreY = TopBarHeight * 0.5f;
		const float ButtonY = CentreY - ImGui::GetFrameHeight() * 0.5f;

		ImGui::SetCursorPos(ImVec2(TopBarInset, CentreY - LogoSize * 0.5f));
		ImGuiTheme::LogoPlaceholder(LogoSize);

		if (BeginTopBarMenu("File", FilePopupName, ButtonY, LogoGap)) {
			DrawFileMenu(Layout);
			ImGui::EndPopup();
		}
		if (BeginTopBarMenu("Edit", EditPopupName, ButtonY)) {
			DrawEditMenu(Layout);
			ImGui::EndPopup();
		}
		if (BeginTopBarMenu("Create", CreatePopupName, ButtonY)) {
			DrawCreateMenu(Layout);
			ImGui::EndPopup();
		}

		const UProjectSystem* Projects = GetProjectSystem();
		const FString LayoutName = FLayoutSaveLoad::CleanLayoutName(UTF8_TO_TCHAR(LayoutNameBuffer));
		// "Save*" while there are unsaved changes; "###" keeps the button's ID when its label changes
		const bool bUnsaved = HasUnsavedChanges();
		if (TopBarButton(bUnsaved ? "Save*###Save" : "Save###Save", ButtonY)) {
			SaveOrAskForName(Layout);
		}
		const char* const UnsavedNote = bUnsaved ? " (unsaved changes)" : "";
		if (Projects && Projects->HasOpenProject()) {
			ImGui::SetItemTooltip("Save project \"%s\"%s", TCHAR_TO_UTF8(*Projects->GetCurrentProjectName()), UnsavedNote);
		} else if (LayoutName.IsEmpty()) {
			ImGui::SetItemTooltip("Choose a name to save under%s", UnsavedNote);
		} else {
			ImGui::SetItemTooltip("Save as \"%s\"%s", TCHAR_TO_UTF8(*LayoutName), UnsavedNote);
		}

		if (TopBarButton("Load", ButtonY)) {
			OpenSaveLoadWindow();
		}
		ImGui::SetItemTooltip("Load a saved layout, or save under another name");

		if (BeginTopBarMenu("View", ViewPopupName, ButtonY)) {
			ImGui::MenuItem(PlaceEditWindowName, nullptr, &bShowPlaceEditWindow);
			ImGui::MenuItem(CrowdSettingsWindowName, nullptr, &bShowCrowdSettingsWindow);
			ImGui::MenuItem(ObjectsWindowName, nullptr, &bShowObjectsWindow);
			ImGui::MenuItem(PerformanceWindowName, nullptr, &bShowPerformanceWindow);
			ImGui::MenuItem("Heatmap", nullptr, &bShowHeatmapWindow);
			ImGui::SetItemTooltip("Density heatmap: levels, Fruin levels of service per kind of area, colours");
#if !UE_BUILD_SHIPPING
			ImGui::Separator();
			ImGui::MenuItem("ImGui demo", nullptr, &bShowDemoWindow);
			ImGui::MenuItem("Crowd audio reverb", nullptr, &bShowCrowdAudioWindow);
			// The agent debug view is a console variable of CrowdSim's UCrowdAgentDebugProcessor (no header needed)
			if (IConsoleVariable* AgentDebug{ IConsoleManager::Get().FindConsoleVariable(TEXT("crowd.debug.agents")) }) {
				if (ImGui::BeginMenu("Agent debug")) {
					const int32 Mode{ AgentDebug->GetInt() };
					if (ImGui::MenuItem("Off", nullptr, Mode == 0)) AgentDebug->Set(0, ECVF_SetByConsole);
					if (ImGui::MenuItem("Personality rings", nullptr, Mode == 1)) AgentDebug->Set(1, ECVF_SetByConsole);
					if (ImGui::MenuItem("Rings + labels", nullptr, Mode == 2)) AgentDebug->Set(2, ECVF_SetByConsole);
					ImGui::SetItemTooltip("Labels show personality, current state (Walk, Linger, Retry, ...) and speed for agents near the camera");
					ImGui::EndMenu();
				}
			}
			// The same for the route cost view, a console variable of CrowdSim's UCrowdZoneSubsystem
			if (IConsoleVariable* CostDebug{ IConsoleManager::Get().FindConsoleVariable(TEXT("crowd.debug.costs")) }) {
				if (ImGui::BeginMenu("Route cost debug")) {
					const int32 Mode{ CostDebug->GetInt() };
					if (ImGui::MenuItem("Off", nullptr, Mode == 0)) CostDebug->Set(0, ECVF_SetByConsole);
					if (ImGui::MenuItem("Zones", nullptr, Mode == 1)) CostDebug->Set(1, ECVF_SetByConsole);
					ImGui::SetItemTooltip("Each zone coloured by the wait getting in (green none, red long), with its loads, gate wait and belt");
					if (ImGui::MenuItem("Zones + agents", nullptr, Mode == 2)) CostDebug->Set(2, ECVF_SetByConsole);
					ImGui::SetItemTooltip("Also labels agents near the camera with their weights and the waits they expect at the zones on their routes");
					ImGui::EndMenu();
				}
			}
#endif
			ImGui::Separator();
			if (ImGui::MenuItem("Reset Layout")) {
				bShowPlaceEditWindow = bShowCrowdSettingsWindow = bShowObjectsWindow = true;
				bResetDockLayout = true;
			}
			ImGui::EndPopup();
		}
		if (BeginTopBarMenu("Help", HelpPopupName, ButtonY)) {
			DrawHelpMenu();
			ImGui::EndPopup();
		}

		// The gizmo's mode, which only the R key changes (BP_CCPawn), while there is a selection for it to be on
		float GizmoSpaceGap = LogoGap;
		if (!SelectedActors.IsEmpty() && !GizmoModeLabel.IsEmpty()) {
			ImGui::SameLine(0.f, LogoGap);
			ImGui::SetCursorPosY(CentreY - ImGui::GetTextLineHeight() * 0.5f);
			ImGui::TextDisabled("%s (R)", TCHAR_TO_UTF8(*GizmoModeLabel));
			ImGui::SetItemTooltip("R switches move / rotate / scale");
			GizmoSpaceGap = TopBarButtonGap;
		}

		// World / Local for the gizmo's move and rotate handles, like Unreal's toolbar button. Greyed out while scaling,
		// which always uses the object's own axes. "###" keeps the button's ID when its label changes
		ImGui::BeginDisabled(bGizmoScaling);
		if (TopBarButton(bLocalGizmoSpace ? ICON_FA_CUBE "  Local###GizmoSpace" : ICON_FA_GLOBE "  World###GizmoSpace", ButtonY, GizmoSpaceGap)) {
			bLocalGizmoSpace = !bLocalGizmoSpace;
		}
		ImGui::EndDisabled();
		if (bGizmoScaling) {
			ImGui::SetItemTooltip("Scale always uses the object's own axes");
		} else {
			ImGui::SetItemTooltip(bLocalGizmoSpace ? "Gizmo moves and rotates along the object's own axes (1)"
				: "Gizmo moves and rotates along the world's axes (1)");
		}

		if (BeginTopBarMenu(TCHAR_TO_UTF8(*GetSnapLabel()), SnapPopupName, ButtonY)) {
			DrawSnapMenu();
			ImGui::EndPopup();
		}

		// Result of the last save or load, for a few seconds
		if (!SaveLoadMessage.IsEmpty() && FPlatformTime::Seconds() - SaveLoadMessageTime < TopBarMessageSeconds) {
			ImGui::SameLine(0.f, LogoGap);
			ImGui::SetCursorPosY(CentreY - ImGui::GetTextLineHeight() * 0.5f);
			ImGui::TextColored(bSaveLoadFailed ? ImGuiTheme::FailureColor : ImGuiTheme::SuccessColor, "%s", TCHAR_TO_UTF8(*SaveLoadMessage));
		}

		// Back to Map (only for a station opened from the OSM station map), Back to Menu and Exit on the right
		UStationBrowserSubsystem* Browser = GetWorld()->GetSubsystem<UStationBrowserSubsystem>();
		const bool bCanReturnToMap = Browser && Browser->CanReturnToMap();
		const ImGuiStyle& Style = ImGui::GetStyle();
		float RightButtonsWidth = ImGui::CalcTextSize(BackToMenuLabel).x + ImGui::CalcTextSize(ExitLabel).x + Style.FramePadding.x * 4.f + Style.ItemSpacing.x;
		if (bCanReturnToMap) {
			RightButtonsWidth += ImGui::CalcTextSize(BackToMapLabel).x + Style.FramePadding.x * 2.f + Style.ItemSpacing.x;
		}
		ImGui::SameLine(ImGui::GetWindowWidth() - TopBarInset - RightButtonsWidth);
		ImGui::SetCursorPosY(ButtonY);
		if (bCanReturnToMap) {
			// The subsystem asks first
			if (ImGuiTheme::TextButton(BackToMapLabel)) {
				Browser->RequestReturnToMap();
			}
			ImGui::SameLine();
			ImGui::SetCursorPosY(ButtonY);
		}
		if (ImGuiTheme::TextButton(BackToMenuLabel)) {
			ReturnToMenu();
		}
		ImGui::SameLine();
		ImGui::SetCursorPosY(ButtonY);
		if (ImGuiTheme::TextButton(ExitLabel)) {
			RequestExit();
		}
	}
	ImGui::End();

	// Thin empty strips along the other edges, so the panels don't touch the edges of the window
	const ImGuiDir MarginEdges[] = { ImGuiDir_Left, ImGuiDir_Right, ImGuiDir_Down };
	const char* const MarginNames[] = { "##MarginLeft", "##MarginRight", "##MarginBottom" };
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(MarginEdges); ++Index) {
		ImGui::BeginViewportSideBar(MarginNames[Index], MainViewport, MarginEdges[Index], ScreenMargin, BarFlags | ImGuiWindowFlags_NoInputs);
		ImGui::End();
	}
	ImGui::PopStyleVar();
}

void UImGuiSystem::DrawFileMenu(ULayoutEditorSystem& Layout) {
	UProjectSystem* Projects = GetProjectSystem();
	// Read once per opening: listing projects scans the level folders (synchronously in the editor)
	if (ImGui::IsWindowAppearing()) {
		RecentProjects = Projects ? Projects->GetRecentProjects(RecentProjectsInMenu) : TArray<FProjectInfo>();
	}

	// New and Open switch level, so they ask first (DrawProjectPopups, ConfirmLeave)
	if (ImGui::MenuItem(ICON_FA_FILE_CIRCLE_PLUS "  New Project...", nullptr, false, Projects != nullptr)) {
		bOpenNewProjectPopup = true;
	}
	if (ImGui::BeginMenu(ICON_FA_CLOCK_ROTATE_LEFT "  Open Recent", Projects != nullptr)) {
		bool bAnyOther = false;
		for (int32 Index = 0; Index < RecentProjects.Num(); ++Index) {
			const FProjectInfo& Project = RecentProjects[Index];
			if (Projects->IsCurrentProject(Project)) {
				continue;
			}
			bAnyOther = true;
			ImGui::PushID(Index);
			// A project folder that was moved or deleted can't be opened from here (the start menu can find it again)
			if (ImGui::MenuItem(TCHAR_TO_UTF8(*(EscapeLabel(Project.Name) + TEXT("###Project"))), nullptr, false, !Project.bMissing)) {
				ConfirmLeave(FString::Printf(TEXT("Open \"%s\"?"), *Project.Name), TEXT("Open"), [this, Project](FString& OutError) {
					UProjectSystem* ProjectSystem = GetProjectSystem();
					return ProjectSystem && ProjectSystem->OpenProject(Project, OutError);
				});
			}
			if (Project.bMissing) {
				ImGui::SetItemTooltip("Not found: %s", TCHAR_TO_UTF8(*Project.ProjectFile));
			}
			ImGui::PopID();
		}
		if (!bAnyOther) {
			ImGui::TextDisabled("No other projects yet");
		}
		ImGui::EndMenu();
	}

	ImGui::Separator();
	// Like the Save button: the open project, or (a level started directly) the layout name, asking for one if there's none yet
	const FString LayoutName = FLayoutSaveLoad::CleanLayoutName(UTF8_TO_TCHAR(LayoutNameBuffer));
	FString SaveLabel;
	if (Projects && Projects->HasOpenProject()) {
		SaveLabel = FString::Printf(TEXT("Save project \"%s\""), *EscapeLabel(Projects->GetCurrentProjectName()));
	} else {
		SaveLabel = LayoutName.IsEmpty() ? FString(TEXT("Save...")) : FString::Printf(TEXT("Save \"%s\""), *EscapeLabel(LayoutName));
	}
	if (HasUnsavedChanges()) {
		SaveLabel += TEXT("*");
	}
	if (ImGui::MenuItem(TCHAR_TO_UTF8(*(UTF8_TO_TCHAR(ICON_FA_FLOPPY_DISK "  ") + SaveLabel + TEXT("###Save"))))) {
		SaveOrAskForName(Layout);
	}
	if (ImGui::MenuItem(ICON_FA_FOLDER_OPEN "  Save As / Load...")) {
		OpenSaveLoadWindow();
	}
	if (ImGui::MenuItem(ICON_FA_FILE_IMPORT "  Import floorplan...")) {
		OpenSiteImportWindow();
	}
	if (ImGui::MenuItem(ICON_FA_FILM "  Save / Load Replay...", nullptr, false, UCrowdReplaySubsystem::Get(GetWorld()) != nullptr)) {
		OpenReplayWindow();
	}
	{
		// The report is built from the recording: nothing to show before the simulation has run
		const UCrowdReportSubsystem* Reports = UCrowdReportSubsystem::Get(GetWorld());
		const bool bCanBuild = Reports && Reports->CanBuild();
		if (ImGui::MenuItem(ICON_FA_CHART_LINE "  Analysis Report...", nullptr, false, bCanBuild)) {
			OpenReportWindow();
		}
		ImGui::SetItemTooltip(bCanBuild ? "Pauses the simulation and opens the report of the recorded run"
			: "Nothing recorded yet: run the simulation first");
	}
	// A station saved in the .exe keeps the user's copy: this goes back to the team's layout
	if (Projects && Projects->CanRevertToTeamLayout() && ImGui::MenuItem(ICON_FA_ROTATE_LEFT "  Revert to team layout")) {
		// Deletes the user's copy and reopens the level: always asks, saved or not
		Confirm(FLayoutConfirmRequest::Ask(TEXT("Revert to team layout?"),
			FString::Printf(TEXT("Your changes to \"%s\" are deleted, saved ones too,\nand the team's layout is opened again."), *Projects->GetCurrentProjectName()),
			TEXT("Revert"), [this](FString& OutError) {
				UProjectSystem* ProjectSystem = GetProjectSystem();
				return ProjectSystem && ProjectSystem->RevertToTeamLayout(OutError);
			}));
	}

	ImGui::Separator();
	if (ImGui::MenuItem(ICON_FA_HOUSE "  Back to Menu")) {
		ReturnToMenu();
	}
	// Only when this station was opened from the OSM station map; the subsystem asks first
	UStationBrowserSubsystem* Browser = GetWorld()->GetSubsystem<UStationBrowserSubsystem>();
	if (Browser && Browser->CanReturnToMap() && ImGui::MenuItem(ICON_FA_MAP "  Back to Map", "M")) {
		Browser->RequestReturnToMap();
	}
	if (ImGui::MenuItem(ICON_FA_POWER_OFF "  Exit")) {
		RequestExit();
	}
}

void UImGuiSystem::DrawCreateMenu(ULayoutEditorSystem& Layout) {
	// Picks the type to place, the same as the tiles and the Add Start / End Point buttons in Place / Edit
	const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();
	const UModelImportSubsystem* ModelImport = GetWorld()->GetSubsystem<UModelImportSubsystem>();
	for (int32 TypeIndex = 0; TypeIndex < Types.Num(); ++TypeIndex) {
		if (!Layout.IsPlaceableType(TypeIndex)) {
			continue;
		}
		const bool bImported = ModelImport && ModelImport->IsImportedType(TypeIndex);
		FString Label = FString::Printf(TEXT("%s  %s"), UTF8_TO_TCHAR(GetTypeIcon(Layout, TypeIndex, bImported)), *EscapeLabel(Types[TypeIndex].Name));
		if (const TCHAR* PointKind = GetPointKindLabel(Layout, TypeIndex)) {
			Label += FString::Printf(TEXT(" (%s)"), PointKind);
		}
		const bool bPlacing = (PlacingTypeIndex == TypeIndex);
		ImGui::PushID(TypeIndex);
		if (ImGui::MenuItem(TCHAR_TO_UTF8(*(Label + TEXT("###Type"))), nullptr, bPlacing)) {
			StartPlacing(Layout, bPlacing ? INDEX_NONE : TypeIndex);
		}
		ImGui::PopID();
	}
	ImGui::Separator();
	if (ImGui::MenuItem(ICON_FA_STOP "  Stop placing", nullptr, false, PlacingTypeIndex != INDEX_NONE)) {
		StartPlacing(Layout, INDEX_NONE);
	}
}

void UImGuiSystem::RestartSimulation() {
	UCrowdSimulationSubsystem* Simulation = GetWorld()->GetSubsystem<UCrowdSimulationSubsystem>();
	if (!Simulation) {
		return;
	}
	// Restart first goes back to the end, which may delete or make again objects shown in the past
	const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	if (Replay && Replay->IsScrubbing()) {
		ReleaseSelection();
	}
	LayoutSimulation::Restart(*Simulation);
	ReplayMessage.Reset();
}

void UImGuiSystem::DrawEditMenu(ULayoutEditorSystem& Layout) {
	const ULayoutUndoRedoSystem* UndoRedoSystem = GetUndoRedoSystem();
	if (ImGui::MenuItem(ICON_FA_ARROW_ROTATE_LEFT "  Undo", "Ctrl+Z", false, UndoRedoSystem && UndoRedoSystem->CanUndo())) {
		UndoOrRedo(true);
	}
	if (ImGui::MenuItem(ICON_FA_ARROW_ROTATE_RIGHT "  Redo", "Ctrl+Y", false, UndoRedoSystem && UndoRedoSystem->CanRedo())) {
		UndoOrRedo(false);
	}
	ImGui::Separator();
	const ULayoutClipboard* Clipboard = GetClipboard();
	if (ImGui::MenuItem(ICON_FA_COPY "  Copy", "Ctrl+C", false, !SelectedActors.IsEmpty())) {
		CopySelection();
	}
	if (ImGui::MenuItem(ICON_FA_PASTE "  Paste", "Ctrl+V", false, Clipboard && Clipboard->HasCopy())) {
		PasteCopied();
	}
	if (ImGui::MenuItem(ICON_FA_CLONE "  Duplicate", "Ctrl+D", false, !SelectedActors.IsEmpty())) {
		DuplicateSelection();
	}
	ImGui::Separator();
	if (ImGui::MenuItem(ICON_FA_TRASH "  Delete", "Del", false, !SelectedActors.IsEmpty())) {
		DeleteSelectedWithGizmo(Layout);
	}
	if (ImGui::MenuItem(ICON_FA_OBJECT_GROUP "  Select all", "Ctrl+A")) {
		SelectAllPlaced(Layout);
	}
	ImGui::SetItemTooltip("Selects every placed object (not the level's own)");
	ImGui::Separator();
	if (ImGui::MenuItem(ICON_FA_CROSSHAIRS "  Focus", "F", false, !SelectedActors.IsEmpty())) {
		FocusCameraOnSelection();
	}
	const bool bCanRotate = PlacingTypeIndex != INDEX_NONE || !SelectedActors.IsEmpty();
	if (ImGui::MenuItem(ICON_FA_ROTATE_RIGHT "  Rotate", "T", false, bCanRotate)) {
		RotateSelectionOrPlacement(RotateStepDegrees);
	}
	if (ImGui::MenuItem(ICON_FA_ROTATE_LEFT "  Rotate back", "Shift+T", false, bCanRotate)) {
		RotateSelectionOrPlacement(-RotateStepDegrees);
	}
	ImGui::Separator();
	if (ImGui::MenuItem(ICON_FA_USERS "  Personalities...")) {
		OpenPersonalitiesWindow(nullptr);
	}
}

void UImGuiSystem::ShowTopBarMessage(const FString& Message, bool bFailed) {
	SaveLoadMessage = Message;
	bSaveLoadFailed = bFailed;
	SaveLoadMessageTime = FPlatformTime::Seconds();
}

void UImGuiSystem::CopySelection() {
	ULayoutClipboard* Clipboard = GetClipboard();
	if (!Clipboard) {
		return;
	}
	const TArray<AActor*> ToCopy = GetSelectedActors();
	// Only level objects selected: nothing is copied and the last copy stays, so say why Ctrl+V won't paste these
	const int32 NumCopied = Clipboard->Copy(ToCopy);
	if (NumCopied == 0 && !ToCopy.IsEmpty()) {
		NothingCopiedTime = FPlatformTime::Seconds();
	} else if (NumCopied > 0) {
		ShowTopBarMessage(FString::Printf(TEXT("Copied %d object%s"), NumCopied, NumCopied == 1 ? TEXT("") : TEXT("s")), false);
	}
}

void UImGuiSystem::DuplicateSelection() {
	ULayoutClipboard* Clipboard = GetClipboard();
	if (!Clipboard) {
		return;
	}
	const TArray<AActor*> ToDuplicate = GetSelectedActors();
	if (ToDuplicate.IsEmpty()) {
		return;
	}
	StopReplayPlayback();	// Its next seek would take the copies away again
	const TArray<AActor*> Duplicates = Clipboard->Duplicate(ToDuplicate);
	if (Duplicates.IsEmpty()) {
		NothingCopiedTime = FPlatformTime::Seconds();	// Only level objects selected: "Level objects can't be copied"
		return;
	}
	// Select the copies, as Paste does
	SelectWithGizmo(nullptr);
	AddToSelectionWithGizmo(Duplicates);
}

void UImGuiSystem::SelectAllPlaced(const ULayoutEditorSystem& Layout) {
	TArray<AActor*> Placed = Layout.GetPlacedActors();
	const int32 NumPlaced = Placed.Num();
	if (NumPlaced > MaxSelectAll) {
		Placed.SetNum(MaxSelectAll);
		ShowTopBarMessage(FString::Printf(TEXT("Selected the first %d of %d objects"), MaxSelectAll, NumPlaced), true);
	}
	SelectWithGizmo(nullptr);
	if (!Placed.IsEmpty()) {
		AddToSelectionWithGizmo(Placed);
	}
}

void UImGuiSystem::PasteCopied() {
	ULayoutClipboard* Clipboard = GetClipboard();
	if (!Clipboard) {
		return;
	}
	StopReplayPlayback();	// Its next seek would take the copies away again
	const TArray<AActor*> Pasted = Clipboard->Paste();
	if (Pasted.IsEmpty()) {
		return;
	}

	// Select the copies so they can be moved straight away, like a placed object
	SelectWithGizmo(nullptr);
	AddToSelectionWithGizmo(Pasted);
}

void UImGuiSystem::AddToSelectionWithGizmo(TConstArrayView<AActor*> Actors) {
	StopReplayPlayback();
	for (AActor* Actor : Actors) {
		SelectedActors.Add(Actor);
	}
	// The gizmo's object moved without the gizmo: forget where it was, or the next frame would move the rest of the
	// selection by the same amount (MoveSelectionWithGizmoObject)
	MoveGizmoTo(GetPrimarySelection());
	GroupPivotActor = nullptr;
}

void UImGuiSystem::ApplyGizmoSpace() {
	UObject* Gizmo = GetGizmo(GetEditorPawn(GetWorld()));
	if (!Gizmo) {
		return;
	}
	const FString Mode = GetEnumValueName(*Gizmo, GizmoTransformModeVariable);
	const FString Space = GetEnumValueName(*Gizmo, GizmoAlignSpaceVariable);
	// ETransformMode's entries are Translation, Rotation and Scale; the top bar shows them as the user knows them
	GizmoModeLabel = Mode == TEXT("Translation") ? TEXT("Move") : Mode == TEXT("Rotation") ? TEXT("Rotate") : Mode == GizmoScaleMode ? TEXT("Scale") : TEXT("");
	if (Mode.IsEmpty() || Space.IsEmpty()) {
		if (!bWarnedGizmoSpace) {
			UE_LOG(LogImGuiSystem, Warning, TEXT("%s has no AlignSpace / ActiveTransformMode enum variables any more: World / Local doesn't work"), *Gizmo->GetClass()->GetName());
			bWarnedGizmoSpace = true;
		}
		return;
	}

	// Like Unreal, scale always uses the object's own axes, whatever the World / Local choice: scaling stretches an
	// object along its own axes, so world-aligned scale handles would point another way. Move and rotate follow the
	// choice. Set again whenever it differs, e.g. if the pawn resets it
	bGizmoScaling = Mode == GizmoScaleMode;
	const TCHAR* Wanted = (bGizmoScaling || bLocalGizmoSpace) ? GizmoLocalSpace : GizmoWorldSpace;
	if (Space == Wanted) {
		return;
	}
	if (!SetGizmoAlignSpace(*Gizmo, Wanted) && !bWarnedGizmoSpace) {
		UE_LOG(LogImGuiSystem, Warning, TEXT("%s::SetAlignSpace can't be called with \"%s\": World / Local doesn't work"), *Gizmo->GetClass()->GetName(), Wanted);
		bWarnedGizmoSpace = true;
	}
}

void UImGuiSystem::ApplyGizmoSnap() {
	UObject* Gizmo = GetGizmo(GetEditorPawn(GetWorld()));
	if (!Gizmo) {
		return;
	}
	const bool bMoveSet = SetGizmoSnap(*Gizmo, GizmoMoveSnapVariable, bSnapEnabled, GizmoMoveStepVariable, MoveStepMetres * 100.0);
	const bool bRotateSet = SetGizmoSnap(*Gizmo, GizmoRotateSnapVariable, bSnapEnabled, GizmoRotateStepVariable, RotateStepDegrees);
	if ((!bMoveSet || !bRotateSet) && !bWarnedGizmoSnap) {
		UE_LOG(LogImGuiSystem, Warning, TEXT("%s has no bEnableLocationSnap / LocationGridSize / bEnableRotationSnap / RotationGridSize variables any more: snapping doesn't work"), *Gizmo->GetClass()->GetName());
		bWarnedGizmoSnap = true;
	}
}

ULayoutClipboard* UImGuiSystem::GetClipboard() const {
	return GetWorld() ? GetWorld()->GetSubsystem<ULayoutClipboard>() : nullptr;
}

bool UImGuiSystem::IsUserEditing() const {
	// A gizmo drag, a click placing an object, or a box or slider in a panel being used
	return ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left);
}

void UImGuiSystem::UndoOrRedo(bool bUndo) {
	ULayoutUndoRedoSystem* UndoRedoSystem = GetUndoRedoSystem();
	if (!UndoRedoSystem || !(bUndo ? UndoRedoSystem->CanUndo() : UndoRedoSystem->CanRedo())) {
		return;
	}

	// Replay playback's next seek would put the layout back (and clear the history)
	StopReplayPlayback();
	// Objects may be destroyed or made again: take the gizmo and the selection off them first
	const TArray<TWeakObjectPtr<AActor>> PreviousSelection = SelectedActors;
	SelectWithGizmo(nullptr);
	const FLayoutUndoResult Result = bUndo ? UndoRedoSystem->Undo() : UndoRedoSystem->Redo();
	if (!Result.bApplied) {
		// Nothing was undone after all (e.g. a change that put things back as they were): keep the selection
		SelectedActors = PreviousSelection;
		MoveGizmoTo(GetPrimarySelection());
		return;
	}

	// Select what changed, so the user sees it
	const bool bSelectChanged = Result.Changed.Num() <= MaxSelectedAfterUndo;
	AddToSelectionWithGizmo(bSelectChanged ? TConstArrayView<AActor*>(Result.Changed) : TConstArrayView<AActor*>());
}

UProjectSystem* UImGuiSystem::GetProjectSystem() const {
	const UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UProjectSystem>() : nullptr;
}

ULayoutUndoRedoSystem* UImGuiSystem::GetUndoRedoSystem() const {
	return GetWorld() ? GetWorld()->GetSubsystem<ULayoutUndoRedoSystem>() : nullptr;
}

void UImGuiSystem::OpenSaveLoadWindow() {
	bShowSaveLoadWindow = true;
	ImGui::SetWindowFocus(SaveLoadWindowName);
}

void UImGuiSystem::HandleRecordingCut(double OldEnd, double NewEnd) {
	RecordingCutMessage = FString::Printf(TEXT("Recording cut at %s: the %s after it were dropped (the layout changed)"),
		*CrowdReportStyle::FormatTime(NewEnd), *CrowdReportStyle::FormatTime(OldEnd - NewEnd));
	RecordingCutMessageTime = FPlatformTime::Seconds();
}

void UImGuiSystem::ReturnToMenu() {
	ConfirmLeave(TEXT("Back to Menu?"), TEXT("Leave"), [this](FString&) {
		if (UProjectSystem* Projects = GetProjectSystem()) {
			Projects->ReturnToMenu();
		}
		return true;
	});
}

void UImGuiSystem::RequestExit() {
	ConfirmLeave(TEXT("Exit?"), TEXT("Exit"), [this](FString&) {
		// Closes the program in the packaged .exe. In the editor it only stops Play.
		UKismetSystemLibrary::QuitGame(GetWorld(), GetWorld()->GetFirstPlayerController(), EQuitPreference::Quit, false);
		return true;
	});
}

bool UImGuiSystem::HasUnsavedChanges() const {
	const ULayoutUndoRedoSystem* Undo = GetUndoRedoSystem();
	return Undo && Undo->HasUnsavedChanges();
}

void UImGuiSystem::Confirm(FLayoutConfirmRequest&& Request) {
	PendingConfirm = MoveTemp(Request);
	ConfirmError.Reset();
	bOpenConfirmPopup = true;
}

void UImGuiSystem::ConfirmIf(bool bAsk, FLayoutConfirmRequest&& Request) {
	if (bAsk) {
		Confirm(MoveTemp(Request));
		return;
	}
	FString Error;
	if (!Request.OnConfirm(Error) && !Error.IsEmpty()) {
		ShowTopBarMessage(Error, true);
	}
}

void UImGuiSystem::ConfirmLeave(const FString& Title, const FString& ConfirmLabel, TFunction<bool(FString& OutError)> Action, bool bCanSave) {
	FLayoutConfirmRequest Request = FLayoutConfirmRequest::Ask(Title,
		bCanSave ? TEXT("This layout has changes that aren't saved.") : TEXT("This layout has changes that aren't saved: they will be lost."),
		ConfirmLabel, MoveTemp(Action));
	Request.bOfferSave = bCanSave;
	ConfirmIf(HasUnsavedChanges(), MoveTemp(Request));
}

double UImGuiSystem::GetRecordedSeconds(const UCrowdReplaySubsystem& Replay) {
	return Replay.GetEndTime() - Replay.GetStartTime();
}

void UImGuiSystem::SaveOrAskForName(ULayoutEditorSystem& Layout) {
	if (UProjectSystem* Projects = GetProjectSystem(); Projects && Projects->HasOpenProject()) {
		bSaveLoadFailed = !Projects->SaveCurrentProject(Layout, SaveLoadMessage);
		SaveLoadMessageTime = FPlatformTime::Seconds();
		bSavedLayoutsDirty = true; // It may be one of the named layouts (stations)
	} else if (FLayoutSaveLoad::CleanLayoutName(UTF8_TO_TCHAR(LayoutNameBuffer)).IsEmpty()) {
		OpenSaveLoadWindow();
	} else {
		SaveLayout(Layout);
	}
}

void UImGuiSystem::BuildDefaultDockLayout(ImGuiID DockspaceId) {
	const ImGuiViewport* MainViewport = ImGui::GetMainViewport();

	ImGui::DockBuilderRemoveNode(DockspaceId);
	ImGui::DockBuilderAddNode(DockspaceId, ImGuiDockNodeFlags_DockSpace);
	ImGui::DockBuilderSetNodeSize(DockspaceId, MainViewport->WorkSize);

	// Panel column on the right, full height, and the Simulation bar under the 3D view; the rest is the 3D view
	ImGuiID Middle = DockspaceId;
	const ImGuiID Right = ImGui::DockBuilderSplitNode(Middle, ImGuiDir_Right, 0.25f, nullptr, &Middle);
	const ImGuiID Bottom = ImGui::DockBuilderSplitNode(Middle, ImGuiDir_Down, 0.1f, nullptr, &Middle);

	// Just tall enough for the buttons and the replay timeline under them in its rounded frame (padding of the bar, then
	// of the frame). It has no tab and stays docked: DrawSimulationBar sets that on its window every frame.
	const float BarHeight = 2.f * ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y + 4.f * ImGui::GetStyle().WindowPadding.y;
	ImGui::DockBuilderSetNodeSize(Bottom, ImVec2(ImGui::DockBuilderGetNode(Middle)->Size.x, BarHeight));

	// Docking order is the tab order
	ImGui::DockBuilderDockWindow(PlaceEditWindowName, Right);
	ImGui::DockBuilderDockWindow(CrowdSettingsWindowName, Right);
	ImGui::DockBuilderDockWindow(ObjectsWindowName, Right);
	ImGui::DockBuilderDockWindow(SimulationWindowName, Bottom);
	ImGui::DockBuilderFinish(DockspaceId);

	bFocusPlaceEditWindow = true;

	// Performance (when shown from the View menu) in the top-left corner of the 3D view
	bPlacePerformanceWindow = true;
}

void UImGuiSystem::FitGameViewToCentralNode(ImGuiID DockspaceId) {
	const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
	const ImGuiDockNode* CentralNode = ImGui::DockBuilderGetCentralNode(DockspaceId);
	if (!CentralNode || MainViewport->Size.x <= 0.f || MainViewport->Size.y <= 0.f) {
		return;
	}

	// Fractions of the game window, so DPI scaling (ImGui units vs pixels) doesn't matter
	const FVector2f Origin((CentralNode->Pos.x - MainViewport->Pos.x) / MainViewport->Size.x, (CentralNode->Pos.y - MainViewport->Pos.y) / MainViewport->Size.y);
	const FVector2f Size(CentralNode->Size.x / MainViewport->Size.x, CentralNode->Size.y / MainViewport->Size.y);

	// A view a few pixels wide is useless and a zero size breaks the camera projection, so keep a minimum
	SetGameViewRect(Origin, FVector2f(FMath::Max(Size.X, 0.05f), FMath::Max(Size.Y, 0.05f)));
}

void UImGuiSystem::SetGameViewRect(const FVector2f& Origin, const FVector2f& Size) {
	if (Origin.Equals(GameViewOrigin, 0.0005f) && Size.Equals(GameViewSize, 0.0005f)) {
		return;
	}

	// Uses the engine's split-screen layout: with one player the "None" split gives player 0 the whole window,
	// here it gets only the middle area instead. The camera's aspect ratio, mouse picking (DeprojectMousePositionToWorld)
	// and ProjectWorldLocationToScreen all follow the player's view rectangle, so the gizmo and clicking keep working.
	UWorld* World = GetWorld();
	UGameViewportClient* GameViewport = World ? World->GetGameViewport() : nullptr;
	if (!GameViewport || !GameViewport->SplitscreenInfo.IsValidIndex(ESplitScreenType::None) || GameViewport->SplitscreenInfo[ESplitScreenType::None].PlayerData.IsEmpty()) {
		return;
	}

	GameViewport->SplitscreenInfo[ESplitScreenType::None].PlayerData[0] = FPerPlayerSplitscreenData(Size.X, Size.Y, Origin.X, Origin.Y);
	GameViewport->LayoutPlayers();
	GameViewOrigin = Origin;
	GameViewSize = Size;
}

void UImGuiSystem::HandleWorldInput(ULayoutEditorSystem& Layout) {
	const ImGuiIO& IO = ImGui::GetIO();

	// No shortcut while typing (an ImGui text box or Unreal's console) or a popup is open: a question (Overwrite?, Load?)
	// must not have the layout change behind it. ImGui closes an open popup on Esc (before this runs, so it's checked as of
	// last frame too): that Esc was only for the popup
	const bool bPopupOpen = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
	const bool bKeysForPopup = bPopupOpen || bPopupOpenLastFrame;
	bPopupOpenLastFrame = bPopupOpen;
	const bool bShortcuts = !AreShortcutsBlocked() && !bKeysForPopup;

	// Delete key removes the selected objects
	if (bShortcuts && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
		DeleteSelectedWithGizmo(Layout);
	}

	// Ctrl+Z undoes, Ctrl+Y or Ctrl+Shift+Z redoes. Not while typing (a text box has its own undo) or in the middle of a drag.
	// A new Ctrl shortcut's letter also goes in FShortcutKeyFilter's list (ShortcutKeyFilter.cpp), or it moves the camera too
	if (bShortcuts && IO.KeyCtrl && !IsUserEditing()) {
		const bool bUndo = ImGui::IsKeyPressed(ImGuiKey_Z, false) && !IO.KeyShift;
		const bool bRedo = ImGui::IsKeyPressed(ImGuiKey_Y, false) || (ImGui::IsKeyPressed(ImGuiKey_Z, false) && IO.KeyShift);
		if (bUndo || bRedo) {
			UndoOrRedo(bUndo);
		}
		// Ctrl+C copies the selected objects, Ctrl+V pastes them (a text box has its own copy and paste)
		if (ImGui::IsKeyPressed(ImGuiKey_C, false)) {
			CopySelection();
		}
		if (ImGui::IsKeyPressed(ImGuiKey_V, false)) {
			PasteCopied();
		}
		// Ctrl+D duplicates the selected objects, Ctrl+A selects every placed one (a text box has its own select all)
		if (ImGui::IsKeyPressed(ImGuiKey_D, false)) {
			DuplicateSelection();
		}
		if (ImGui::IsKeyPressed(ImGuiKey_A, false)) {
			SelectAllPlaced(Layout);
		}
	}

	// 1: gizmo World / Local, 2: snapping, F: focus, T / Shift+T: rotate
	if (bShortcuts) {
		HandleEditKeys();
	}
	if (FPlatformTime::Seconds() - NothingCopiedTime < NothingCopiedSeconds) {
		ImGui::SetTooltip("Level objects can't be copied");
	}

	// Key 3 places the last placed type again at its last size and turn
	if (bShortcuts && ImGui::IsKeyPressed(ImGuiKey_3, false) && Layout.IsPlaceableType(LastPlacedTypeIndex) && PlacingTypeIndex != LastPlacedTypeIndex) {
		StartPlacing(Layout, LastPlacedTypeIndex);
		if (Layout.IsMeshType(LastPlacedTypeIndex)) {
			PlacementSize = LastPlacedSize;
		}
		PlacementYaw = LastPlacedYaw;
	}

	// Esc stops placing (or measuring on the floorplan), else clears the selection. In the editor Esc also ends Play-in-Editor,
	// so ` does the same there
	const bool bEscape = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GraveAccent, false);
	if (bShortcuts && bEscape) {
		if (IsTakingFloorplanClicks()) {
			StopFloorplanClicks();
		} else if (PlacingTypeIndex != INDEX_NONE) {
			StartPlacing(Layout, INDEX_NONE);
		} else {
			SelectWithGizmo(nullptr);
		}
	}
	
	if (bSyncGizmoToSelection) {
		bSyncGizmoToSelection = false;
		const APawn* Pawn = GetEditorPawn(GetWorld());
		const AActor* GizmoTarget = nullptr;
		if (Pawn && GetGizmoTarget(Pawn, GizmoTarget) && GizmoTarget != GetPrimarySelection()) {
			MoveGizmoTo(GetPrimarySelection());
		}
	}

	// The mouse is over an ImGui window, so clicks belong to the UI
	if (IO.WantCaptureMouse) {
		return;
	}

	// Measuring the scale or drawing the keep area on the floorplan takes the clicks
	if (HandleFloorplanClick()) {
		return;
	}

	FVector Location;
	AActor* HitActor = nullptr;
	const bool bHit = TraceUnderMouse(Location, HitActor, PlacingTypeIndex != INDEX_NONE);

	if (PlacingTypeIndex != INDEX_NONE) {
		const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();
		if (Types.IsValidIndex(PlacingTypeIndex)) {
			ImGui::SetTooltip("Click to place %s \xC2\xB7 Shift+click to place more \xC2\xB7 T: rotate (%.0f\xC2\xB0) \xC2\xB7 Esc to stop", TCHAR_TO_UTF8(*Types[PlacingTypeIndex].Name), PlacementYaw);
		}
		// The ghost (UpdatePlacementGhost) shows the object where this click would place it
		if (bHit) {
			PlacementGhostLocation = SnapPlacement(Location);
		}

		if (bHit && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
			AActor* Placed = Layout.SpawnObject(PlacingTypeIndex, SnapPlacement(Location), PlacementYaw, GetPlacementSizeMultiplier(Layout));
			if (ULayoutUndoRedoSystem* UndoRedoSystem = GetUndoRedoSystem()) {
				UndoRedoSystem->RecordPlaced(Placed);
			}
			// Put the gizmo straight onto the new object so it can be moved right away
			SelectWithGizmo(Placed);
			LastPlacedTypeIndex = PlacingTypeIndex; // Remember it for the 3 key, before StartPlacing clears it
			LastPlacedSize = PlacementSize;
			LastPlacedYaw = PlacementYaw;
			// Shift+click keeps placing the same type at the same size (each one its own undo step); a plain click stops
			if (!IO.KeyShift) {
				StartPlacing(Layout, INDEX_NONE);
			}
		}
	} else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
		// Clicking the gizmo starts a drag and keeps the selection, so a whole multi-selection can be moved without Ctrl.
		// Clicking any object in the list (placed or the level's own) selects it, clicking anything else clears the selection.
		// Level objects count too: BP_CCPawn puts the gizmo on them when clicked, so the selection has to follow.
		// BP_CCPawn handles the gizmo for world clicks itself, so only the list selection changes here.
		AActor* ClickedObject = Layout.FindObject(HitActor) != INDEX_NONE ? HitActor : nullptr;
		if (IsGizmoClick()) {
			return;
		}
		if (IsCtrlDown()) {
			// Ctrl+click adds or removes one object and keeps the rest; Ctrl+clicking empty space changes nothing.
			// BP_CCPawn still puts the gizmo on the clicked object, so it is moved back to the last selected one next frame.
			if (ClickedObject) {
				ToggleSelectWithGizmo(ClickedObject);
				bSyncGizmoToSelection = true;
			}
		} else {
			SelectedActors.Reset();
			if (ClickedObject) {
				StopReplayPlayback();
				SelectedActors.Add(ClickedObject);
				// Usually BP_CCPawn has already put the gizmo on it, but not when this click also ended typing in a panel box
				// (the panel put the gizmo back on the edited object). The gizmo must be on the selection: undo only watches that
				bSyncGizmoToSelection = true;
			}
		}
	}
}

bool UImGuiSystem::IsCtrlDown() const {
	// Only ImGui's state: it sees Ctrl both over the panels and over the 3D view. The player's input (what BP_CCPawn reads)
	// isn't used: when Ctrl is released over an ImGui panel the plugin takes the key-up, so the player controller kept
	// reporting Ctrl as held and the next plain click in the world still added to the selection.
	return ImGui::GetIO().KeyCtrl;
}

void UImGuiSystem::TrackGizmoTarget() {
	const AActor* GizmoTarget = nullptr;
	if (GetGizmoTarget(GetEditorPawn(GetWorld()), GizmoTarget) && GizmoTarget != TrackedGizmoTarget.Get()) {
		TrackedGizmoTarget = GizmoTarget;
		GizmoTargetChangedFrame = GFrameCounter;
	}
}

bool UImGuiSystem::IsGizmoClick() {
	// BP_CCPawn gets the mouse press a frame or two before ImGui reports the click: for a click on an object it has
	// already moved the gizmo onto it, so the gizmo is under the mouse either way. A click on the gizmo itself leaves
	// the gizmo on the same object, so a gizmo that just changed object means the click was on an object.
	constexpr uint64 ClickLagFrames = 3;
	TrackGizmoTarget();
	if (GFrameCounter - GizmoTargetChangedFrame <= ClickLagFrames) {
		return false;
	}
	return IsMouseOverGizmo(GetEditorPawn(GetWorld()));
}

void UImGuiSystem::DrawPlaceEditWindow(ULayoutEditorSystem& Layout) {
	if (!bShowPlaceEditWindow) {
		return;
	}
	if (bFocusPlaceEditWindow) {
		ImGui::SetNextWindowFocus();	// Its tab is the open one in the right-hand panel
		bFocusPlaceEditWindow = false;
	}
	if (!ImGui::Begin(PlaceEditWindowName, &bShowPlaceEditWindow)) {
		ImGui::End();
		return;
	}

	DrawBlockPalette(Layout);
	DrawSelectedBlockSection(Layout);
	// Deleted once the panel is drawn: deleting removes the point from the layout's list, which the sections still read
	AActor* PointToDelete = DrawCrowdPointsSection(Layout);

	ImGui::End();

	if (PointToDelete) {
		DeleteWithGizmo(Layout, PointToDelete);
	}
}

void UImGuiSystem::DrawBlockPalette(ULayoutEditorSystem& Layout) {
	const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();
	UModelImportSubsystem* ModelImport = GetWorld()->GetSubsystem<UModelImportSubsystem>();

	// Block tiles: pick a type, then left-click in the world to place it
	ImGuiTheme::Heading("Blocks & Environment");
	const float RightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
	bool bFirstTile = true;
	for (int32 TypeIndex = 0; TypeIndex < Types.Num(); ++TypeIndex) {
		// Level objects were already in the map and removed imported models are gone; crowd points have their own buttons
		const FLayoutObjectType& Type = Types[TypeIndex];
		if (!Layout.IsPlaceableType(TypeIndex) || Layout.IsWaypointType(TypeIndex) || Layout.IsSpawnerType(TypeIndex)) {
			continue;
		}

		// Tiles go side by side, wrapping onto the next line when one wouldn't fit the panel's width
		if (!bFirstTile && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + BlockTileSize <= RightEdge) {
			ImGui::SameLine();
		}
		bFirstTile = false;

		const bool bImported = ModelImport && ModelImport->IsImportedType(TypeIndex);
		const bool bActive = (PlacingTypeIndex == TypeIndex);
		ImGui::PushID(TypeIndex);
		// The type's preview picture once rendered (at most one per frame), its icon until then
		UTexture2D* Thumbnail = Thumbnails ? Thumbnails->FindOrRender(TypeIndex, Type) : nullptr;
		const bool bClicked = Thumbnail ? ImGuiTheme::ImageTile(Thumbnail, bActive, BlockTileSize) : ImGuiTheme::IconTile(GetTypeIcon(Layout, TypeIndex, bImported), bActive, BlockTileSize);
		if (bClicked) {
			// Clicking the active type again stops placing
			StartPlacing(Layout, bActive ? INDEX_NONE : TypeIndex);
		}
		ImGui::SetItemTooltip(bImported ? "%s\nRight-click to remove this model" : "%s", TCHAR_TO_UTF8(*Type.Name));

		// Imported models can be removed (right-click, then it asks first). The popup is opened outside the context
		// menu so it has the same ID as DrawRemoveModelPopup.
		bool bAskRemove = false;
		if (bImported && ImGui::BeginPopupContextItem("##ModelMenu")) {
			bAskRemove = ImGui::MenuItem("Remove model...");
			ImGui::EndPopup();
		}
		if (bAskRemove) {
			RemovingTypeIndex = TypeIndex;
			ImGui::OpenPopup("Remove model?");
		}
		if (bImported && RemovingTypeIndex == TypeIndex) {
			DrawRemoveModelPopup(Layout, *ModelImport);
		}
		ImGui::PopID();
	}

	// Size of the blocks about to be placed (only blocks made from a mesh can be sized)
	ImGui::BeginDisabled(!Layout.IsMeshType(PlacingTypeIndex));
	float PlacementValues[3] = { float(PlacementSize.Y), float(PlacementSize.X), float(PlacementSize.Z) };
	bool bPlacementEditFinished = false;
	if (ImGuiTheme::InputFloatRow("##PlacementSize", SizeLabels, PlacementValues, true, bPlacementEditFinished)) {
		PlacementSize = FVector(PlacementValues[1], PlacementValues[0], PlacementValues[2]).ComponentMax(FVector(ULayoutEditorSystem::MinBlockSize));
	}
	ImGui::EndDisabled();

	if (Types.IsValidIndex(PlacingTypeIndex)) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(ImGuiTheme::WarningColor, "Placing %s: click to place \xC2\xB7 Shift+click to place more \xC2\xB7 Esc to stop", TCHAR_TO_UTF8(*Types[PlacingTypeIndex].Name));
		ImGui::SameLine();
		if (ImGui::Button("Stop")) {
			StartPlacing(Layout, INDEX_NONE);
		}
	} else {
		ImGui::TextDisabled("Pick a block, then click in the world; Shift+click places more (3: place the last one again)");
	}

	// Imported models become new tiles above (and placing starts, see HandleModelImported).
	// They are kept in Saved/ImportedModels and are there again on the next start.
	if (ModelImport) {
		if (ImGui::Button(ICON_FA_FILE_IMPORT "  Import model...")) {
			FString Path;
			if (ModelImport->OpenFileDialog(Path)) {
				ModelImport->ImportModel(Path);
			}
		}
		ImGui::SameLine();
		ImGui::TextDisabled("(?)");
		// Not onto an ImGui window: ImGui takes the mouse there, so the drop doesn't reach the game
		ImGui::SetItemTooltip("A .gltf or .glb file. You can also drag one onto the 3D view.");

		if (!ModelImport->GetLastMessage().IsEmpty()) {
			// Wrapped: messages about several files or the cache can be longer than the panel is wide
			ImGui::PushStyleColor(ImGuiCol_Text, ModelImport->IsLastMessageError() ? ImGuiTheme::FailureColor : ImGuiTheme::SuccessColor);
			ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*ModelImport->GetLastMessage()));
			ImGui::PopStyleColor();
		}
	}
}

void UImGuiSystem::DrawSelectedBlockSection(const ULayoutEditorSystem& Layout) {
	// Anything selected that isn't a crowd point (those are edited under Crowd Points)
	AActor* Selected = GetPrimarySelection();
	const int32 SelectedIndex = Layout.FindObject(Selected);
	const int32 SelectedType = (SelectedIndex != INDEX_NONE) ? Layout.GetObjects()[SelectedIndex].TypeIndex : INDEX_NONE;
	const bool bBlock = SelectedIndex != INDEX_NONE && !Layout.IsWaypointType(SelectedType) && !Layout.IsSpawnerType(SelectedType);
	AActor* Block = bBlock ? Selected : nullptr;

	ImGui::Spacing();
	ImGuiTheme::Heading("Edit Selected Block");
	DrawSelectionName(Layout, Block, "Click a block in the world to edit it");
	ImGui::PushID("Block");
	DrawTransformEditor(Block);
	// Size and gate settings for one object only: they change only the gizmo's object, not the rest of a multi-selection
	if (SelectedActors.Num() == 1) {
		if (AStaticMeshActor* MeshBlock = Cast<AStaticMeshActor>(Block)) {
			DrawBlockSizeEditor(*MeshBlock);
		} else if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(Block)) {
			DrawSelectedGateSettings(*Gate);
		} else if (ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(Block)) {
			if (ACrowdEscalator* Escalator = Cast<ACrowdEscalator>(Zone)) {
				DrawSelectedEscalatorSettings(*Escalator);
			}
			DrawSelectedLaneZoneSettings(*Zone);
		} else if (ACrowdLift* Lift = Cast<ACrowdLift>(Block)) {
			DrawSelectedLiftSettings(*Lift);
		} else if (ADensityArea* DensityArea = Cast<ADensityArea>(Block)) {
			DrawSelectedDensityAreaSettings(*DensityArea);
		}
	} else if (Block) {
		ImGui::TextDisabled("Select one object to edit its size and settings.");
	}
	ImGui::PopID();
}

AActor* UImGuiSystem::DrawCrowdPointsSection(ULayoutEditorSystem& Layout) {
	// Crowd points: start points are spawners, end points are waypoints
	ImGui::Spacing();
	ImGuiTheme::Heading("Crowd Points");
	const int32 StartPointType = Layout.GetSpawnerType();
	const int32 EndPointType = Layout.GetWaypointType();
	const ImVec2 PointButtonSize((ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f, 38.f);
	ImGui::BeginDisabled(StartPointType == INDEX_NONE);
	if (ImGuiTheme::PinButton("##AddStartPoint", "Add Start Point", ImGuiTheme::StartPointColor, PointButtonSize, PlacingTypeIndex == StartPointType)) {
		StartPlacing(Layout, PlacingTypeIndex == StartPointType ? INDEX_NONE : StartPointType);
	}
	ImGui::SetItemTooltip("Places a spawner: its agents start there.\nClick, then left-click in the world.");
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(EndPointType == INDEX_NONE);
	if (ImGuiTheme::PinButton("##AddEndPoint", "Add End Point", ImGuiTheme::EndPointColor, PointButtonSize, PlacingTypeIndex == EndPointType)) {
		StartPlacing(Layout, PlacingTypeIndex == EndPointType ? INDEX_NONE : EndPointType);
	}
	ImGui::SetItemTooltip("Places a waypoint: spawner steps send agents to it.\nClick, then left-click in the world.");
	ImGui::EndDisabled();

	AActor* PointToDelete = DrawCrowdPointList(Layout);
	if (Layout.GetWaypointCount() == 0) {
		ImGui::TextColored(ImGuiTheme::WarningColor, "No end points: agents have nowhere to walk");
	}

	AActor* Selected = GetPrimarySelection();
	const int32 SelectedIndex = Layout.FindObject(Selected);
	const int32 SelectedType = (SelectedIndex != INDEX_NONE) ? Layout.GetObjects()[SelectedIndex].TypeIndex : INDEX_NONE;
	AActor* Point = (Layout.IsWaypointType(SelectedType) || Layout.IsSpawnerType(SelectedType)) ? Selected : nullptr;

	ImGui::Spacing();
	ImGuiTheme::Heading("Edit Selected Point");
	DrawSelectionName(Layout, Point, "Click a point in the list or the world to edit it");
	ImGui::PushID("Point");
	DrawTransformEditor(Point);
	ABaseWaypoint* SelectedPoint = Cast<ABaseWaypoint>(Point);
	if (SelectedPoint) {
		DrawSelectedPointSets(*SelectedPoint);
		DrawSelectedPointArrival(*SelectedPoint);
	} else {
		bTypingPointSets = false;	// No point selected: the next one selected shows its own sets, not leftover typing
	}
	if (ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Point)) {
		if (SelectedActors.Num() == 1) {
			DrawSelectedSpawnerSettings(Layout, *Spawner);
		} else {
			// Sets and arrival above go to every selected point; a spawner's settings and steps only to one
			ImGui::TextDisabled("Select one start point to edit its spawner settings and steps.");
		}
	}
	ImGui::PopID();
	return PointToDelete;
}

void UImGuiSystem::DrawSelectionName(const ULayoutEditorSystem& Layout, const AActor* Actor, const char* NothingSelectedHint) const {
	const int32 Index = Layout.FindObject(Actor);
	if (Index == INDEX_NONE) {
		ImGui::TextDisabled("%s", NothingSelectedHint);
		return;
	}
	const FTCHARToUTF8 Name(*Layout.GetObjectName(Layout.GetObjects()[Index]));
	if (SelectedActors.Num() > 1) {
		ImGui::TextDisabled("%s (and %d more selected, moved together)", Name.Get(), SelectedActors.Num() - 1);
	} else {
		ImGui::TextDisabled("%s", Name.Get());
	}
}

AActor* UImGuiSystem::DrawCrowdPointList(const ULayoutEditorSystem& Layout) {
	const TArray<FLayoutObject>& Objects = Layout.GetObjects();
	AActor* ActorToDelete = nullptr;

	// The box grows with the list up to about 12 rows, then scrolls
	ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGuiTheme::ListBackgroundColor);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.f, 10.f));
	ImGui::SetNextWindowSizeConstraints(ImVec2(0.f, 0.f), ImVec2(FLT_MAX, 12.f * ImGui::GetFrameHeightWithSpacing()));
	const bool bListVisible = ImGui::BeginChild("CrowdPoints", ImVec2(0.f, 0.f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
	ImGui::PopStyleVar();
	ImGui::PopStyleColor();

	if (bListVisible) {
		const float RowHeight = ImGui::GetFrameHeight();
		const float Spacing = ImGui::GetStyle().ItemSpacing.x;
		ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.f, 0.5f));

		for (int32 Group = 0; Group < 2; ++Group) {
			const bool bStartPoints = (Group == 0);
			auto IsInGroup = [&Layout, bStartPoints](const FLayoutObject& Object) {
				return bStartPoints ? Layout.IsSpawnerType(Object.TypeIndex) : Layout.IsWaypointType(Object.TypeIndex);
			};

			if (!bStartPoints) {
				ImGui::Separator();
			}
			const int32 Count = Algo::CountIf(Objects, IsInGroup);
			ImGui::Text("%s (%d)", bStartPoints ? "Start Points" : "End Points", Count);
			if (Count == 0) {
				ImGui::TextDisabled(bStartPoints ? "None yet: click Add Start Point" : "None yet: click Add End Point");
				continue;
			}

			for (int32 Row = 0; Row < Objects.Num(); ++Row) {
				const FLayoutObject& Object = Objects[Row];
				if (!IsInGroup(Object)) {
					continue;
				}
				AActor* Actor = Object.Actor;
				ImGui::PushID(Row);

				// Name with a pin before it; clicking it selects the point
				ImGui::AlignTextToFramePadding();
				ImGui::TextUnformatted(ICON_FA_LOCATION_DOT);
				ImGui::SameLine();
				// Start points have a third button: pause / continue spawning
				ASpawnerWaypoint* Spawner = Cast<ASpawnerWaypoint>(Actor);
				const int32 ButtonCount = Spawner ? 3 : 2;
				const float NameWidth = ImGui::GetContentRegionAvail().x - ButtonCount * (RowHeight + Spacing);
				if (ImGui::Selectable(TCHAR_TO_UTF8(*Layout.GetObjectName(Object)), IsSelected(Actor), ImGuiSelectableFlags_None, ImVec2(NameWidth, RowHeight))) {
					SelectFromList(Actor);
				}
				const ABaseWaypoint* Point = Cast<ABaseWaypoint>(Actor);
				if (Point && !Point->WaypointSets.IsEmpty()) {
					ImGui::SetItemTooltip("Sets: %s", TCHAR_TO_UTF8(*FString::Join(Point->WaypointSets, TEXT(", "))));
				}

				if (Spawner) {
					ImGui::SameLine();
					if (ImGuiTheme::SmallIconButton(Spawner->bSpawningPaused ? ICON_FA_PLAY : ICON_FA_PAUSE)) {
						Spawner->bSpawningPaused = !Spawner->bSpawningPaused;
					}
					ImGui::SetItemTooltip(Spawner->bSpawningPaused ? "Paused: click to continue spawning" : "Pause spawning");
				}

				ImGui::SameLine();
				if (ImGuiTheme::SmallIconButton(ICON_FA_PEN_TO_SQUARE)) {
					SelectWithGizmo(Actor);
				}
				ImGui::SetItemTooltip("Edit: select it, then move it with the gizmo or the boxes below");

				ImGui::SameLine();
				if (ImGuiTheme::SmallIconButton(ICON_FA_TRASH_CAN)) {
					ActorToDelete = Actor;
				}
				ImGui::SetItemTooltip("Delete");

				ImGui::PopID();
			}
		}

		ImGui::PopStyleVar();
	}
	ImGui::EndChild();
	return ActorToDelete;
}

void UImGuiSystem::DrawTransformEditor(AActor* Actor) {
	const FVector Location = Actor ? Actor->GetActorLocation() / 100.0 : FVector::ZeroVector;
	const FRotator Rotation = Actor ? Actor->GetActorRotation() : FRotator::ZeroRotator;
	float LocationValues[3] = { float(Location.X), float(Location.Y), float(Location.Z) };
	float RotationValues[3] = { float(Rotation.Roll), float(Rotation.Pitch), float(Rotation.Yaw) };
	bool bLocationEditFinished = false;
	bool bRotationEditFinished = false;

	// The boxes' IDs include the object: a box being typed into when another object is clicked in the world would
	// otherwise write its text into the newly selected one
	ImGui::PushID(Actor);
	ImGui::BeginDisabled(Actor == nullptr);
	ImGui::TextUnformatted("Position (m)");
	ImGuiTheme::InputFloatRow("##Position", AxisLabels, LocationValues, false, bLocationEditFinished);
	ImGui::TextUnformatted("Rotation");
	ImGuiTheme::InputFloatRow("##Rotation", AxisLabels, RotationValues, false, bRotationEditFinished);
	ImGui::EndDisabled();
	ImGui::PopID();

	// Applied when the box is left (or Enter), not on every key: typing 120 would move it to 1, then 12, then 120 m
	if (!Actor) {
		return;
	}
	if (bLocationEditFinished) {
		Actor->SetActorLocation(FVector(LocationValues[0], LocationValues[1], LocationValues[2]) * 100.0);
	}
	if (bRotationEditFinished) {
		// Pitch beyond +-90 reads back as another rotation (yaw and roll turned round), so keep it in range
		Actor->SetActorRotation(FRotator(FMath::Clamp(RotationValues[1], -90.f, 90.f), RotationValues[2], RotationValues[0]));
	}
	if (bLocationEditFinished || bRotationEditFinished) {
		MoveGizmoTo(Actor);
	}
}

void UImGuiSystem::DrawBlockSizeEditor(AStaticMeshActor& Block) {
	// Shown as the size seen in the world, in metres: width is Y, length X, height Z
	const FVector SizeMetres = ULayoutEditorSystem::GetBlockSize(Block);
	float Values[3] = { float(SizeMetres.Y), float(SizeMetres.X), float(SizeMetres.Z) };
	bool bEditFinished = false;
	ImGui::PushID(&Block);	// See DrawTransformEditor
	ImGuiTheme::InputFloatRow("##BlockSize", SizeLabels, Values, true, bEditFinished);
	ImGui::PopID();
	if (bEditFinished) {
		ULayoutEditorSystem::SetBlockSize(Block, FVector(Values[1], Values[0], Values[2]));
		MoveGizmoTo(&Block);
	}
}

void UImGuiSystem::StartPlacing(const ULayoutEditorSystem& Layout, int32 TypeIndex) {
	PlacingTypeIndex = TypeIndex;
	PlacementYaw = 0.f;
	// New blocks start at the type's own size; Width / Length / Height change it
	if (Layout.IsMeshType(TypeIndex)) {
		PlacementSize = Layout.GetDefaultSize(TypeIndex);
	}
}

FVector UImGuiSystem::GetPlacementSizeMultiplier(const ULayoutEditorSystem& Layout) const {
	if (!Layout.IsMeshType(PlacingTypeIndex)) {
		return FVector::OneVector;
	}
	return PlacementSize / Layout.GetDefaultSize(PlacingTypeIndex).ComponentMax(FVector(UE_KINDA_SMALL_NUMBER));
}

void UImGuiSystem::SelectFromList(AActor* Actor) {
	// Ctrl+click adds or removes it, a plain click selects only it
	if (IsCtrlDown()) {
		ToggleSelectWithGizmo(Actor);
	} else {
		SelectWithGizmo(Actor);
	}
}

void UImGuiSystem::DrawObjectsWindow(ULayoutEditorSystem& Layout) {
	if (!bShowObjectsWindow) {
		return;
	}
	// The object count is in the tab title; ### keeps the same window (and its docked place) when the count changes
	const TArray<FLayoutObject>& Objects = Layout.GetObjects();
	const FString Title = FString::Printf(TEXT("%s (%d)###%s"), UTF8_TO_TCHAR(ObjectsWindowName), Objects.Num(), UTF8_TO_TCHAR(ObjectsWindowName));
	if (!ImGui::Begin(TCHAR_TO_UTF8(*Title), &bShowObjectsWindow)) {
		ImGui::End();
		return;
	}

	// Deleted after the list is drawn so the array isn't changed while iterating it
	AActor* ActorToDelete = nullptr;
	bool bDeleteSelected = false;
	bool bDeleteAll = false;

	// Shows how many will go when more than one is selected; ### keeps the button's ID the same
	const FString DeleteSelectedLabel = SelectedActors.Num() > 1
		? FString::Printf(TEXT("Delete selected (%d)###DeleteSelected"), SelectedActors.Num())
		: FString(TEXT("Delete selected###DeleteSelected"));
	ImGui::BeginDisabled(SelectedActors.IsEmpty());
	bDeleteSelected = ImGui::Button(TCHAR_TO_UTF8(*DeleteSelectedLabel));
	ImGui::EndDisabled();

	ImGui::SameLine();
	// The map's own objects are only deleted one at a time, never all at once
	ImGui::BeginDisabled(Layout.GetPlacedObjectCount() == 0);
	bDeleteAll = ImGui::Button("Delete all placed");
	ImGui::EndDisabled();

	ImGui::SameLine();
	ImGui::TextDisabled("(?)");
	ImGui::SetItemTooltip("Click an object in the world or in this list to select it.\nCtrl+click (in the world or the list) to select several.\nDouble-click here, or F, moves the camera to the selected objects.\nThe Delete key removes the selected objects.\nThe selected object is edited in the Place / Edit panel.");

	// Search by name and a type filter: a floorplan can make thousands of walls
	const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();
	TArray<int32> ObjectCountPerType;
	ObjectCountPerType.SetNumZeroed(Types.Num());
	for (const FLayoutObject& Object : Objects) {
		if (ObjectCountPerType.IsValidIndex(Object.TypeIndex)) {
			++ObjectCountPerType[Object.TypeIndex];
		}
	}
	if (!ObjectCountPerType.IsValidIndex(ObjectFilterTypeIndex) || ObjectCountPerType[ObjectFilterTypeIndex] == 0) {
		ObjectFilterTypeIndex = INDEX_NONE;	// That type is gone (all deleted, or a removed model)
	}
	ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
	ImGui::InputTextWithHint("##ObjectSearch", ICON_FA_MAGNIFYING_GLASS "  Search by name", ObjectSearchBuffer, UE_ARRAY_COUNT(ObjectSearchBuffer));
	ImGui::SameLine();
	ImGui::SetNextItemWidth(-FLT_MIN);
	const FTCHARToUTF8 TypePreview(ObjectFilterTypeIndex == INDEX_NONE ? TEXT("All types") : *EscapeLabel(Types[ObjectFilterTypeIndex].Name));
	if (ImGui::BeginCombo("##ObjectType", TypePreview.Get())) {
		if (ImGui::Selectable("All types", ObjectFilterTypeIndex == INDEX_NONE)) {
			ObjectFilterTypeIndex = INDEX_NONE;
		}
		for (int32 TypeIndex = 0; TypeIndex < Types.Num(); ++TypeIndex) {
			if (ObjectCountPerType[TypeIndex] == 0) {
				continue;
			}
			ImGui::PushID(TypeIndex);
			const FString Label = FString::Printf(TEXT("%s (%d)"), *EscapeLabel(Types[TypeIndex].Name), ObjectCountPerType[TypeIndex]);
			if (ImGui::Selectable(TCHAR_TO_UTF8(*Label), ObjectFilterTypeIndex == TypeIndex)) {
				ObjectFilterTypeIndex = TypeIndex;
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	const FString SearchText = FString(UTF8_TO_TCHAR(ObjectSearchBuffer)).TrimStartAndEnd();
	TArray<int32> ShownObjectIndices;
	ShownObjectIndices.Reserve(Objects.Num());
	for (int32 ObjectIndex = 0; ObjectIndex < Objects.Num(); ++ObjectIndex) {
		const FLayoutObject& Object = Objects[ObjectIndex];
		const bool bTypeShown = ObjectFilterTypeIndex == INDEX_NONE || Object.TypeIndex == ObjectFilterTypeIndex;
		if (bTypeShown && (SearchText.IsEmpty() || Layout.GetObjectName(Object).Contains(SearchText))) {
			ShownObjectIndices.Add(ObjectIndex);
		}
	}
	if (ShownObjectIndices.IsEmpty() && !Objects.IsEmpty()) {
		ImGui::TextDisabled("No object matches");
	}

	// The table fills the rest of the panel, so it grows when the panel is made taller
	const float TableHeight = FMath::Max(ImGui::GetContentRegionAvail().y, 5.f * ImGui::GetTextLineHeightWithSpacing());
	if (ImGui::BeginTable("ObjectTable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.f, TableHeight))) {
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableSetupColumn("Name");
		ImGui::TableSetupColumn("Location (m)");
		ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableHeadersRow();

		// Only the visible rows are drawn, so this stays fast with thousands of objects
		ImGuiListClipper Clipper;
		Clipper.Begin(ShownObjectIndices.Num());
		while (Clipper.Step()) {
			for (int32 Row = Clipper.DisplayStart; Row < Clipper.DisplayEnd; ++Row) {
				const int32 ObjectIndex = ShownObjectIndices[Row];
				const FLayoutObject& Object = Objects[ObjectIndex];
				AActor* Actor = Object.Actor;

				ImGui::PushID(ObjectIndex);
				ImGui::TableNextRow();

				ImGui::TableNextColumn();
				if (ImGui::Selectable(TCHAR_TO_UTF8(*Layout.GetObjectName(Object)), IsSelected(Actor), ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
					SelectFromList(Actor);
				}
				if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
					FocusCameraOnSelection();
				}

				ImGui::TableNextColumn();
				if (IsValid(Actor)) {
					const FVector LocationMetres = Actor->GetActorLocation() / 100.0;
					ImGui::Text("%.1f, %.1f, %.1f", LocationMetres.X, LocationMetres.Y, LocationMetres.Z);
				}

				ImGui::TableNextColumn();
				if (ImGui::SmallButton("Delete")) {
					ActorToDelete = Actor;
				}

				ImGui::PopID();
			}
		}

		ImGui::EndTable();
	}

	DrawThroughputSection(Layout);

	ImGui::End();

	if (bDeleteAll) {
		DeleteAllWithGizmo(Layout);
	} else if (bDeleteSelected) {
		DeleteSelectedWithGizmo(Layout);
	} else if (ActorToDelete) {
		DeleteWithGizmo(Layout, ActorToDelete);
	}
}

void UImGuiSystem::DrawSelectedGateSettings(AThroughputTrigger& Gate) {
	ImGuiTheme::SeparatorHeading("Throughput gate");

	ImGui::Text("%d people  (%.1f per min)", Gate.GetCount(), Gate.GetFlowRate());
	ImGui::SameLine();
	if (ImGui::SmallButton("Reset count")) {
		Gate.ResetCounts();
	}

	// Shown as the size seen in the world (plane size times the gizmo's scale), in metres
	const FVector Scale = Gate.GetActorScale3D().GetAbs().ComponentMax(FVector(UE_KINDA_SMALL_NUMBER));
	float SizeMetres[2] = { float(Gate.PlaneSize.X * Scale.Y / 100.0), float(Gate.PlaneSize.Y * Scale.Z / 100.0) };
	const double OldHeight = Gate.PlaneSize.Y * Scale.Z;
	if (ImGui::DragFloat2("Width, height", SizeMetres, 0.05f, 0.5f, 50.f, "%.2f m", ImGuiSliderFlags_AlwaysClamp)) {
		Gate.SetPlaneSize(FVector2D(SizeMetres[0] * 100.0 / Scale.Y, SizeMetres[1] * 100.0 / Scale.Z));
		// The plane is centred on the actor: keep its bottom edge on the floor when the height changes
		const double NewHeight = Gate.PlaneSize.Y * Scale.Z;
		Gate.AddActorWorldOffset(Gate.GetActorUpVector() * (0.5 * (NewHeight - OldHeight)));
	}
	if (ImGui::IsItemDeactivatedAfterEdit()) {
		MoveGizmoTo(&Gate);	// Moves the gizmo to the gate's new centre
	}
	ImGui::SetItemTooltip("Make it cover the whole opening. Agents walking past its edges aren't counted.");

	if (ImGui::Button("Flip direction")) {
		// Only agents walking along the arrow are counted; turning the gate round counts the other way
		Gate.AddActorWorldRotation(FRotator(0.0, 180.0, 0.0));
		MoveGizmoTo(&Gate);
	}
	ImGui::SameLine();
	ImGui::TextDisabled("(?)");
	ImGui::SetItemTooltip("Counts agents walking through it along the arrow only.\nTo count both directions, place a second gate with the arrow the other way.");
	ImGui::Separator();
}

void UImGuiSystem::DrawSelectedEscalatorSettings(ACrowdEscalator& Escalator) {
	ImGuiTheme::SeparatorHeading("Escalator");
	int32 Down = Escalator.bRunsDown ? 1 : 0;
	static const char* const DirectionNames[] = { "Up", "Down" };
	if (ImGui::Combo("Runs", &Down, DirectionNames, UE_ARRAY_COUNT(DirectionNames))) {
		Escalator.SetRunsDown(Down != 0);
	}
	ImGui::SetItemTooltip("Up: from its foot to its top (along the arrow). Down: the other way.\n"
		"Size it with scale mode (R): X is its run, Y its width, Z its rise, in metres; it grows from its foot, and the ramp\n"
		"and its lanes follow. Line its landings up with the floors (the top one over the upper floor's edge).");
	ImGui::TextDisabled("At least %.2f m wide for its lanes", Escalator.GetMinWidth() / 100.f);
	ImGui::SetItemTooltip("Narrower, it's put back to this. More lanes need more width.");
}

void UImGuiSystem::DrawSelectedLiftSettings(ACrowdLift& Lift) {
	ImGuiTheme::SeparatorHeading("Lift");
	int32 Stops = Lift.StopCount;
	if (ImGui::InputInt("Floors", &Stops)) Lift.SetStops(Stops, Lift.StopSpacingMetres);
	ImGui::SetItemTooltip("How many floors the lift serves (%d to %d), the first on the floor it stands on.", ACrowdLift::MinStops, ACrowdLift::MaxStops);
	float Spacing = Lift.StopSpacingMetres;
	if (ImGui::DragFloat("Floor spacing", &Spacing, 0.05f, ACrowdLift::MinSpacingMetres, ACrowdLift::MaxSpacingMetres, "%.2f m", ImGuiSliderFlags_AlwaysClamp)) Lift.SetStops(Lift.StopCount, Spacing);
	ImGui::SetItemTooltip("How far apart its floors are.");
	float Speed = Lift.SpeedMetresPerSecond;
	if (ImGui::DragFloat("Speed", &Speed, 0.05f, ACrowdLift::MinSpeedMetresPerSecond, ACrowdLift::MaxSpeedMetresPerSecond, "%.2f m/s", ImGuiSliderFlags_AlwaysClamp)) Lift.SetSpeed(Speed);
	ImGui::SetItemTooltip("How fast the cabin travels between floors.");
	// Which end each floor's door is at: a lift through to the other side takes people in at one floor and out at another on opposite sides, so a floor's lobby
	// can face open ground instead of the wall of the floor above
	for (int32 Stop{}; Stop < Lift.StopCount; ++Stop) {
		bool bRear = Lift.HasRearDoor(Stop);
		char Label[48];
		FCStringAnsi::Snprintf(Label, sizeof(Label), "Floor %d: door on the back", Stop + 1);
		if (ImGui::Checkbox(Label, &bRear)) Lift.SetRearDoor(Stop, bRear);
		ImGui::SetItemTooltip("Which end of the cabin this floor's door is at: ticked, the back (the -X end); not, the front (the +X end, the arrow).\n"
			"A different end at different floors makes the cabin a lift through to the other side.");
	}
	ImGui::TextDisabled("The cabin holds %d people", Lift.GetCapacity());
	ImGui::SetItemTooltip("From its floor area (scale mode, R: X is its length, Y its width, in metres; the door is on the +X end).");
	ImGui::TextDisabled("Put an upper floor flush against each lobby");
	ImGui::SetItemTooltip("At every floor above the first the lift builds a pad of floor in front of its door (the arrow). Place the\n"
		"upper floor so it starts where the pad ends: a pad on its own is too small for the navmesh to keep reliably.");
}

void UImGuiSystem::DrawSelectedLaneZoneSettings(ACrowdLaneZone& Zone) {
	ImGuiTheme::SeparatorHeading("Lane zone");
	// A zone whose flow is part of what it is (an escalator: one-way, up or down its ramp) doesn't offer it, nor turning it
	// round (that would turn its ramp round too)
	const bool bFlowFixed = Zone.IsFlowFixed();

	int32 Flow = int32(Zone.Flow);
	float BeltSpeed = Zone.BeltSpeed;
	float MaxHold = Zone.MaxHoldSeconds;
	bool bMandatory = Zone.bFlowMandatory;
	bool bChanged = false;

	// In ECrowdLaneFlow's order (the index is the value)
	static const char* const FlowNames[] = { "Two-way", "One-way", "Alternating" };
	static_assert(UE_ARRAY_COUNT(FlowNames) == int32(ECrowdLaneFlow::Alternating) + 1, "A name for each ECrowdLaneFlow, in its order");
	if (!bFlowFixed) {
		bChanged |= ImGui::Combo("Flow", &Flow, FlowNames, UE_ARRAY_COUNT(FlowNames));
		ImGui::SetItemTooltip(
			"Two-way: lanes both ways, keeping left.\n"
			"One-way: every lane along the arrow; agents going the other way find another route, or wait.\n"
			"Alternating: one way at a time, like a gantry. It switches once it has emptied.");
	}
	const ECrowdLaneFlow Chosen = ECrowdLaneFlow(Flow);
	if (CrowdZoneFlow::CanTurn(Chosen)) {
		bChanged |= ImGui::DragFloat("Hold before switching", &MaxHold, 0.5f, ACrowdLaneZone::MinHoldLimit, ACrowdLaneZone::MaxHoldLimit, "%.0f s", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SetItemTooltip("Once agents wait for the other way, it lets new agents in its current way for this long, then empties and switches.");
	}
	// Lines of traffic: 0 for as many as fit its width; what it gets is shown when that's not what's typed
	int32 Lanes = Zone.LaneCount;
	if (ImGui::InputInt("Lanes", &Lanes)) Zone.SetLaneCount(Lanes);
	ImGui::SetItemTooltip("How many lines of traffic it has. 0: as many as fit its width.\n"
		"More or fewer share its width, up to as many as fit (a two-way zone has at least one each way).");
	const int32 Effective = Zone.GetEffectiveLaneCount();
	if (Zone.LaneCount == 0 || Effective != Zone.LaneCount) {
		ImGui::SameLine();
		// Fewer than typed fit, or a two-way zone gets at least one each way
		ImGui::TextDisabled(Zone.LaneCount == 0 ? "(auto: %d)" : "(gets: %d)", Effective);
	}

	if (CrowdZoneFlow::IsDirectional(Chosen)) {
		bChanged |= ImGui::Checkbox("Flow mandatory", &bMandatory);
		ImGui::SetItemTooltip(
			"On: nobody goes against the flow (a gantry).\n"
			"Off: agents with some Defiance (personality) may walk against it rather than go a long way round or wait\n"
			"(a corridor, an escalator someone runs up).");
	}

	bChanged |= ImGui::DragFloat("Belt speed", &BeltSpeed, 0.05f, 0.f, ACrowdLaneZone::MaxBeltSpeedLimit, "%.2f m/s", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip(
		"Escalator or travelator: agents in the zone are carried along the lane they're on at this speed, on top of their\n"
		"walking (walking against it slows them by as much). 0 for an ordinary corridor.%s",
		bFlowFixed ? "" : "\nAn Escalator object comes with its own ramp; a zone of your own can be tilted onto one (rotate mode, R).");
	if (bChanged) {
		Zone.SetSettings(ECrowdLaneFlow(Flow), bMandatory, BeltSpeed, MaxHold);
	}

	// How many agents may be in it at once (a gantry: 1); 0 for no limit
	int32 MaxInside = Zone.MaxAgentsInside;
	if (ImGui::InputInt("Max inside", &MaxInside)) Zone.SetMaxAgentsInside(MaxInside);
	ImGui::SetItemTooltip("How many agents may be in the zone at a time (a gantry: 1).\n"
		"Agents going in queue in single file before its mouth while it's full; the one at the front goes in next.\n"
		"0: no limit.");
	if (Zone.MaxAgentsInside == 0) {
		ImGui::SameLine();
		ImGui::TextDisabled("(no limit)");
	}

	if (CrowdZoneFlow::IsDirectional(Chosen) && !bFlowFixed) {
		if (ImGui::Button("Flip direction")) {
			// The lanes go along the arrow: turning the zone round turns them. About its own up axis, so a zone tilted onto
			// an escalator stays on the ramp (a world turn would mirror the slope)
			Zone.AddActorLocalRotation(FRotator(0.0, 180.0, 0.0));
			MoveGizmoTo(&Zone);
		}
		ImGui::SameLine();
		ImGui::TextDisabled(CrowdZoneFlow::CanTurn(Chosen) ? "(starts along the arrow)" : "(along the arrow)");
	}
	ImGui::Separator();
}

void UImGuiSystem::DrawSelectedSpawnerSettings(const ULayoutEditorSystem& Layout, ASpawnerWaypoint& Spawner) {
	ImGuiTheme::SeparatorHeading("Spawner");

	ImGui::Text("%s: %d agents", TCHAR_TO_UTF8(*Spawner.GetWaypointName()), Spawner.GetAgentCount());
	ImGui::SetItemTooltip("Steps of other spawners can send their agents here, by this name.");

	// Only this spawner: the others keep spawning. Agents already out keep walking
	if (ImGui::Button(Spawner.bSpawningPaused ? ICON_FA_PLAY "  Continue spawning" : ICON_FA_PAUSE "  Pause spawning")) {
		Spawner.bSpawningPaused = !Spawner.bSpawningPaused;
	}
	ImGui::SetItemTooltip("Only this spawner: the others keep spawning, and agents already out keep walking.\nRun / Pause under the 3D view pauses everything.");
	if (Spawner.bSpawningPaused) {
		ImGui::SameLine();
		ImGui::TextColored(ImGuiTheme::WarningColor, "Paused");
	}

	ImGui::DragInt("Agents per batch", &Spawner.batchCount, 0.2f, 1, ASpawnerWaypoint::MaxBatchCount, "%d", ImGuiSliderFlags_AlwaysClamp);
	ImGui::DragFloat("Batch every", &Spawner.spawnDelay, 0.1f, ASpawnerWaypoint::MinEditableSpawnDelay, ASpawnerWaypoint::MaxEditableSpawnDelay, "%.1f s", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip("Seconds between batches.");

	// Each agent rolls its own traits and speed from the profile when it spawns (ASpawnerWaypoint::SpawnAgent). Mixed: each agent first picks a profile by the
	// percentages below (ASpawnerWaypoint::PickPersonality)
	// The shared personalities (Edit > Personalities...)
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(GetWorld());
	const TArray<UCrowdPersonalityProfile*> Profiles = Library ? Library->GetAll() : TArray<UCrowdPersonalityProfile*>();
	const UCrowdPersonalityProfile* Current = Spawner.personality;
	const bool bMixed = !Spawner.personalityMix.IsEmpty();
	const FString Preview = bMixed ? TEXT("Mixed") : (Current ? Current->GetDisplayName() : FString(TEXT("None")));
	if (ImGui::BeginCombo("Personality", TCHAR_TO_UTF8(*Preview))) {
		if (ImGui::Selectable("None", !bMixed && !Current)) {
			Spawner.personality = nullptr;
			Spawner.personalityMix.Reset();
		}
		SetPersonalityTooltip(nullptr);
		// Mixed needs profiles to mix (and is shown as picked only once the mix has entries)
		ImGui::BeginDisabled(Profiles.IsEmpty());
		if (ImGui::Selectable("Mixed", bMixed) && !bMixed) {
			// Every profile in the mix: the one it had at 100, else all equal. The single profile is given up only once the mix exists
			TArray<FPersonalityMixEntry> Mix;
			for (UCrowdPersonalityProfile* Profile : Profiles) {
				if (!Profile) continue;
				FPersonalityMixEntry& Entry = Mix.AddDefaulted_GetRef();
				Entry.Profile = Profile;
				Entry.Weight = Current ? (Profile == Current ? 100.f : 0.f) : 100.f / FMath::Max(1, Profiles.Num());
			}
			// A profile that isn't in the list (a PP_* asset held instead of a copy) still keeps its share
			if (Current && !Mix.ContainsByPredicate([Current](const FPersonalityMixEntry& Entry) { return Entry.Profile == Current; })) {
				FPersonalityMixEntry& Entry = Mix.AddDefaulted_GetRef();
				Entry.Profile = Spawner.personality;
				Entry.Weight = 100.f;
			}
			if (!Mix.IsEmpty()) {
				Spawner.personalityMix = MoveTemp(Mix);
				Spawner.personality = nullptr;
			}
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("A mix of personalities: set what share of the crowd each one is (weights, relative to each other).");
		for (UCrowdPersonalityProfile* Profile : Profiles) {
			if (!Profile) {
				continue;
			}
			ImGui::PushID(Profile);	// Two profiles may have the same name
			if (ImGui::Selectable(TCHAR_TO_UTF8(*Profile->GetDisplayName()), !bMixed && Profile == Current)) {
				Spawner.personality = Profile;
				Spawner.personalityMix.Reset();
			}
			SetPersonalityTooltip(Profile);
			ImGui::PopID();
		}
		ImGui::Separator();
		if (ImGui::Selectable(ICON_FA_PEN "  Edit...")) {
			OpenPersonalitiesWindow(Spawner.personality);
		}
		ImGui::SetItemTooltip("Opens Edit > Personalities... on this one: change its values, or make new personalities.");
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("What kind of passengers it spawns: their walking speed, personal space and habits.\nApplies to agents spawned after the change.");
	if (bMixed) {
		const TArray<float, TInlineAllocator<16>> Weights{ CrowdPersonalityMix::WeightsOf(Spawner.personalityMix) };
		const float Total = CrowdPersonalityMix::Total(Weights);
		ImGui::Indent();
		for (int32 Index = 0; Index < Spawner.personalityMix.Num(); ++Index) {
			FPersonalityMixEntry& Entry = Spawner.personalityMix[Index];
			if (!Entry.Profile) continue;
			ImGui::PushID(Index);
			ImGui::SetNextItemWidth(110.f);
			ImGui::DragFloat("##Weight", &Entry.Weight, 0.5f, 0.f, 100.f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
			ImGui::SetItemTooltip("Weight. The share of the crowd is this over the sum of all the weights, so they need not add up to 100. 0: none of this one.");
			ImGui::SameLine();
			ImGui::Text("%s  %.0f%%", TCHAR_TO_UTF8(*Entry.Profile->GetDisplayName()), CrowdPersonalityMix::ShareOf(Weights, Index) * 100.f);
			ImGui::PopID();
		}
		if (Total <= 0.f) {
			ImGui::TextColored(ImGuiTheme::WarningColor, "All weights are 0: the mix is not used");
		}
		ImGui::Unindent();
	}

	// Spawn area side by side like Position: X is along the spawner's arrow (spawnLength), Y across it (spawnWidth)
	ImGui::TextUnformatted("Spawn area (m)");
	ImGui::SetItemTooltip("Agents of a batch start at random spots in this area.\nX: along the spawner's arrow. Y: across it. Both before the spawner's scale.");
	float SpawnSizes[2] = { Spawner.spawnLength, Spawner.spawnWidth };
	// The Blueprint draws the area on the floor; while paused it only redraws when asked
	if (DragAreaSize("##SpawnArea", SpawnSizes, ASpawnerWaypoint::MaxSpawnAreaSize) != INDEX_NONE) {
		Spawner.spawnLength = SpawnSizes[0];
		Spawner.spawnWidth = SpawnSizes[1];
		Spawner.UpdateSpawnAreaDisplay();
	}

	// Every waypoint and spawner in the layout a walk can go to, by the name steps target them by. Not this spawner:
	// its agents start on it, so they would already be there.
	TArray<const ABaseWaypoint*> Targets;
	for (const FLayoutObject& Object : Layout.GetObjects()) {
		const ABaseWaypoint* Target = Cast<ABaseWaypoint>(Object.Actor);
		if (IsValid(Target) && Target != &Spawner && !Target->GetWaypointName().IsEmpty()) {
			Targets.Add(Target);
		}
	}
	// This spawner's own sets count: at runtime its agents can pick it too
	const TArray<FStepTargetSet> Sets = FindStepTargetSets(Layout);
	const UWaypointHandlerSubsystem* Waypoints = GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>();

	ImGui::TextUnformatted("Steps");
	ImGui::SameLine();
	ImGui::TextDisabled("(?)");
	ImGui::SetItemTooltip("What each agent does, in order.\nChanges apply to agents spawned after them; agents already walking keep their steps.");

	TArray<FControllerEntry>& Steps = Spawner.controllers;
	int32 StepToRemove = INDEX_NONE;
	int32 StepToMoveUp = INDEX_NONE;
	for (int32 StepIndex = 0; StepIndex < Steps.Num(); ++StepIndex) {
		switch (DrawSpawnerStep(StepIndex, Steps[StepIndex], Targets, Sets, Waypoints)) {
		case ESpawnerStepAction::MoveUp: StepToMoveUp = StepIndex; break;
		case ESpawnerStepAction::Remove: StepToRemove = StepIndex; break;
		default: break;
		}
	}

	if (StepToRemove != INDEX_NONE) {
		Steps.RemoveAt(StepToRemove);
	} else if (StepToMoveUp != INDEX_NONE) {
		Steps.Swap(StepToMoveUp, StepToMoveUp - 1);
	}

	if (ImGui::Button("Add step")) {
		Spawner.AddWalkStep();
	}

	if (Steps.IsEmpty()) {
		ImGui::TextColored(ImGuiTheme::WarningColor, "No steps: it spawns no agents");
	} else if (!Steps.Last().IsStep<FControllerEndFragment>()) {
		ImGui::TextDisabled("Agents despawn after the last step");
	}
	ImGui::Separator();
}

void UImGuiSystem::DrawSelectedPointSets(const ABaseWaypoint& Point) {
	// The box shows and edits only the sets every selected point is in (ABaseWaypoint::SetSharedSets), so each keeps its other sets
	TArray<ABaseWaypoint*> Points;
	for (const TWeakObjectPtr<AActor>& Selected : SelectedActors) {
		ABaseWaypoint* SelectedPoint = Cast<ABaseWaypoint>(Selected.Get());
		if (SelectedPoint) {
			Points.Add(SelectedPoint);
		}
	}
	// Names are unique, so only a point selected on its own has a Name box
	if (Points.Num() == 1) {
		DrawSelectedPointName(*Points[0]);
	} else {
		bTypingPointName = false;
	}
	const TArray<FString> Shared = ABaseWaypoint::FindSharedSets(Points);
	const bool bSomeHaveOtherSets = Points.ContainsByPredicate([&Shared](const ABaseWaypoint* SelectedPoint) {
		return SelectedPoint->WaypointSets.Num() > Shared.Num();
	});

	// A list the box can't hold whole isn't editable here: the names cut off would count as removed
	const FTCHARToUTF8 SharedText(*FString::Join(Shared, TEXT(", ")));
	if (SharedText.Length() >= UE_ARRAY_COUNT(PointSetsBuffer)) {
		ImGui::TextColored(ImGuiTheme::WarningColor, "Sets: too many to edit here (%d)", Shared.Num());
		bTypingPointSets = false;
		return;
	}

	// Shows the sets unless they're being typed in, so a new selection or an undo shows up
	if (!bTypingPointSets) {
		FCStringAnsi::Strncpy(PointSetsBuffer, SharedText.Get(), UE_ARRAY_COUNT(PointSetsBuffer));
	}
	// Applied below when the typing ends (Enter or a click elsewhere), so half-typed names don't make sets. The selection is
	// still the one typed for: world clicks are handled after the panels, and the point list selects on mouse release.
	// The per-point ID, like DrawTransformEditor's, is only a backstop: if the selection changed anyway the edit is dropped
	ImGui::TextUnformatted("Sets");	// Label above, box below at full width
	ImGui::PushID(&Point);
	ImGui::SetNextItemWidth(-FLT_MIN);
	ImGui::InputTextWithHint("##Sets", bSomeHaveOtherSets ? "(no set in common: a name typed is added to all)" : "e.g. Gantry", PointSetsBuffer, UE_ARRAY_COUNT(PointSetsBuffer));
	ImGui::PopID();
	bTypingPointSets = ImGui::IsItemActive();
	ImGui::SetItemTooltip("Group names, separated by commas.");

	if (ImGui::IsItemDeactivatedAfterEdit()) {
		TArray<FString> Typed;
		FString(UTF8_TO_TCHAR(PointSetsBuffer)).ParseIntoArray(Typed, TEXT(","));
		ABaseWaypoint::SetSharedSets(Points, Typed);
	}
}

void UImGuiSystem::DrawSelectedPointName(ABaseWaypoint& Point) {
	// Shows the name unless it is being typed in, so a new selection or an undo shows up. Filled again for another point
	// even mid-typing: the text typed was for the one before
	if (!bTypingPointName || PointNameBufferFor.Get() != &Point) {
		const FTCHARToUTF8 NameText(*Point.GetWaypointName());
		FCStringAnsi::Strncpy(PointNameBuffer, NameText.Get(), UE_ARRAY_COUNT(PointNameBuffer));
		PointNameBufferFor = &Point;
	}
	// Applied when the typing ends (Enter or a click elsewhere), as the Sets box, so steps aren't retargeted per letter
	ImGui::TextUnformatted("Name");
	ImGui::PushID(&Point);
	ImGui::SetNextItemWidth(-FLT_MIN);
	ImGui::InputText("##Name", PointNameBuffer, UE_ARRAY_COUNT(PointNameBuffer));
	ImGui::PopID();
	bTypingPointName = ImGui::IsItemActive();
	ImGui::SetItemTooltip("Spawner steps go to points by name; renaming updates them.");
	if (bTypingPointName) {
		PointNameError.Reset();	// Typing again: the last refusal no longer applies
	}

	if (ImGui::IsItemDeactivatedAfterEdit()) {
		// The point and every spawner whose steps go to it by name change together, as one undo step
		FString Error;
		if (!LayoutWaypointNames::RenameWaypoint(Point, UTF8_TO_TCHAR(PointNameBuffer), &Error)) {
			PointNameError = Error;	// Empty, or another point of its kind has it: nothing changed
			PointNameErrorFor = &Point;
		}
	}
	if (!PointNameError.IsEmpty() && PointNameErrorFor.Get() == &Point) {
		ImGui::TextColored(ImGuiTheme::FailureColor, "%s", TCHAR_TO_UTF8(*PointNameError));
	}
}

void UImGuiSystem::DrawSelectedPointArrival(ABaseWaypoint& Point) {
	// Shows the primary point's values. Only the value changed goes to every selected point (undo watches the selection),
	// so each keeps its own other values, like the Sets box
	float AreaSizes[2] = { Point.despawnLength, Point.despawnWidth };
	float Tolerance = Point.arrivalTolerance;

	ImGui::PushID(&Point);	// See DrawTransformEditor
	ImGui::TextUnformatted("Arrival area (m)");
	ImGui::SetItemTooltip("Each agent walking here picks its own random spot in this area, and despawns there\nif it's its last step, so a crowd spreads out instead of piling onto one point.\nX: along the point's forward. Y: across it. Not scaled with the point.\nDrawn on the floor while selected.");
	const int32 ChangedSize = DragAreaSize("##ArrivalArea", AreaSizes, ABaseWaypoint::MaxArrivalAreaSize);
	const bool bToleranceChanged = ImGui::DragFloat("Arrival tolerance", &Tolerance, 0.01f, ABaseWaypoint::MinArrivalTolerance, ABaseWaypoint::MaxArrivalTolerance, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip("How close to its own spot an agent must get to have arrived\n(the small circle on the floor shows its size).\nAgents already walking here go by the new value too.");
	ImGui::PopID();

	if (ChangedSize == INDEX_NONE && !bToleranceChanged) {
		return;
	}
	for (const TWeakObjectPtr<AActor>& Selected : SelectedActors) {
		ABaseWaypoint* SelectedPoint = Cast<ABaseWaypoint>(Selected.Get());
		if (!SelectedPoint) {
			continue;
		}
		if (ChangedSize == 0) {
			SelectedPoint->SetArrivalArea(AreaSizes[0], SelectedPoint->despawnWidth);
		} else if (ChangedSize == 1) {
			SelectedPoint->SetArrivalArea(SelectedPoint->despawnLength, AreaSizes[1]);
		}
		if (bToleranceChanged) {
			SelectedPoint->SetArrivalTolerance(Tolerance);
		}
	}
}

void UImGuiSystem::DrawPerformanceWindow() {
	if (!bShowPerformanceWindow) {
		return;
	}

	if (bPlacePerformanceWindow) {
		ImGui::SetNextWindowDockID(0);	// Undocked
		ImGui::SetNextWindowPos(ImGui::GetMainViewport()->WorkPos);
		ImGui::SetNextWindowSize(ImVec2(250.f, 60.f));
		bPlacePerformanceWindow = false;
	}
	if (!ImGui::Begin(PerformanceWindowName, &bShowPerformanceWindow)) {
		ImGui::End();
		return;
	}

	// ImGui's frame rate is averaged over the last 60 frames, so it doesn't flicker
	const float Framerate = ImGui::GetIO().Framerate;
	ImGui::Text("%.0f FPS", Framerate);
	ImGui::SameLine();
	ImGui::TextDisabled("(%.1f ms per frame)", Framerate > 0.f ? 1000.f / Framerate : 0.f);

	ImGui::End();
}

void UImGuiSystem::DrawConfirmPopup() {
	if (!PendingConfirm.IsSet()) {
		return;
	}
	if (bOpenConfirmPopup) {
		ImGui::OpenPopup(ConfirmPopupId);
		bOpenConfirmPopup = false;
	}

	bool bConfirmed = false;
	bool bClosed = false;
	const FString PopupName = PendingConfirm->Title + UTF8_TO_TCHAR(ConfirmPopupId);
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	if (ImGui::BeginPopupModal(TCHAR_TO_UTF8(*PopupName), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextUnformatted(TCHAR_TO_UTF8(*PendingConfirm->Text));
		ImGui::Spacing();
		if (PendingConfirm->bOfferSave) {
			// Saves first and goes on only if that worked: a layout with no name yet opens Save / Load to ask for one
			if (ImGuiTheme::AccentButton(TCHAR_TO_UTF8(*FString::Printf(TEXT("Save and %s"), *PendingConfirm->ConfirmLabel.ToLower())))) {
				if (ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>()) {
					SaveOrAskForName(*Layout);
				}
				if (HasUnsavedChanges()) {
					bClosed = true;	// Not saved: the top bar or Save / Load says why
				} else {
					bConfirmed = true;
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Don't save")) {
				bConfirmed = true;
			}
		} else if (ImGuiTheme::AccentButton(TCHAR_TO_UTF8(*PendingConfirm->ConfirmLabel))) {
			bConfirmed = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) {
			bClosed = true;
		}
		if (!ConfirmError.IsEmpty()) {
			ImGui::TextColored(ImGuiTheme::FailureColor, "%s", TCHAR_TO_UTF8(*ConfirmError));
		}

		// Stays open with the reason if it failed (e.g. a project whose .ccproj was changed or removed)
		if (bConfirmed) {
			ConfirmError.Reset();
			bClosed = PendingConfirm->OnConfirm(ConfirmError) || ConfirmError.IsEmpty();
		}
		if (bClosed) {
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	} else if (!bOpenConfirmPopup) {
		bClosed = true;	// Not open any more (e.g. closed by another popup)
	}
	if (bClosed) {
		PendingConfirm.Reset();
		ConfirmError.Reset();
	}
}

void UImGuiSystem::DrawProjectPopups() {
	UProjectSystem* Projects = GetProjectSystem();
	if (!Projects) {
		return;
	}

	// File > New Project...: a name for it (a free one to start with), then it opens on the empty level
	if (bOpenNewProjectPopup) {
		FCStringAnsi::Strncpy(NewProjectNameBuffer, TCHAR_TO_UTF8(*Projects->MakeUniqueProjectName()), UE_ARRAY_COUNT(NewProjectNameBuffer));
		ProjectError.Reset();
		ImGui::OpenPopup(NewProjectPopupName);
		bOpenNewProjectPopup = false;
	}
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	if (ImGui::BeginPopupModal(NewProjectPopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextUnformatted(HasUnsavedChanges() ? "A new project on the empty level.\nUnsaved changes to this layout will be lost."
			: "A new project on the empty level.");
		ImGui::InputText("Name", NewProjectNameBuffer, UE_ARRAY_COUNT(NewProjectNameBuffer));
		ImGui::TextDisabled("Folder: %s", TCHAR_TO_UTF8(*Projects->GetNewProjectLocation()));
		if (ImGuiTheme::AccentButton("Create")) {
			// Opens the new project's level, which ends this world
			ProjectError.Reset();
			if (Projects->CreateProject(UTF8_TO_TCHAR(NewProjectNameBuffer), ProjectError)) {
				ImGui::CloseCurrentPopup();
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) {
			ImGui::CloseCurrentPopup();
		}
		if (!ProjectError.IsEmpty()) {
			ImGui::TextColored(ImGuiTheme::FailureColor, "%s", TCHAR_TO_UTF8(*ProjectError));
		}
		ImGui::EndPopup();
	}
}

void UImGuiSystem::DrawSimulationBar() {
	UCrowdSimulationSubsystem* Simulation = GetWorld()->GetSubsystem<UCrowdSimulationSubsystem>();
	if (!Simulation) {
		return;
	}

	// Always shown (no close button); docked under the 3D view by BuildDefaultDockLayout
	constexpr ImGuiWindowFlags BarFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse;
	ImGuiWindowClass BarClass;
	BarClass.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_NoTabBar | ImGuiDockNodeFlags_NoUndocking;
	ImGui::SetNextWindowClass(&BarClass);
	if (ImGui::Begin(SimulationWindowName, nullptr, BarFlags)) {
		// Rounded frame around the button, as docked windows themselves are square
		if (ImGui::BeginChild("##SimulationFrame", ImVec2(0.f, 0.f), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar)) {
			UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
			const bool bScrubbing = Replay && Replay->IsScrubbing();

			// Pausing freezes the whole game world; the camera, gizmo and layout editing keep working.
			// While the timeline shows the past, Run resumes from that moment.
			const bool bPaused = Simulation->IsPaused();
			const char* PlayLabel = bScrubbing ? ICON_FA_PLAY "  Run from Here###Run" : bPaused ? ICON_FA_PLAY "  Run Simulation###Run" : ICON_FA_PAUSE "  Pause Simulation###Run";
			if (ImGuiTheme::AccentButton(PlayLabel)) {
				const auto RunFromHere = [this](FString&) {
					// Following the recording, the layout is put as recorded as it goes, which may delete or make again objects
					if (UCrowdReplaySubsystem* ReplayNow = UCrowdReplaySubsystem::Get(GetWorld())) {
						ReleaseSelection();
						bReplayFailed = !ReplayNow->PlayFromHead(ReplayMessage);
					}
					return true;
				};
				if (!bScrubbing) {
					Simulation->SetPaused(!bPaused);
				} else {
					// Edited here: what was recorded after this moment can't be followed and is dropped
					const double SecondsAfterHead = Replay->GetEndTime() - Replay->GetHeadTime();
					const bool bDropsFuture = SecondsAfterHead > HeadAtEndSeconds && !Replay->CanKeepFuture();
					ConfirmIf(bDropsFuture, FLayoutConfirmRequest::Ask(TEXT("Run from Here?"),
						FString::Printf(TEXT("The layout was changed at %s, so the %s recorded after it will be dropped."),
							*CrowdReportStyle::FormatTime(Replay->GetHeadTime()), *CrowdReportStyle::FormatTime(SecondsAfterHead)),
						TEXT("Run from Here"), RunFromHere));
				}
			}
			if (bScrubbing) {
				ImGui::SetItemTooltip("Runs the simulation on from this moment, kept to what was recorded after it up to the\n"
					"recording's end, then freely. Editing the layout (here or while it runs) drops the rest of the recording.");
			}
			ImGui::SameLine();
			if (ImGui::Button(ICON_FA_ROTATE_RIGHT "  Restart Simulation")) {
				const auto Restart = [this](FString&) {
					RestartSimulation();
					return true;
				};
				ConfirmIf(Replay && IsRecordingWorthAsking(*Replay), FLayoutConfirmRequest::Ask(TEXT("Restart the simulation?"),
					FString::Printf(TEXT("The recording (%s), the heatmaps and the gate counts are cleared.\nThe layout stays as it is."),
						Replay ? *CrowdReportStyle::FormatTime(GetRecordedSeconds(*Replay)) : TEXT("")),
					TEXT("Restart"), Restart));
			}
			ImGui::SetItemTooltip("Removes every agent and starts the spawners again. Clears the recording, heatmaps and gate counts");

			if (Replay) {
				ImGui::SameLine();
				ImGui::BeginDisabled(!bScrubbing);
				if (ImGui::Button(ICON_FA_FORWARD_FAST "  Live")) {
					ReleaseSelection();
					bReplayFailed = !Replay->ReturnToLive(ReplayMessage);
				}
				ImGui::EndDisabled();
				ImGui::SetItemTooltip("Back to the end of the recording (still paused)");

				ImGui::SameLine();
				const bool bPlayingBack = Replay->IsPlayingBack();
				ImGui::BeginDisabled(!bPaused || Replay->GetEndTime() <= Replay->GetStartTime());
				if (ImGui::Button(bPlayingBack ? ICON_FA_STOP "  Stop Replay###PlayReplay" : ICON_FA_FILM "  Play Replay###PlayReplay")) {
					if (bPlayingBack) {
						Replay->StopPlayback();
					} else {
						// Every frame of it is a seek, which may delete or make again objects (selecting one stops it)
						ReleaseSelection();
						Replay->StartPlayback();
					}
				}
				ImGui::EndDisabled();
				ImGui::SetItemTooltip("Plays the recording from the timeline's head (from the start when at the end), at the simulation speed.\n"
					"Pause the simulation to use it; selecting or editing an object stops it.");
			}

			// The speed is the live simulation's too, so it's there without a replay; the replay's status follows it
			ImGui::SameLine();
			DrawSimulationSpeed(*Simulation);

			if (Replay) {
				ImGui::SameLine();
				DrawCongestionControls(*Replay);

				// The analysis report of the run so far (built from the recording)
				ImGui::SameLine();
				const UCrowdReportSubsystem* Reports = UCrowdReportSubsystem::Get(GetWorld());
				ImGui::BeginDisabled(!Reports || !Reports->CanBuild());
				if (ImGui::Button(ICON_FA_CHART_LINE "  Report")) {
					OpenReportWindow();
				}
				ImGui::EndDisabled();
				if (Reports && Reports->CanBuild()) {
					ImGui::SetItemTooltip("Pedestrian flow analysis report of the recorded run: densities, problem areas, grade.\n"
						"Pauses the simulation: the report is built from the recording as it is.");
				} else {
					ImGui::SetItemTooltip("Nothing recorded yet: run the simulation first, then open the report.");
				}

				ImGui::SameLine();
				if (Replay->IsPlayingBack()) {
					ImGui::TextColored(ImGuiTheme::WarningColor, ICON_FA_FILM "  Playing the replay");
				} else if (bScrubbing) {
					ImGui::TextColored(ImGuiTheme::WarningColor, ICON_FA_CLOCK_ROTATE_LEFT "  Viewing the past");
				} else if (Replay->IsGuiding()) {
					ImGui::TextColored(ImGuiTheme::WarningColor, ICON_FA_ROUTE "  Following the recording");
					ImGui::SetItemTooltip("Run from Here: the crowd is simulated but kept to what was recorded, up to the\n"
						"recording's end, then simulates and records freely. Editing the layout drops the rest of the recording.");
				} else if (!bPaused) {
					ImGui::TextColored(ImGuiTheme::FailureColor, ICON_FA_CIRCLE);
					ImGui::SameLine();
					ImGui::TextUnformatted("Recording");
				} else {
					ImGui::TextDisabled("Paused: click the timeline to look back");
				}

				const FString Warning = bScrubbing ? Replay->GetSeekWarning() : FString();
				if (!Warning.IsEmpty()) {
					ImGui::SameLine();
					ImGui::TextColored(ImGuiTheme::WarningColor, ICON_FA_TRIANGLE_EXCLAMATION);
					ImGui::SetItemTooltip("%s", TCHAR_TO_UTF8(*Warning));
				}
				if (!ReplayMessage.IsEmpty()) {
					ImGui::SameLine();
					ImGui::PushStyleColor(ImGuiCol_Text, bReplayFailed ? ImGuiTheme::FailureColor : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
					ImGui::TextUnformatted(TCHAR_TO_UTF8(*ReplayMessage));
					ImGui::PopStyleColor();
				}
				if (!RecordingCutMessage.IsEmpty() && FPlatformTime::Seconds() - RecordingCutMessageTime < RecordingCutMessageSeconds) {
					ImGui::SameLine();
					ImGui::TextColored(ImGuiTheme::WarningColor, ICON_FA_SCISSORS "  %s", TCHAR_TO_UTF8(*RecordingCutMessage));
				}

				DrawReplayTimeline(*Replay);
			}
		}
		ImGui::EndChild();
	}
	ImGui::End();
}

void UImGuiSystem::DrawSimulationSpeed(UCrowdSimulationSubsystem& Simulation) {
	static constexpr float Speeds[] = { 0.25f, 0.5f, 1.f, 2.f, 4.f, 8.f };
	static_assert(Speeds[0] >= UCrowdSimulationSubsystem::MinSpeed && Speeds[UE_ARRAY_COUNT(Speeds) - 1] <= UCrowdSimulationSubsystem::MaxSpeed);

	// The step nearest the speed now (it may have been set elsewhere, e.g. by the layout agent)
	const float Speed = Simulation.GetSpeed();
	int32 Step = 0;
	for (int32 i = 1; i < UE_ARRAY_COUNT(Speeds); ++i) {
		if (FMath::Abs(Speeds[i] - Speed) < FMath::Abs(Speeds[Step] - Speed)) {
			Step = i;
		}
	}
	// Running live and held back by slow frames: what it reaches too
	const float Effective = Simulation.GetEffectiveSpeed();
	FString Label = UTF8_TO_TCHAR(ICON_FA_GAUGE_HIGH "  ") + FString::Printf(TEXT("%gx"), Speed);
	if (!Simulation.IsPaused() && Effective < Speed * 0.95f) {
		Label += FString::Printf(TEXT(" (%.1fx)"), Effective);
	}
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.f);
	if (ImGui::SliderInt("##SimulationSpeed", &Step, 0, UE_ARRAY_COUNT(Speeds) - 1, TCHAR_TO_UTF8(*Label), ImGuiSliderFlags_NoInput)) {
		Simulation.SetSpeed(Speeds[Step]);
	}
	ImGui::SetItemTooltip("Simulation speed: how fast the live simulation and Play Replay run.\n"
		"Sped up, a frame never simulates more than %.1f s, so agents don't skip through gates: below %.0f fps the live\n"
		"simulation runs slower than asked (shown in brackets). The camera keeps real time.",
		UCrowdSimulationSubsystem::MaxSimStep, Speed / UCrowdSimulationSubsystem::MaxSimStep);
}

void UImGuiSystem::ReleaseSelection() {
	if (ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>()) {
		HideGizmoIfOnPlacedObject(*Layout);
	}
	SelectedActors.Reset();
}

void UImGuiSystem::DrawCrowdSettingsWindow() {
	UCrowdSettingsSubsystem* SettingsSubsystem = GetWorld()->GetSubsystem<UCrowdSettingsSubsystem>();
	if (!SettingsSubsystem || !bShowCrowdSettingsWindow) {
		return;
	}
	if (!ImGui::Begin(CrowdSettingsWindowName, &bShowCrowdSettingsWindow)) {
		ImGui::End();
		return;
	}

	// Every spawner's agents, so the cost of adding spawners can be watched
	int32 AgentCount = 0;
	int32 SpawnerCount = 0;
	for (TActorIterator<ASpawnerWaypoint> It(GetWorld()); It; ++It) {
		AgentCount += It->GetAgentCount();
		++SpawnerCount;
	}
	ImGui::Text("%d agents from %d spawner%s", AgentCount, SpawnerCount, SpawnerCount == 1 ? "" : "s");
	ImGui::Separator();

	// Edited on a copy and applied in one go, so the subsystem can keep the values valid. Only Personal space is shown:
	// FCrowdSettings' walking speed, waiting time and spreads are read only by the old processors, which are switched
	// off (agents walk by ST_Crowd, with their personality's speed and each point's arrival area)
	FCrowdSettings Settings = SettingsSubsystem->GetSettings();
	bool bChanged = false;

	bChanged |= ImGui::SliderFloat("Personal space", &Settings.PersonalSpace, 0.15f, 0.6f, "%.2f m");
	ImGui::SetItemTooltip("Body radius of agents without a personality profile: no two of them come closer than twice this.\n"
		"0.28 m is about shoulder width. Profiles set their own (a spawner's Personality).");

	if (bChanged) SettingsSubsystem->SetSettings(Settings);

	if (ImGui::Button("Reset agent settings")) SettingsSubsystem->ResetSettings();

	// Avoidance parameters
	ImGui::SeparatorText("Entity Config");

	if (!bConfigsLoaded) {
		ConfigStore.Refresh();
		bConfigsLoaded = true;
	}
	if (ImGui::Button("Rescan Configs")) ConfigStore.Refresh();

	const TArray<FConfigStore::FEntry>& Entries{ ConfigStore.GetEntries() };

	if (Entries.IsEmpty()) ImGui::TextDisabled("No DA_ Mass entity configs found in /Game/Mass/Config.");
	else {
		if (!Entries.IsValidIndex(SelectedConfigIndex)) SelectedConfigIndex = 0;

		if (ImGui::BeginCombo("Entity Config", TCHAR_TO_UTF8(*Entries[SelectedConfigIndex].Name))) {
			for (int32 Index{}; Index < Entries.Num(); ++Index) {
				const bool bSelected{ Index == SelectedConfigIndex };
				if (ImGui::Selectable(TCHAR_TO_UTF8(*Entries[Index].Name), bSelected)) SelectedConfigIndex = Index;
				if(bSelected) ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}

		const auto& Selected{ Entries[SelectedConfigIndex] };

			ImGui::SeparatorText("Avoidance");

			const FMassMovingAvoidanceParameters* Avoidance{ ConfigStore.FindTraitProperty<UMassObstacleAvoidanceTrait, FMassMovingAvoidanceParameters>(Selected, TEXT("MovingParameters")) };
			if (!Avoidance) ImGui::TextDisabled("%s has no Obstacle Avoidance trait.", TCHAR_TO_UTF8(*Selected.Name));
			else {
				auto& P{ LiveAvoidance.FindOrAdd(Selected.Name, *Avoidance) };
				bool bAvoidanceChanged{ false };

				bAvoidanceChanged |= ImGui::DragFloat("Obstacle Detection Distance (cm)", &P.ObstacleDetectionDistance, 1.f, 0.f, 2000.f);
				bAvoidanceChanged |= ImGui::DragFloat("Obstacle Separation Stiffness", &P.ObstacleSeparationStiffness, 1.f, 0.f, 1000.f);
				bAvoidanceChanged |= ImGui::DragFloat("Environment Separation Distance (cm)", &P.EnvironmentSeparationDistance, 1.f, 0.f, 1000.f);
				bAvoidanceChanged |= ImGui::DragFloat("Predictive Avoidance Distance (cm)", &P.PredictiveAvoidanceDistance, 1.f, 0.f, 2000.f);
				bAvoidanceChanged |= ImGui::DragFloat("Predictive Avoidance Radius Scale", &P.PredictiveAvoidanceRadiusScale, 0.01f, 0.f, 5.f);
				bAvoidanceChanged |= ImGui::DragFloat("Predictive Avoidance Time", &P.PredictiveAvoidanceTime, 0.01f, 0.f, 5.f);
				bAvoidanceChanged |= ImGui::DragFloat("Start of Path Avoidance Scale", &P.StartOfPathAvoidanceScale, 0.01f, 0.f, 5.f);
				bAvoidanceChanged |= ImGui::DragFloat("End of Path Avoidance Scale", &P.EndOfPathAvoidanceScale, 0.01f, 0.f, 5.f);
			
				if (ImGui::Button("Reset to asset")) {
					P = *Avoidance;
					bAvoidanceChanged = true;
				}

				ImGui::SameLine();
				if (ImGui::Button("Copy values")) {
					const FString Text{ FString::Printf(
						TEXT("%s\nObstacleDetectionDistance=%.2f\nObstacleSeparationStiffness=%.2f\nEnvironmentSeparationDistance=%.2f\n")
						TEXT("PredictiveAvoidanceDistance=%.2f\nPredictiveAvoidanceRadiusScale=%.3f\nPredictiveAvoidanceTime=%.3f\n")
						TEXT("StartOfPathAvoidanceScale=%.3f\nEndOfPathAvoidanceScale=%.3f"),
						*Selected.Name, P.ObstacleDetectionDistance, P.ObstacleSeparationStiffness, P.EnvironmentSeparationDistance,
						P.PredictiveAvoidanceDistance, P.PredictiveAvoidanceRadiusScale, P.PredictiveAvoidanceTime,
						P.StartOfPathAvoidanceScale, P.EndOfPathAvoidanceScale) };
					ImGui::SetClipboardText(TCHAR_TO_UTF8(*Text));
				}

				if (bAvoidanceChanged && !FConfigStore::ApplySharedFragment(*GetWorld(), Selected, P)) {
					UE_LOG(LogTemp, Warning, TEXT("Config: %s has no moving avoidance shared fragment"), *Selected.Name);
				}
			}

	}
	DrawNavRefinementSection();

	ImGui::End();
}

void UImGuiSystem::DrawNavRefinementSection() {
	UNavRefinementSubsystem* Refinement = GetWorld()->GetSubsystem<UNavRefinementSubsystem>();
	if (!Refinement) {
		return;
	}

	ImGui::SeparatorText("Navmesh");

	// Edited on a copy: nothing changes in the world until Apply. Applied from elsewhere (the layout agent), the copy
	// starts again from what's applied, or it would show the old values as unapplied changes
	const FNavRefinementSettings Applied = Refinement->GetSettings();
	if (!LastAppliedNavSettings || *LastAppliedNavSettings != Applied) {
		PendingNavSettings = Applied;
		LastAppliedNavSettings = Applied;
	}

	const float GeneratedSlope = Refinement->GetGeneratedSlope();
	ImGui::SliderFloat("Max slope", &PendingNavSettings.MaxSlopeDegrees, 0.f, GeneratedSlope, "%.0f deg", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip("Slopes steeper than this are blocked for agents.\nThe navmesh was generated up to %.0f degrees, so that is the most it can allow.", GeneratedSlope);

	ImGui::DragFloat("Default tolerance", &PendingNavSettings.DefaultTolerance, 1.f, 0.f, FNavRefinementSettings::MaxTolerance, "%.0f cm", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip("How far agents keep from obstacles.\nThe navmesh keeps %.0f cm clear by itself, so lower values change nothing.", Refinement->GetGeneratedClearance());

	// One value per kind of obstacle that is in the layout. Untouched ones follow the default
	const TArray<FName> Categories = Refinement->GetObstacleCategories();
	for (int32 Index{}; Index < Categories.Num(); ++Index) {
		const FName Category = Categories[Index];
		const float* Own = PendingNavSettings.CategoryTolerance.Find(Category);
		float Value = Own ? *Own : PendingNavSettings.DefaultTolerance;

		// ### keeps the ID the same when the "(default)" text goes, or the drag would be cut off as soon as it starts
		const FString Label = Category.ToString() + (Own ? TEXT("") : TEXT(" (default)")) + TEXT("###Tolerance");

		ImGui::PushID(Index);
		if (ImGui::DragFloat(TCHAR_TO_UTF8(*Label), &Value, 1.f, 0.f, FNavRefinementSettings::MaxTolerance, "%.0f cm", ImGuiSliderFlags_AlwaysClamp)) {
			PendingNavSettings.CategoryTolerance.Add(Category, Value);
		}
		ImGui::PopID();
	}
	if (!PendingNavSettings.CategoryTolerance.IsEmpty() && ImGui::Button("Clear type overrides")) {
		PendingNavSettings.CategoryTolerance.Reset();
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	const bool bBuilding = NavSys && NavSys->IsNavigationBuildInProgress();
	const bool bDirty = PendingNavSettings != Applied;

	ImGui::BeginDisabled(!bDirty || bBuilding);
	if (ImGuiTheme::AccentButton("Apply")) {
		Refinement->ApplySettings(PendingNavSettings);
		PendingNavSettings = Refinement->GetSettings();	// shows what was kept, e.g. after clamping
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Applies every change above at once and rebuilds the affected parts of the navmesh. Agents find new paths afterwards.");

	ImGui::SameLine();
	ImGui::BeginDisabled(!bDirty);
	if (ImGui::Button("Revert")) {
		PendingNavSettings = Applied;
	}
	ImGui::EndDisabled();

	if (bBuilding) {
		ImGui::TextColored(ImGuiTheme::WarningColor, "Rebuilding navmesh: %d tasks left", NavSys->GetNumRemainingBuildTasks());
	}
	else if (bDirty) {
		ImGui::TextColored(ImGuiTheme::WarningColor, "Unapplied changes");
	}
}

void UImGuiSystem::DrawCrowdAudioWindow() {
#if !UE_BUILD_SHIPPING
	UCrowdAudioSubsystem* Audio = GetWorld()->GetSubsystem<UCrowdAudioSubsystem>();
	if (!Audio) {
		return;
	}

	ImGui::SetNextWindowSize(ImVec2(400.f, 0.f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin("Crowd Audio Reverb", &bShowCrowdAudioWindow)) {
		ImGui::End();
		return;
	}

	// What the probe measures right now and the reverb it gives
	const CrowdAudio::FSpaceTuning InUse = Audio->GetSpaceTuning();
	if (InUse.bEnabled) {
		const CrowdAudio::FSpaceProbe& Measured = Audio->GetMeasuredSpace();
		const CrowdAudio::FReverbTarget& Applied = Audio->GetAppliedReverb();
		ImGui::Text("Rays: %d/%d hit, %s%s", Measured.HorizontalHits, InUse.HorizontalRays,
			Measured.bCeiling ? "ceiling" : "no ceiling", Audio->IsProbingFromFloor() ? ", from the floor below" : "");
		ImGui::Text("Space: enclosure %.2f, size %.1f m", Audio->GetSpaceEnclosure(), Audio->GetSpaceSize());
		ImGui::Text("Reverb: decay %.2f s, wet %.2f%s", Applied.DecayTime, Applied.Wet, Audio->IsReverbActive() ? "" : " (not active)");
	}
	else {
		ImGui::TextDisabled("Space reverb is off");
	}

	// The same as typing crowd.audio.debug 1 in the console
	if (IConsoleVariable* DebugDraw = IConsoleManager::Get().FindConsoleVariable(TEXT("crowd.audio.debug"))) {
		bool bDraw = DebugDraw->GetInt() != 0;
		if (ImGui::Checkbox("Draw probe rays and readouts", &bDraw)) {
			DebugDraw->Set(bDraw ? 1 : 0, ECVF_SetByConsole);
		}
		ImGui::SetItemTooltip("crowd.audio.debug: the rays in the world (green hit, red miss), radii and on-screen readouts.");
	}

	ImGui::Separator();

	// Edited on a copy and applied in one go, like the agent settings; the subsystem clamps the values
	CrowdAudio::FSpaceOverride Override = Audio->GetSpaceOverride();
	bool bChanged = false;

	if (ImGui::Checkbox("Override project settings", &Override.bOverrideTuning)) {
		bChanged = true;
		// Start from the values in use, so ticking it changes nothing until a slider moves
		if (Override.bOverrideTuning) {
			Override.Tuning = UCrowdAudioSubsystem::GetProjectSpaceTuning();
		}
	}
	ImGui::SetItemTooltip("For this play session only: nothing is saved, and Project Settings -> Crowd Audio -> Space Reverb is unchanged.");

	CrowdAudio::FSpaceTuning& Tuning = Override.Tuning;
	if (!Override.bOverrideTuning) {
		// Shown greyed out with the project's values
		Tuning = UCrowdAudioSubsystem::GetProjectSpaceTuning();
	}
	ImGui::BeginDisabled(!Override.bOverrideTuning);

	bChanged |= ImGui::Checkbox("Space reverb on", &Tuning.bEnabled);

	bChanged |= ImGui::SliderFloat("Max wet", &Tuning.MaxWet, 0.f, 1.f, "%.2f");
	ImGui::SetItemTooltip("Reverb volume with walls all around. Less the fewer sides have walls, none in the open.");

	bChanged |= ImGui::SliderFloat("Reverb gain", &Tuning.Gain, 0.f, 1.f, "%.2f");
	ImGui::SetItemTooltip("Level of the reverb effect itself (UReverbEffect Gain). Engine default 0.32, ours 1.");

	bChanged |= ImGui::DragFloatRange2("Decay small / big", &Tuning.MinDecay, &Tuning.MaxDecay, 0.05f, 0.1f, 20.f, "%.1f s", "%.1f s", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip("Reverb tail of a small room / a big hall.");

	bChanged |= ImGui::DragFloatRange2("Room small / big", &Tuning.SmallSize, &Tuning.LargeSize, 0.1f, 0.5f, 60.f, "%.1f m", "%.1f m", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip("Median wall distance at which the room counts as small (shortest tail) / big (longest).\nBoth capped at the probe radius.");

	bChanged |= ImGui::SliderFloat("Attack (going in)", &Tuning.AttackTime, 0.f, 10.f, "%.1f s");
	ImGui::SetItemTooltip("How slowly the reverb follows going into a more enclosed space. 0 = instant.");

	bChanged |= ImGui::SliderFloat("Release (coming out)", &Tuning.ReleaseTime, 0.f, 10.f, "%.1f s");
	ImGui::SetItemTooltip("How slowly the reverb follows coming out into a more open space. 0 = instant.");

	bChanged |= ImGui::SliderFloat("Probe radius", &Tuning.ProbeRadius, 2.f, 60.f, "%.0f m");
	ImGui::SetItemTooltip("Rays longer than this count as hitting nothing.");

	bChanged |= ImGui::SliderInt("Horizontal rays", &Tuning.HorizontalRays, 4, 64);
	bChanged |= ImGui::SliderInt("Rays per frame", &Tuning.RaysPerTick, 1, 65);

	ImGui::EndDisabled();

	ImGui::Separator();

	bChanged |= ImGui::Checkbox("Force reverb", &Override.bForceReverb);
	ImGui::SetItemTooltip("Use this decay and wet whatever the space measures (to audition a reverb). The space is still measured.");
	ImGui::BeginDisabled(!Override.bForceReverb);
	bChanged |= ImGui::SliderFloat("Forced decay", &Override.ForcedDecay, 0.1f, 20.f, "%.1f s");
	bChanged |= ImGui::SliderFloat("Forced wet", &Override.ForcedWet, 0.f, 1.f, "%.2f");
	ImGui::EndDisabled();

	if (bChanged) {
		Audio->SetSpaceOverride(Override);
	}

	if (ImGui::Button("Reset to project settings")) {
		Audio->SetSpaceOverride(CrowdAudio::FSpaceOverride());
	}

	ImGui::End();
#endif
}

bool UImGuiSystem::ProjectToImGui(const FVector& WorldLocation, FVector2D& OutPoint) const {
	const APlayerController* PlayerController = GetWorld()->GetFirstPlayerController();
	if (!PlayerController) {
		return false;
	}
	int32 ViewportWidth = 0;
	int32 ViewportHeight = 0;
	PlayerController->GetViewportSize(ViewportWidth, ViewportHeight);
	FVector2D ScreenPoint;
	// False when behind the camera
	if (ViewportWidth <= 0 || ViewportHeight <= 0 || !PlayerController->ProjectWorldLocationToScreen(WorldLocation, ScreenPoint)) {
		return false;
	}
	// Viewport pixels to ImGui coordinates (they differ when DPI scaling is applied).
	// The ImGui plugin enables multi-viewports, so ImGui coordinates are desktop-screen coordinates:
	// offset by where the game viewport sits on screen (e.g. inside the editor window during PIE).
	const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
	OutPoint = FVector2D(MainViewport->Pos.x, MainViewport->Pos.y)
		+ ScreenPoint * FVector2D(MainViewport->Size.x / ViewportWidth, MainViewport->Size.y / ViewportHeight);
	return true;
}

void UImGuiSystem::DrawSelectionHighlight(const ULayoutEditorSystem& Layout) const {
	// A big selection (e.g. hundreds of a floorplan's walls) only gets its outline: a label each would be
	// unreadable, and finding each one's name (FindObject, a search of every object) every frame would stall the editor
	if (SelectedActors.IsEmpty() || SelectedActors.Num() > MaxSelectionLabels) {
		return;
	}

	// Pass the viewport explicitly: with no argument ImGui uses the current window's viewport, which can be
	// a separate platform window outside the game view, so the box would be drawn there (or clipped away)
	ImDrawList* DrawList = ImGui::GetBackgroundDrawList(ImGui::GetMainViewport());

	for (const TWeakObjectPtr<AActor>& SelectedActor : SelectedActors) {
		const AActor* Actor = SelectedActor.Get();
		const int32 ObjectIndex = Layout.FindObject(Actor);
		if (ObjectIndex == INDEX_NONE) {
			continue;
		}

		FVector Origin;
		FVector Extent;
		Actor->GetActorBounds(false, Origin, Extent);

		// Screen rectangle around the 8 corners of the object's bounding box, used to place the label
		FBox2D ScreenBox(ForceInit);
		bool bOnScreen = true;
		for (int32 Corner = 0; Corner < 8 && bOnScreen; ++Corner) {
			const FVector Sign((Corner & 1) ? 1.0 : -1.0, (Corner & 2) ? 1.0 : -1.0, (Corner & 4) ? 1.0 : -1.0);

			FVector2D ScreenPoint;
			bOnScreen = ProjectToImGui(Origin + Extent * Sign, ScreenPoint); // False when partly behind the camera
			ScreenBox += ScreenPoint;
		}
		if (!bOnScreen) {
			continue;
		}

		// Name centred above the object
		const auto Name = StringCast<UTF8CHAR>(*Layout.GetObjectName(Layout.GetObjects()[ObjectIndex]));
		const char* NameText = reinterpret_cast<const char*>(Name.Get());
		const ImVec2 TextSize = ImGui::CalcTextSize(NameText);
		const ImVec2 TextPos((ScreenBox.Min.X + ScreenBox.Max.X - TextSize.x) * 0.5f, ScreenBox.Min.Y - TextSize.y - 2.f);
		DrawList->AddText(TextPos, ImGuiTheme::HighlightColor, NameText);
	}
}

void UImGuiSystem::DrawArrivalAreas(const ULayoutEditorSystem& Layout) const {
	ImDrawList* DrawList = ImGui::GetBackgroundDrawList(ImGui::GetMainViewport());	// See DrawSelectionHighlight
	constexpr int32 CircleSegments = 24;

	// A closed outline through the world points, skipped if any is behind the camera
	auto DrawOutline = [this, DrawList](TConstArrayView<FVector> WorldPoints, float Thickness) {
		TArray<ImVec2, TInlineAllocator<CircleSegments>> ScreenPoints;
		for (const FVector& WorldPoint : WorldPoints) {
			FVector2D ScreenPoint;
			if (!ProjectToImGui(WorldPoint, ScreenPoint)) {
				return;
			}
			ScreenPoints.Emplace(float(ScreenPoint.X), float(ScreenPoint.Y));
		}
		DrawList->AddPolyline(ScreenPoints.GetData(), ScreenPoints.Num(), ImGuiTheme::HighlightColor, Thickness, ImDrawFlags_Closed);
	};

	for (const TWeakObjectPtr<AActor>& Selected : SelectedActors) {
		const ABaseWaypoint* Point = Cast<ABaseWaypoint>(Selected.Get());
		if (!Point || Layout.FindObject(Point) == INDEX_NONE) {
			continue;
		}
		// On the floor it stands on, turned with its yaw, like the spots GetRandomDespawnLocation picks
		const FVector Floor = Point->GetActorLocation() - FVector(0., 0., ULayoutEditorSystem::GetPivotHeightAboveBase(*Point));
		const FRotator Yaw(0., Point->GetActorRotation().Yaw, 0.);

		// The area agents pick their spots in
		const double HalfLength = Point->despawnLength * 50.;
		const double HalfWidth = Point->despawnWidth * 50.;
		if (HalfLength > 0. || HalfWidth > 0.) {
			const FVector Corners[4] = {
				Floor + Yaw.RotateVector(FVector(HalfLength, HalfWidth, 0.)), Floor + Yaw.RotateVector(FVector(HalfLength, -HalfWidth, 0.)),
				Floor + Yaw.RotateVector(FVector(-HalfLength, -HalfWidth, 0.)), Floor + Yaw.RotateVector(FVector(-HalfLength, HalfWidth, 0.)) };
			DrawOutline(Corners, 2.f);
		}

		// The arrival tolerance's size, at the centre (it applies around each agent's own spot)
		FVector Circle[CircleSegments];
		const double Radius = Point->arrivalTolerance * 100.;
		for (int32 Index = 0; Index < CircleSegments; ++Index) {
			const double Angle = 2. * UE_DOUBLE_PI * Index / CircleSegments;
			Circle[Index] = Floor + FVector(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius, 0.);
		}
		DrawOutline(Circle, 1.f);
	}
}

void UImGuiSystem::UpdateSelectionOutline() {
	if (OutlinedActors == SelectedActors) {
		return;
	}

	for (const TWeakObjectPtr<AActor>& Actor : OutlinedActors) {
		if (!SelectedActors.Contains(Actor)) {
			SetOutlined(Actor.Get(), false);
		}
	}
	for (const TWeakObjectPtr<AActor>& Actor : SelectedActors) {
		SetOutlined(Actor.Get(), true);
	}
	OutlinedActors = SelectedActors;
}

bool UImGuiSystem::TraceUnderMouse(FVector& OutLocation, AActor*& OutActor, bool bIgnoreOverlays) const {
	OutActor = nullptr;

	const APlayerController* PlayerController = GetWorld()->GetFirstPlayerController();
	FVector RayOrigin;
	FVector RayDirection;
	if (!PlayerController || !PlayerController->DeprojectMousePositionToWorld(RayOrigin, RayDirection)) {
		return false;
	}

	// Gates and lane zones block Visibility traces while editing so they can be clicked
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ImGuiTraceUnderMouse));
	if (bIgnoreOverlays) {
		TArray<AThroughputTrigger*> Gates;
		AThroughputTrigger::GetTriggers(GetWorld(), Gates);
		for (const AThroughputTrigger* Gate : Gates) {
			QueryParams.AddIgnoredActor(Gate);
		}
		// Only a zone's box: an escalator's ramp is solid, so things can be placed on it
		for (TActorIterator<ACrowdLaneZone> Zone(GetWorld()); Zone; ++Zone) {
			QueryParams.AddIgnoredComponent(Zone->GetBox());
		}
	}

	const FVector RayEnd = RayOrigin + RayDirection * TraceDistance;
	FHitResult Hit;
	bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, RayOrigin, RayEnd, ECC_Visibility, QueryParams);
	if (bHit) {
		// A lane zone's box covers what stands in the corridor: an object hit inside the box (above its floor) wins
		if (const ACrowdLaneZone* Zone = Cast<ACrowdLaneZone>(Hit.GetActor())) {
			FCollisionQueryParams BehindParams = QueryParams;
			BehindParams.AddIgnoredActor(Zone);
			FHitResult Behind;
			const double ZoneFloor = Zone->GetActorLocation().Z - Zone->GetHalfHeight();
			if (GetWorld()->LineTraceSingleByChannel(Behind, RayOrigin, RayEnd, ECC_Visibility, BehindParams) && Behind.GetActor()
				&& Behind.ImpactPoint.Z > ZoneFloor + 1. && Zone->GetComponentsBoundingBox(true).ExpandBy(1.).IsInside(Behind.ImpactPoint)) {
				Hit = Behind;
			}
		}
	}

	// Density Areas block no channel (placing goes through them, and the crowd audio's probes): when selecting, the nearest
	// one the ray enters is traced on its own. Like a lane zone, it wins over what's behind it unless that's an object
	// standing inside it (above its floor). One the camera is inside is skipped: it would win every click
	if (!bIgnoreOverlays) {
		ADensityArea* NearestArea = nullptr;
		FHitResult AreaHit;
		for (TActorIterator<ADensityArea> Area(GetWorld()); Area; ++Area) {
			FHitResult BoxHit;
			if (Area->GetBox() && Area->GetBox()->LineTraceComponent(BoxHit, RayOrigin, RayEnd, FCollisionQueryParams(SCENE_QUERY_STAT(ImGuiTraceDensityArea)))
				&& !BoxHit.bStartPenetrating && (!NearestArea || BoxHit.Distance < AreaHit.Distance)) {
				NearestArea = *Area;
				AreaHit = BoxHit;
			}
		}
		if (NearestArea) {
			const double AreaFloor = NearestArea->GetActorLocation().Z - NearestArea->GetHalfHeight();
			const bool bObjectInside = bHit && Hit.GetActor() && Hit.ImpactPoint.Z > AreaFloor + 1.
				&& NearestArea->GetComponentsBoundingBox(true).ExpandBy(1.).IsInside(Hit.ImpactPoint);
			if (!bHit || (AreaHit.Distance <= Hit.Distance && !bObjectInside)) {
				Hit = AreaHit;
				Hit.HitObjectHandle = FActorInstanceHandle(NearestArea);	// A component trace may leave the actor out
				bHit = true;
			}
		}
	}

	if (bHit) {
		OutLocation = Hit.ImpactPoint;
		OutActor = Hit.GetActor();
		return true;
	}

	// Nothing under the mouse: use the ground plane at Z = 0
	if (RayDirection.Z < -UE_KINDA_SMALL_NUMBER) {
		OutLocation = RayOrigin + RayDirection * (-RayOrigin.Z / RayDirection.Z);
		return true;
	}

	return false;
}

void UImGuiSystem::SelectWithGizmo(AActor* Actor) {
	SelectedActors.Reset();
	if (Actor) {
		StopReplayPlayback();
		SelectedActors.Add(Actor);
	}
	MoveGizmoTo(Actor);
}

void UImGuiSystem::StopReplayPlayback() {
	if (UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld())) {
		Replay->StopPlayback();
	}
}

void UImGuiSystem::ToggleSelectWithGizmo(AActor* Actor) {
	if (!Actor) {
		return;
	}
	StopReplayPlayback();

	if (SelectedActors.Remove(Actor) == 0) {
		SelectedActors.Add(Actor);
	}
	MoveGizmoTo(GetPrimarySelection());
}

void UImGuiSystem::MoveGizmoTo(AActor* Actor) {
	APawn* Pawn = GetEditorPawn(GetWorld());
	if (Actor) {
		ActivateGizmo(Pawn, Actor);
	} else {
		DeactivateGizmo(Pawn);
	}
}

TArray<AActor*> UImGuiSystem::GetSelectedActors() const {
	TArray<AActor*> Actors;
	for (const TWeakObjectPtr<AActor>& Selected : SelectedActors) {
		AActor* Actor = Selected.Get();
		if (Actor) {
			Actors.Add(Actor);
		}
	}
	return Actors;
}

AActor* UImGuiSystem::GetPrimarySelection() const {
	return SelectedActors.IsEmpty() ? nullptr : SelectedActors.Last().Get();
}

bool UImGuiSystem::IsSelected(const AActor* Actor) const {
	return Actor && SelectedActors.Contains(Actor);
}

void UImGuiSystem::DeleteWithGizmo(ULayoutEditorSystem& Layout, AActor* Actor) {
	DeleteObjectsWithGizmo(Layout, MakeArrayView(&Actor, 1));
}

void UImGuiSystem::DeleteObjectsWithGizmo(ULayoutEditorSystem& Layout, TConstArrayView<AActor*> Actors) {
	// Before they are gone: undo needs how they were. All of them are one step
	if (ULayoutUndoRedoSystem* UndoRedoSystem = GetUndoRedoSystem()) {
		UndoRedoSystem->RecordDeleting(Actors);
	}

	for (AActor* Actor : Actors) {
		if (Layout.FindObject(Actor) == INDEX_NONE) {
			continue;
		}
		// Hide the gizmo first so it isn't left holding a destroyed actor
		HideGizmoIf([Actor](const AActor* GizmoTarget) { return GizmoTarget == Actor; });
		Layout.DeleteObject(Actor);
	}
}

void UImGuiSystem::MoveSelectionWithGizmoObject() {
	AActor* Pivot = GetPrimarySelection();
	if (!Pivot) {
		GroupPivotActor = nullptr;
		return;
	}

	const FVector NewLocation = Pivot->GetActorLocation();
	const FQuat NewRotation = Pivot->GetActorQuat();

	// Only when the gizmo's object is the same as last frame: a newly selected object hasn't been moved, it just became the pivot
	if (GroupPivotActor.Get() == Pivot && SelectedActors.Num() > 1
		&& (!NewLocation.Equals(GroupPivotLocation) || !NewRotation.Equals(GroupPivotRotation))) {
		const FQuat DeltaRotation = NewRotation * GroupPivotRotation.Inverse();
		for (const TWeakObjectPtr<AActor>& SelectedActor : SelectedActors) {
			AActor* Actor = SelectedActor.Get();
			if (!Actor || Actor == Pivot) {
				continue;
			}

			// Turn the object's offset from the pivot by the same rotation, so the group rotates as one piece
			const FVector Location = NewLocation + DeltaRotation.RotateVector(Actor->GetActorLocation() - GroupPivotLocation);
			Actor->SetActorLocationAndRotation(Location, DeltaRotation * Actor->GetActorQuat());
		}
	}

	GroupPivotActor = Pivot;
	GroupPivotLocation = NewLocation;
	GroupPivotRotation = NewRotation;
}

void UImGuiSystem::DeleteSelectedWithGizmo(ULayoutEditorSystem& Layout) {
	// Copied first: deleting clears the weak pointers in the selection
	const TArray<AActor*> ToDelete = GetSelectedActors();
	SelectedActors.Reset();
	DeleteObjectsWithGizmo(Layout, ToDelete);
}

void UImGuiSystem::DeleteAllWithGizmo(ULayoutEditorSystem& Layout) {
	if (ULayoutUndoRedoSystem* UndoRedoSystem = GetUndoRedoSystem()) {
		UndoRedoSystem->RecordDeleting(Layout.GetPlacedActors());
	}
	HideGizmoIfOnPlacedObject(Layout);
	Layout.DeleteAllObjects();
}

void UImGuiSystem::HideGizmoIfOnPlacedObject(const ULayoutEditorSystem& Layout) {
	HideGizmoIf([&Layout](const AActor* GizmoTarget) { return Layout.FindObject(GizmoTarget) != INDEX_NONE; });
}

void UImGuiSystem::HideGizmoIf(TFunctionRef<bool(const AActor* GizmoTarget)> ShouldHide) {
	if (APawn* Pawn = GetEditorPawn(GetWorld())) {
		// If the pawn's target can't be read, hide it anyway: better than leaving it on an actor about to be destroyed
		const AActor* GizmoTarget = nullptr;
		if (!GetGizmoTarget(Pawn, GizmoTarget) || ShouldHide(GizmoTarget)) {
			DeactivateGizmo(Pawn);
		}
	}
}

void UImGuiSystem::HandleModelImported(int32 TypeIndex) {
	// A model imported from the button or by drag-and-drop is ready to place straight away, at its own size
	if (const ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>()) {
		StartPlacing(*Layout, TypeIndex);
	}
}

void UImGuiSystem::HandleObjectTypeRemoved(int32 TypeIndex) {
	if (PlacingTypeIndex == TypeIndex) {
		PlacingTypeIndex = INDEX_NONE;
	}
	// The next imported model can reuse this slot, so the shortcut must not point at it
	if (LastPlacedTypeIndex == TypeIndex) {
		LastPlacedTypeIndex = INDEX_NONE;
	}
	// Nor the ghost: it would keep showing (and holding) the removed model's mesh
	if (PlacementGhostTypeIndex == TypeIndex) {
		PlacementGhostTypeIndex = INDEX_NONE;
	}
	if (Thumbnails) {
		Thumbnails->Remove(TypeIndex);
	}

	// Only if the gizmo is on an object of this type: its objects are about to be destroyed, the rest stay
	if (const ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>()) {
		HideGizmoIf([Layout, TypeIndex](const AActor* GizmoTarget) {
			const int32 ObjectIndex = Layout->FindObject(GizmoTarget);
			return ObjectIndex != INDEX_NONE && Layout->GetObjects()[ObjectIndex].TypeIndex == TypeIndex;
		});
	}
}

void UImGuiSystem::DrawRemoveModelPopup(ULayoutEditorSystem& Layout, UModelImportSubsystem& ModelImport) {
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	if (!ImGui::BeginPopupModal("Remove model?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		return;
	}

	const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();
	if (Types.IsValidIndex(RemovingTypeIndex)) {
		ImGui::Text("Remove %s? It won't load on the next start.", TCHAR_TO_UTF8(*Types[RemovingTypeIndex].Name));
		const int32 ObjectCount = Layout.GetObjectCountOfType(RemovingTypeIndex);
		if (ObjectCount == 1) {
			ImGui::Text("Its placed object is deleted too.");
		} else if (ObjectCount > 1) {
			ImGui::Text("Its %d placed objects are deleted too.", ObjectCount);
		}
	}

	if (ImGui::Button("Remove")) {
		// HandleObjectTypeRemoved lets go of the gizmo and placing mode before the objects are destroyed
		ModelImport.RemoveModel(RemovingTypeIndex);
		RemovingTypeIndex = INDEX_NONE;
		ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button("Cancel")) {
		RemovingTypeIndex = INDEX_NONE;
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
}

void UImGuiSystem::DrawThroughputSection(const ULayoutEditorSystem& Layout) {
	if (!ImGui::CollapsingHeader("Throughput", ImGuiTreeNodeFlags_DefaultOpen)) {
		return;
	}

	struct FGateRow {
		const FString* Name;
		AThroughputTrigger* Gate;
	};
	TArray<FGateRow> Rows;
	for (const FLayoutObject& Object : Layout.GetObjects()) {
		if (Layout.IsGateType(Object.TypeIndex) && IsValid(Object.Actor)) {
			Rows.Add({ &Object.Name, CastChecked<AThroughputTrigger>(Object.Actor) });
		}
	}

	if (Rows.IsEmpty()) {
		ImGui::TextDisabled("No throughput gates. Add one across an opening:\nit counts agents walking through along its arrow.");
		return;
	}

	TArray<const FString*> RaisedGates;
	if (ImGui::BeginTable("ThroughputTable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
		ImGui::TableSetupColumn("Gate");
		ImGui::TableSetupColumn("Count", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableSetupColumn("Flow", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableHeadersRow();

		for (const FGateRow& Row : Rows) {
			ImGui::PushID(Row.Gate);
			ImGui::TableNextRow();

			ImGui::TableNextColumn();
			if (ImGui::Selectable(TCHAR_TO_UTF8(**Row.Name), IsSelected(Row.Gate), ImGuiSelectableFlags_SpanAllColumns)) {
				SelectWithGizmo(Row.Gate);
			}

			ImGui::TableNextColumn();
			ImGui::Text("%d", Row.Gate->GetCount());

			ImGui::TableNextColumn();
			ImGui::Text("%.1f /min", Row.Gate->GetFlowRate());

			ImGui::PopID();

			// A navmesh query per gate each frame while this section is open: cheap for the handful of gates a station has
			if (Row.Gate->HasGapUnderneath()) {
				RaisedGates.Add(Row.Name);
			}
		}
		ImGui::EndTable();
	}

	// The plane is centred on the gate, so scaling its height with the gizmo lifts its bottom edge off the floor
	for (const FString* Name : RaisedGates) {
		ImGui::TextColored(ImGuiTheme::WarningColor, "%s: bottom is off the floor, it may miss agents.\nMove it down or make it taller.", TCHAR_TO_UTF8(**Name));
	}

	if (ImGui::Button("Reset counts")) {
		TArray<TWeakObjectPtr<AThroughputTrigger>> Gates;
		for (const FGateRow& Row : Rows) {
			Gates.Add(Row.Gate);
		}
		Confirm(FLayoutConfirmRequest::Ask(TEXT("Reset gate counts?"), FString::Printf(TEXT("The counts of all %d gates go back to 0."), Gates.Num()),
			TEXT("Reset"), [Gates](FString&) {
				for (const TWeakObjectPtr<AThroughputTrigger>& Gate : Gates) {
					if (Gate.IsValid()) {
						Gate->ResetCounts();
					}
				}
				return true;
			}));
	}
	ImGui::TextDisabled("Only agents walking along the green arrow are counted.\nScale a gate with the gizmo to cover the whole opening.");
}

void UImGuiSystem::SaveLayout(ULayoutEditorSystem& Layout) {
	const FString LayoutName = FLayoutSaveLoad::CleanLayoutName(UTF8_TO_TCHAR(LayoutNameBuffer));
	SaveLoadMessageTime = FPlatformTime::Seconds();
	// A station's named layout is also its project file: not over one that couldn't be loaded
	UProjectSystem* Projects = GetProjectSystem();
	const FString FilePath = FLayoutSaveLoad::GetLayoutFilePath(LayoutName);
	if (Projects && !Projects->CanWriteLayoutFile(FilePath, false, SaveLoadMessage)) {
		bSaveLoadFailed = true;
		return;
	}
	bSaveLoadFailed = !FLayoutSaveLoad::Save(Layout, LayoutName, SaveLoadMessage);
	bSavedLayoutsDirty = true;
	if (!bSaveLoadFailed && Projects) {
		Projects->NoteLayoutFileWritten(FilePath);
	}
}

void UImGuiSystem::DrawSaveLoadWindow(ULayoutEditorSystem& Layout) {
	if (!bShowSaveLoadWindow) {
		return;
	}
	// A floating dialog in the middle of the screen, opened by Save (when there's no name yet) or Load in the top bar
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(400.f, 0.f), ImGuiCond_Appearing);
	if (!ImGui::Begin(SaveLoadWindowName, &bShowSaveLoadWindow, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}

	// Scanning the folder every frame would be wasteful, so only re-scan after a save or Refresh
	if (bSavedLayoutsDirty) {
		SavedLayouts = FLayoutSaveLoad::FindSavedLayouts();
		bSavedLayoutsDirty = false;
	}

	ImGui::InputText("Name", LayoutNameBuffer, UE_ARRAY_COUNT(LayoutNameBuffer));

	// Use the cleaned name (the real file name) everywhere, so Overwrite / Load match the file on disk
	const FString TypedName = UTF8_TO_TCHAR(LayoutNameBuffer);
	const FString LayoutName = FLayoutSaveLoad::CleanLayoutName(TypedName);
	const bool bLayoutExists = SavedLayouts.Contains(LayoutName);

	if (!LayoutName.IsEmpty() && LayoutName != TypedName) {
		ImGui::TextDisabled("Will save as: %s.json", TCHAR_TO_UTF8(*LayoutName));
	}

	// The button says Overwrite when a file with this name already exists
	if (ImGui::Button(bLayoutExists ? "Overwrite" : "Save")) {
		ConfirmIf(bLayoutExists, FLayoutConfirmRequest::Ask(TEXT("Overwrite?"),
			FString::Printf(TEXT("The saved layout \"%s\" is replaced by this one."), *LayoutName), TEXT("Overwrite"), [this](FString&) {
				if (ULayoutEditorSystem* LayoutNow = GetWorld()->GetSubsystem<ULayoutEditorSystem>()) {
					SaveLayout(*LayoutNow);
				}
				return true;
			}));
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!bLayoutExists);
	if (ImGui::Button("Load")) {
		// With no project open, Save saves under the name box, which now holds the layout being loaded: it would be
		// overwritten by this one. So no "Save and load" then
		const UProjectSystem* Projects = GetProjectSystem();
		const bool bCanSave = Projects && Projects->HasOpenProject();
		ConfirmLeave(FString::Printf(TEXT("Load \"%s\"?"), *LayoutName), TEXT("Load"), [this, LayoutName](FString&) {
			if (ULayoutEditorSystem* LayoutNow = GetWorld()->GetSubsystem<ULayoutEditorSystem>()) {
				// Loading destroys every placed object, so let go of the gizmo and selection first
				HideGizmoIfOnPlacedObject(*LayoutNow);
				SelectedActors.Reset();
				bSaveLoadFailed = !FLayoutSaveLoad::Load(*LayoutNow, LayoutName, SaveLoadMessage);
				SaveLoadMessageTime = FPlatformTime::Seconds();
			}
			return true;
		}, bCanSave);
	}
	ImGui::EndDisabled();

	ImGui::SameLine();
	if (ImGui::Button("Refresh")) {
		bSavedLayoutsDirty = true;
	}

	// Saved layouts: click one to put its name in the box
	if (ImGui::BeginListBox("##SavedLayouts", ImVec2(-FLT_MIN, 5.f * ImGui::GetTextLineHeightWithSpacing()))) {
		for (const FString& SavedLayout : SavedLayouts) {
			if (ImGui::Selectable(TCHAR_TO_UTF8(*SavedLayout), SavedLayout == LayoutName)) {
				FCStringAnsi::Strncpy(LayoutNameBuffer, TCHAR_TO_UTF8(*SavedLayout), UE_ARRAY_COUNT(LayoutNameBuffer));
			}
		}
		ImGui::EndListBox();
	}

	// Green when it worked, red when it failed
	if (!SaveLoadMessage.IsEmpty()) {
		const ImVec4 MessageColor = bSaveLoadFailed ? ImGuiTheme::FailureColor : ImGuiTheme::SuccessColor;
		ImGui::PushStyleColor(ImGuiCol_Text, MessageColor);
		ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*SaveLoadMessage));
		ImGui::PopStyleColor();
	}

	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	const UProjectSystem* Projects = UProjectSystem::Get(this);
	if (Projects && Projects->HasOpenProject() && !Projects->IsCurrentProjectStation()) {
		ImGui::TextWrapped("File > Save project saves to %s. Layouts saved here are separate copies.", TCHAR_TO_UTF8(*Projects->GetCurrentLayoutFile()));
	}
	ImGui::TextWrapped("Folder: %s", TCHAR_TO_UTF8(*FLayoutSaveLoad::GetLayoutDirectory()));
	if (!FolderUtils::IsSamePath(FLayoutSaveLoad::GetLayoutDirectory(), FLayoutSaveLoad::GetTeamLayoutDirectory())) {
		ImGui::TextWrapped("Also lists the team's layouts in %s; saving one keeps your own copy.", TCHAR_TO_UTF8(*FLayoutSaveLoad::GetTeamLayoutDirectory()));
	} else {
		// The editor saves into the team's folder, where every layout is a station
		ImGui::TextWrapped("Every layout saved here is a station: it's listed in the start menu and packaged into the .exe.");
	}
	ImGui::TextWrapped("Imported models are saved in <name>_Models next to the .json: copy both to share a layout.");
	ImGui::PopStyleColor();

	ImGui::End();
}

TStatId UImGuiSystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UImGuiSystem, STATGROUP_Tickables);
}

bool UImGuiSystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}
