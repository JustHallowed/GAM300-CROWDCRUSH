#include "ImGuiSystem.h"
#include "Components/ActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "CrowdAudioSubsystem.h"
#include "CrowdSettingsSubsystem.h"
#include "CrowdSpawner.h"
#include "CrowdSimulationSubsystem.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PostProcessVolume.h"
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
#include "LayoutEditorSystem.h"
#include "LayoutSaveLoad.h"
#include "MainMenuGameMode.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeExit.h"
#include "ModelImportSubsystem.h"
#include "ProjectSystem.h"
#include "ThroughputTrigger.h"
#include "UObject/ConstructorHelpers.h"

#include <imgui.h>
#include <imgui_internal.h> // DockBuilder, to set up the default panel layout

DEFINE_LOG_CATEGORY_STATIC(LogImGuiSystem, Log, All);

namespace {
	constexpr double TraceDistance = 1000000.0; // 10 km
	const ImU32 HighlightColor = IM_COL32(255, 200, 50, 255);
	const ImVec4 WarningColor(1.f, 0.8f, 0.2f, 1.f);

	// Panel (window) names. Also the keys ImGui.ini saves their docked places under, so renaming one resets its place.
	const char* const PlaceWindowName = "Place";
	const char* const ObjectsWindowName = "Objects";
	const char* const AgentsWindowName = "Agents";
	const char* const LayoutsWindowName = "Layouts";
	const char* const PerformanceWindowName = "Performance";
	const char* const ExitPopupName = "Exit?";

	/** Draws a button in a solid colour, a bit lighter when hovered and pressed. */
	bool ColoredButton(const char* Label, const ImVec4& Color, const ImVec2& Size = ImVec2(0.f, 0.f)) {
		ImGui::PushStyleColor(ImGuiCol_Button, Color);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(Color.x + 0.15f, Color.y + 0.15f, Color.z + 0.15f, 1.f));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(Color.x + 0.25f, Color.y + 0.25f, Color.z + 0.25f, 1.f));
		const bool bPressed = ImGui::Button(Label, Size);
		ImGui::PopStyleColor(3);
		return bPressed;
	}

	/** Add palette tiles are this many button heights square */
	constexpr float TileSizeInFrameHeights = 3.f;

	/** Text as null-terminated UTF-8, as ImGui takes it */
	TArray<char> ToUtf8(const FString& Text) {
		const auto Converted = StringCast<UTF8CHAR>(*Text, Text.Len());
		TArray<char> Result(reinterpret_cast<const char*>(Converted.Get()), Converted.Length());
		Result.Add('\0');
		return Result;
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
	const FName PawnTargetVariable(TEXT("TargetActor"));
	const FName PawnGizmoVariable(TEXT("Gizmo"));
	const FName PawnGizmoMovedEvent(TEXT("OnGizmoMoved"));
	const FName PawnDeselectFunction(TEXT("Deselect"));
	const FName GizmoActivateFunction(TEXT("ActivateGizmo"));

	APawn* GetEditorPawn(const UWorld* World) {
		const APlayerController* PlayerController = World ? World->GetFirstPlayerController() : nullptr;
		return PlayerController ? PlayerController->GetPawn() : nullptr;
	}

	/** Puts the gizmo on Target the same way BP_CCPawn does when an object is clicked in the world. */
	void ActivateGizmo(APawn* Pawn, AActor* Target) {
		if (!Pawn || !Target) {
			return;
		}

		FObjectProperty* TargetProperty = FindFProperty<FObjectProperty>(Pawn->GetClass(), PawnTargetVariable);
		const FObjectProperty* GizmoProperty = FindFProperty<FObjectProperty>(Pawn->GetClass(), PawnGizmoVariable);
		UObject* Gizmo = GizmoProperty ? GizmoProperty->GetObjectPropertyValue_InContainer(Pawn) : nullptr;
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
		const FObjectProperty* GizmoProperty = Pawn ? FindFProperty<FObjectProperty>(Pawn->GetClass(), PawnGizmoVariable) : nullptr;
		const AActor* Gizmo = GizmoProperty ? Cast<AActor>(GizmoProperty->GetObjectPropertyValue_InContainer(Pawn)) : nullptr;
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
}

UImGuiSystem::UImGuiSystem() {
	// Loaded in the constructor so the material is always included in packaged builds
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> OutlineMaterial(TEXT("/Game/CrowdCrush/M_SelectionOutline.M_SelectionOutline"));
	SelectionOutlineMaterial = OutlineMaterial.Object;
}

void UImGuiSystem::OnWorldBeginPlay(UWorld& InWorld) {
	Super::OnWorldBeginPlay(InWorld);

	// A station level's layout is the named layout of the level's name, so the Layouts panel starts on it.
	// Project folders save into their folder with File > Save instead.
	const UProjectSystem* Projects = UProjectSystem::Get(&InWorld);
	if (Projects && Projects->IsCurrentProjectStationLevel()) {
		FCStringAnsi::Strncpy(LayoutNameBuffer, TCHAR_TO_UTF8(*Projects->GetCurrentProjectName()), UE_ARRAY_COUNT(LayoutNameBuffer));
	}
	Thumbnails = MakeUnique<FLayoutThumbnails>();

	if (UModelImportSubsystem* ModelImport = InWorld.GetSubsystem<UModelImportSubsystem>()) {
		ModelImport->OnModelImported.AddUObject(this, &UImGuiSystem::HandleModelImported);
	}
	if (ULayoutEditorSystem* Layout = InWorld.GetSubsystem<ULayoutEditorSystem>()) {
		Layout->OnObjectTypeRemoved.AddUObject(this, &UImGuiSystem::HandleObjectTypeRemoved);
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
	}

	// Give the whole window back to the 3D view, e.g. for the next level
	SetGameViewRect(FVector2f::ZeroVector, FVector2f::UnitVector);
	// Destroys the preview world along with the game world
	Thumbnails.Reset();

	Super::Deinitialize();
}

void UImGuiSystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);

	// The start menu is UMG; the editor is only for station levels
	if (Cast<AMainMenuGameMode>(GetWorld()->GetAuthGameMode())) return;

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

	ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>();
	if (!Layout) {
		return;
	}

	// The menu bar comes first: it takes its height off the top of the main viewport's work area, which the dockspace fills
	DrawMainMenuBar(*Layout);

	// Dockspace over the whole game window. Panels dock around its edges; the middle (central node) stays empty and
	// see-through, so the 3D view shows there and clicks in it go to the game. Nothing can be docked over the middle.
	const ImGuiID DockspaceId = ImGui::GetID("CrowdCrushDockSpace");
	if (bResetDockLayout || !ImGui::DockBuilderGetNode(DockspaceId)) {
		// First launch (nothing saved in ImGui.ini yet) or Window > Reset Layout
		BuildDefaultDockLayout(DockspaceId);
		bResetDockLayout = false;
	}
	ImGui::DockSpaceOverViewport(DockspaceId, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode | ImGuiDockNodeFlags_NoDockingOverCentralNode);
	FitGameViewToCentralNode(DockspaceId);

#if !UE_BUILD_SHIPPING
	if (bShowDemoWindow) {
		ImGui::ShowDemoWindow(&bShowDemoWindow);
	}
	if (bShowCrowdAudioWindow) {
		DrawCrowdAudioWindow();
	}
#endif

	HandleWorldInput(*Layout);
	DrawPlaceWindow(*Layout);
	DrawObjectsWindow(*Layout);
	DrawAgentSettingsWindow();
	DrawLayoutsWindow(*Layout);
	DrawPerformanceWindow();
	DrawExitPopup();
	DrawSelectionHighlight(*Layout);
}

void UImGuiSystem::DrawMainMenuBar(ULayoutEditorSystem& Layout) {
	if (!ImGui::BeginMainMenuBar()) {
		return;
	}

	if (ImGui::BeginMenu("File")) {
		// The open project, or (a level started directly) the layout named in the Layouts panel
		UProjectSystem* Projects = UProjectSystem::Get(this);
		if (Projects && Projects->HasOpenProject()) {
			if (ImGui::MenuItem(TCHAR_TO_UTF8(*FString::Printf(TEXT("Save project \"%s\""), *Projects->GetCurrentProjectName())))) {
				bSaveLoadFailed = !Projects->SaveCurrentProject(Layout, SaveLoadMessage);
				bSavedLayoutsDirty = true; // It may be one of the named layouts (station levels)
				bShowLayoutsWindow = true; // Shows the result message
			}
		} else {
			const FString LayoutName = FLayoutSaveLoad::CleanLayoutName(UTF8_TO_TCHAR(LayoutNameBuffer));
			if (ImGui::MenuItem(TCHAR_TO_UTF8(*FString::Printf(TEXT("Save \"%s\""), *LayoutName)), nullptr, false, !LayoutName.IsEmpty())) {
				SaveLayout(Layout);
				bShowLayoutsWindow = true; // Shows the result message
			}
		}
		if (ImGui::MenuItem("Save As / Load...")) {
			bShowLayoutsWindow = true;
			ImGui::SetWindowFocus(LayoutsWindowName);
		}
		// A station level saved in the .exe keeps the user's copy: this goes back to the team's layout
		if (Projects && Projects->CanRevertToTeamLayout() && ImGui::MenuItem("Revert to team layout")) {
			// Reopens the level; unsaved changes are lost, like Back to Menu
			if (!Projects->RevertToTeamLayout(SaveLoadMessage)) {
				bSaveLoadFailed = true;
				bShowLayoutsWindow = true; // Shows the message
			}
		}
		ImGui::Separator();
		if (ImGui::MenuItem("Back to Menu") && Projects) {
			// Unsaved changes are lost, like Exit
			Projects->ReturnToMenu();
		}
		if (ImGui::MenuItem("Exit")) {
			bOpenExitPopup = true;
		}
		ImGui::EndMenu();
	}

	if (ImGui::BeginMenu("Create")) {
		// Picks the type to place, the same as the buttons in the Place panel
		const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();
		for (int32 TypeIndex = 0; TypeIndex < Types.Num(); ++TypeIndex) {
			if (!Types[TypeIndex].bLevelObject && !Types[TypeIndex].bRemoved && ImGui::MenuItem(TCHAR_TO_UTF8(*Types[TypeIndex].Name), nullptr, PlacingTypeIndex == TypeIndex)) {
				PlacingTypeIndex = (PlacingTypeIndex == TypeIndex) ? INDEX_NONE : TypeIndex;
			}
		}
		ImGui::Separator();
		if (ImGui::MenuItem("Stop placing", nullptr, false, PlacingTypeIndex != INDEX_NONE)) {
			PlacingTypeIndex = INDEX_NONE;
		}
		ImGui::EndMenu();
	}

	if (ImGui::BeginMenu("Window")) {
		ImGui::MenuItem(PlaceWindowName, nullptr, &bShowPlaceWindow);
		ImGui::MenuItem(ObjectsWindowName, nullptr, &bShowObjectsWindow);
		ImGui::MenuItem(AgentsWindowName, nullptr, &bShowAgentsWindow);
		ImGui::MenuItem(LayoutsWindowName, nullptr, &bShowLayoutsWindow);
		ImGui::MenuItem(PerformanceWindowName, nullptr, &bShowPerformanceWindow);
#if !UE_BUILD_SHIPPING
		ImGui::Separator();
		ImGui::MenuItem("ImGui demo", nullptr, &bShowDemoWindow);
		ImGui::MenuItem("Crowd audio reverb", nullptr, &bShowCrowdAudioWindow);
#endif
		ImGui::Separator();
		if (ImGui::MenuItem("Reset Layout")) {
			bShowPlaceWindow = bShowObjectsWindow = bShowAgentsWindow = bShowLayoutsWindow = bShowPerformanceWindow = true;
			bResetDockLayout = true;
		}
		ImGui::EndMenu();
	}

	ImGui::Separator();
	DrawPlayPauseButton();
	ImGui::Separator();
	if (ColoredButton("Exit", ImVec4(0.6f, 0.15f, 0.15f, 1.f))) {
		bOpenExitPopup = true;
	}

	ImGui::EndMainMenuBar();
}

void UImGuiSystem::BuildDefaultDockLayout(ImGuiID DockspaceId) {
	const ImGuiViewport* MainViewport = ImGui::GetMainViewport();

	ImGui::DockBuilderRemoveNode(DockspaceId);
	ImGui::DockBuilderAddNode(DockspaceId, ImGuiDockNodeFlags_DockSpace);
	ImGui::DockBuilderSetNodeSize(DockspaceId, MainViewport->WorkSize);

	// Panel column on the right (split into top and bottom); the rest of the screen is the 3D view
	ImGuiID Middle = DockspaceId;
	ImGuiID Right = ImGui::DockBuilderSplitNode(Middle, ImGuiDir_Right, 0.2f, nullptr, &Middle);
	const ImGuiID RightBottom = ImGui::DockBuilderSplitNode(Right, ImGuiDir_Down, 0.42f, nullptr, &Right);

	// Docking order is the tab order
	ImGui::DockBuilderDockWindow(AgentsWindowName, Right);
	ImGui::DockBuilderDockWindow(ObjectsWindowName, Right);
	ImGui::DockBuilderDockWindow(LayoutsWindowName, RightBottom);
	ImGui::DockBuilderDockWindow(PlaceWindowName, RightBottom);
	ImGui::DockBuilderFinish(DockspaceId);

	// Performance in the top-left corner of the 3D view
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

	// Delete key removes the selected objects, unless the user is typing into an ImGui text field
	if (!IO.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
		DeleteSelectedWithGizmo(Layout);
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

	FVector Location;
	AActor* HitActor = nullptr;
	const bool bHit = TraceUnderMouse(Location, HitActor, PlacingTypeIndex != INDEX_NONE);

	if (PlacingTypeIndex != INDEX_NONE) {
		const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();
		if (Types.IsValidIndex(PlacingTypeIndex)) {
			ImGui::SetTooltip("Click to place %s", TCHAR_TO_UTF8(*Types[PlacingTypeIndex].Name));
		}

		if (bHit && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
			// Put the gizmo straight onto the new object so it can be moved right away
			SelectWithGizmo(Layout.SpawnObject(PlacingTypeIndex, Location, PlacementYaw));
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
				SelectedActors.Add(ClickedObject);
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

void UImGuiSystem::DrawPlaceWindow(ULayoutEditorSystem& Layout) {
	if (!bShowPlaceWindow) {
		return;
	}
	if (!ImGui::Begin(PlaceWindowName, &bShowPlaceWindow)) {
		ImGui::End();
		return;
	}

	// Palette: pick a type, then left-click in the world to place it
	const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();
	UModelImportSubsystem* ModelImport = GetWorld()->GetSubsystem<UModelImportSubsystem>();
	const ImGuiStyle& Style = ImGui::GetStyle();
	// Square tiles: a preview picture with the name under it, side by side, wrapping at the panel's width.
	// Sizes follow the font, so they scale with DPI.
	const float TileSize = ImGui::GetFrameHeight() * TileSizeInFrameHeights;
	const float TilePadding = FMath::Max(1.f, FMath::RoundToFloat(ImGui::GetFontSize() * 0.15f));
	const float RightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
	ImDrawList* DrawList = ImGui::GetWindowDrawList();
	bool bFirstTile = true;
	for (int32 TypeIndex = 0; TypeIndex < Types.Num(); ++TypeIndex) {
		// Level objects were already in the map; they can't be placed. Removed imported models are gone.
		if (Types[TypeIndex].bLevelObject || Types[TypeIndex].bRemoved) {
			continue;
		}

		const bool bRemovable = ModelImport && ModelImport->IsImportedType(TypeIndex);
		if (!bFirstTile && ImGui::GetItemRectMax().x + Style.ItemSpacing.x + TileSize <= RightEdge) {
			ImGui::SameLine();
		}
		bFirstTile = false;

		ImGui::PushID(TypeIndex);
		const bool bActive = (PlacingTypeIndex == TypeIndex);
		const FTileLabel& Label = GetTileLabel(TypeIndex, Types[TypeIndex].Name, TileSize);
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(TilePadding, TilePadding));

		ImGui::BeginGroup();
		const ImVec2 TileMin = ImGui::GetCursorScreenPos();
		// Blank until the picture is rendered (at most one per frame)
		bool bClicked;
		if (UTexture2D* Thumbnail = Thumbnails ? Thumbnails->FindOrRender(TypeIndex, Types[TypeIndex]) : nullptr) {
			const float ImageSize = TileSize - TilePadding * 2.f;
			bClicked = ImGui::ImageButton("##Tile", Thumbnail, ImVec2(ImageSize, ImageSize));
		} else {
			bClicked = ImGui::Button("##Tile", ImVec2(TileSize, TileSize));
		}
		if (bClicked) {
			// Clicking the active type again stops placing
			PlacingTypeIndex = bActive ? INDEX_NONE : TypeIndex;
		}
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
			if (bRemovable) {
				ImGui::SetTooltip("%s\nRight-click to remove", Label.FullText.GetData());
			} else {
				ImGui::SetTooltip("%s", Label.FullText.GetData());
			}
		}
		// Imported models can be removed from the tile's right-click menu (drawn below, asks first).
		// ImGui's helper opens it on release and also while another tile's menu is open.
		if (bRemovable) {
			ImGui::OpenPopupOnItemClick("TileMenu", ImGuiPopupFlags_MouseButtonRight);
		}
		const ImVec2 TileMax = ImGui::GetItemRectMax();
		if (bActive) {
			DrawList->AddRect(TileMin, TileMax, HighlightColor, Style.FrameRounding, TilePadding);
		}

		// Name under the tile, centred
		ImGui::SetCursorScreenPos(ImVec2(TileMin.x + FMath::Max(0.f, (TileSize - Label.ShortWidth) * 0.5f), TileMax.y + Style.ItemInnerSpacing.y));
		ImGui::TextUnformatted(Label.ShortText.GetData());
		ImGui::EndGroup();

		ImGui::PopStyleVar();

		// After the tile's smaller padding is popped, so the menu looks like ImGui's other menus
		bool bRemoveClicked = false;
		if (ImGui::BeginPopup("TileMenu")) {
			bRemoveClicked = ImGui::MenuItem("Remove...");
			ImGui::EndPopup();
		}
		// Opened here, not inside the menu, so it's in the same ID scope as DrawRemoveModelPopup below
		if (bRemoveClicked) {
			RemovingTypeIndex = TypeIndex;
			ImGui::OpenPopup("Remove model?");
		}

		// Inside the ID scope so OpenPopup above finds it. Removing the model drops its TileLabels entry, so Label
		// must not be used after this.
		if (bRemovable && RemovingTypeIndex == TypeIndex) {
			DrawRemoveModelPopup(Layout, *ModelImport);
		}
		ImGui::PopID();
	}

	ImGui::SliderFloat("Rotation", &PlacementYaw, 0.f, 360.f, "%.0f deg");

	if (Types.IsValidIndex(PlacingTypeIndex)) {
		const FTileLabel& PlacingLabel = GetTileLabel(PlacingTypeIndex, Types[PlacingTypeIndex].Name, TileSize);
		ImGui::TextColored(WarningColor, "Placing %s: left-click in the world", PlacingLabel.FullText.GetData());
		if (ImGui::Button("Stop placing")) {
			PlacingTypeIndex = INDEX_NONE;
		}
	} else {
		ImGui::TextDisabled("Pick a type, then left-click in the world");
	}

	if (Layout.GetWaypointCount() == 0) {
		ImGui::TextColored(WarningColor, "No waypoints: agents have nowhere to walk");
	}

	// Imported models become new tiles above (and placing starts, see HandleModelImported).
	// They are kept in Saved/ImportedModels and are there again on the next start.
	if (ModelImport) {
		ImGui::Separator();
		if (ImGui::Button("Import model...")) {
			FString Path;
			if (ModelImport->OpenFileDialog(Path)) {
				ModelImport->ImportModel(Path);
			}
		}
		ImGui::SameLine();
		// Not onto an ImGui window: ImGui takes the mouse there, so the drop doesn't reach the game
		ImGui::TextDisabled("or drag a .gltf/.glb onto the world view");

		if (!ModelImport->GetLastMessage().IsEmpty()) {
			// Wrapped: messages about several files or the cache can be longer than the panel is wide
			const ImVec4 Color = ModelImport->IsLastMessageError() ? ImVec4(1.f, 0.4f, 0.4f, 1.f) : ImVec4(0.4f, 1.f, 0.4f, 1.f);
			ImGui::PushStyleColor(ImGuiCol_Text, Color);
			ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*ModelImport->GetLastMessage()));
			ImGui::PopStyleColor();
		}
	}

	ImGui::End();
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
	ImGui::SetItemTooltip("Click an object in the world or in this list to select it.\nCtrl+click (in the world or the list) to select several.\nThe Delete key removes the selected objects.");

	// A gate's or spawner's settings are only shown when it is the only object selected
	if (SelectedActors.Num() == 1) {
		if (AThroughputTrigger* Gate = Cast<AThroughputTrigger>(GetPrimarySelection())) {
			DrawSelectedGateSettings(*Gate);
		} else if (ACrowdSpawner* Spawner = Cast<ACrowdSpawner>(GetPrimarySelection())) {
			DrawSelectedSpawnerSettings(*Spawner);
		}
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
		Clipper.Begin(Objects.Num());
		while (Clipper.Step()) {
			for (int32 Row = Clipper.DisplayStart; Row < Clipper.DisplayEnd; ++Row) {
				const FLayoutObject& Object = Objects[Row];
				AActor* Actor = Object.Actor;

				ImGui::PushID(Row);
				ImGui::TableNextRow();

				ImGui::TableNextColumn();
				if (ImGui::Selectable(TCHAR_TO_UTF8(*Object.Name), IsSelected(Actor), ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
					if (IsCtrlDown()) {
						ToggleSelectWithGizmo(Actor);
					} else {
						SelectWithGizmo(Actor);
					}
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
	ImGui::SeparatorText("Throughput gate");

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

void UImGuiSystem::DrawSelectedSpawnerSettings(ACrowdSpawner& Spawner) {
	ImGui::SeparatorText("Crowd spawner");

	ImGui::Text("%d agents", Spawner.GetAgentCount());
	ImGui::SameLine();
	if (ImGui::SmallButton("Respawn")) {
		Spawner.Respawn();
	}
	ImGui::SetItemTooltip("Removes this spawner's agents and spawns them again around where it is now, within the spawn radius.");

	// Only the number is changed while dragging; agents are added or removed once the field is let go, not every frame
	ImGui::DragInt("Agents", &Spawner.NumberOfAgents, 1.f, 0, 5000, "%d", ImGuiSliderFlags_AlwaysClamp);
	if (ImGui::IsItemDeactivatedAfterEdit()) {
		Spawner.SetNumberOfAgents(Spawner.NumberOfAgents);
	}
	ImGui::SetItemTooltip("Drag, or double-click to type. Agents are added or removed when you let go.");

	float RadiusMetres = Spawner.SpawnRadius / 100.f;
	if (ImGui::SliderFloat("Spawn radius", &RadiusMetres, 1.f, 50.f, "%.1f m", ImGuiSliderFlags_AlwaysClamp)) {
		Spawner.SpawnRadius = RadiusMetres * 100.f;
	}
	ImGui::SetItemTooltip("Agents start at random walkable spots within this distance (the circle on the floor).\nApplies to agents added from now on: press Respawn to spread out the current ones.");

	if (!Spawner.IsOnNavmesh()) {
		ImGui::TextColored(WarningColor, "Not on the walkable floor: it can't spawn agents here");
	}
	ImGui::Separator();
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

void UImGuiSystem::DrawExitPopup() {
	if (bOpenExitPopup) {
		ImGui::OpenPopup(ExitPopupName);
		bOpenExitPopup = false;
	}

	bool bExit = false;
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	if (ImGui::BeginPopupModal(ExitPopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::Text("Unsaved changes will be lost.\nSave your layout first if needed.");
		if (ImGui::Button("Exit")) {
			bExit = true;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) {
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}

	if (bExit) {
		// Closes the program in the packaged .exe. In the editor it only stops Play.
		UKismetSystemLibrary::QuitGame(GetWorld(), GetWorld()->GetFirstPlayerController(), EQuitPreference::Quit, false);
	}
}

void UImGuiSystem::DrawPlayPauseButton() {
	UCrowdSimulationSubsystem* Simulation = GetWorld()->GetSubsystem<UCrowdSimulationSubsystem>();
	if (!Simulation) {
		return;
	}

	// Pausing freezes the whole game world; the camera, gizmo and layout editing keep working
	const bool bPaused = Simulation->IsPaused();
	const ImVec4 ButtonColor = bPaused ? ImVec4(0.15f, 0.5f, 0.2f, 1.f) : ImVec4(0.6f, 0.45f, 0.1f, 1.f);
	if (ColoredButton(bPaused ? "Play" : "Pause", ButtonColor, ImVec2(60.f, 0.f))) {
		Simulation->SetPaused(!bPaused);
	}

	if (bPaused) {
		ImGui::TextColored(WarningColor, "Paused");
	} else {
		ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.4f, 1.f), "Running");
	}
}

void UImGuiSystem::DrawAgentSettingsWindow() {
	UCrowdSettingsSubsystem* SettingsSubsystem = GetWorld()->GetSubsystem<UCrowdSettingsSubsystem>();
	if (!SettingsSubsystem || !bShowAgentsWindow) {
		return;
	}
	if (!ImGui::Begin(AgentsWindowName, &bShowAgentsWindow)) {
		ImGui::End();
		return;
	}

	// Every spawner's agents, so the cost of adding spawners can be watched
	int32 AgentCount = 0;
	int32 SpawnerCount = 0;
	for (TActorIterator<ACrowdSpawner> It(GetWorld()); It; ++It) {
		AgentCount += It->GetAgentCount();
		++SpawnerCount;
	}
	ImGui::Text("%d agents from %d spawner%s", AgentCount, SpawnerCount, SpawnerCount == 1 ? "" : "s");
	ImGui::Separator();

	// Edited on a copy and applied in one go, so the subsystem can keep the values valid (e.g. max wait >= min wait)
	FCrowdSettings Settings = SettingsSubsystem->GetSettings();
	bool bChanged = false;

	bChanged |= ImGui::SliderFloat("Walking speed", &Settings.WalkingSpeed, 0.5f, 2.f, "%.2f m/s");
	ImGui::SetItemTooltip("Average walking speed. Each agent keeps its own +/-10%% variation.\nCapped at 2 m/s (MaxSpeed in DA_CrowdAgent).");

	bChanged |= ImGui::DragFloatRange2("Waiting time", &Settings.MinWaitTime, &Settings.MaxWaitTime, 0.1f, 0.f, 30.f, "%.1f s", "%.1f s", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip("Shortest and longest time an agent waits at a waypoint. Applies from their next arrival.");

	bChanged |= ImGui::SliderFloat("Arrival spread", &Settings.ArrivalSpread, 0.f, 5.f, "%.1f m");
	ImGui::SetItemTooltip("Agents stop at their own random spot within this distance of the waypoint.\nApplies to paths started after the change.");

	bChanged |= ImGui::SliderFloat("Lane spread", &Settings.LaneSpread, 0.f, 3.f, "%.1f m");
	ImGui::SetItemTooltip("How far sideways from the shortest line each agent's own lane can be.\nApplies to paths started after the change.");

	bChanged |= ImGui::SliderFloat("Personal space", &Settings.PersonalSpace, 0.15f, 0.6f, "%.2f m");
	ImGui::SetItemTooltip("Body radius: no two agents come closer than twice this. 0.28 m is about shoulder width.");

	if (bChanged) {
		SettingsSubsystem->SetSettings(Settings);
	}

	if (ImGui::Button("Reset agent settings")) {
		SettingsSubsystem->ResetSettings();
	}

	ImGui::End();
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

void UImGuiSystem::DrawSelectionHighlight(const ULayoutEditorSystem& Layout) const {
	const APlayerController* PlayerController = GetWorld()->GetFirstPlayerController();
	if (!PlayerController || SelectedActors.IsEmpty()) {
		return;
	}

	int32 ViewportWidth = 0;
	int32 ViewportHeight = 0;
	PlayerController->GetViewportSize(ViewportWidth, ViewportHeight);
	if (ViewportWidth <= 0 || ViewportHeight <= 0) {
		return;
	}

	// Viewport pixels to ImGui coordinates (they differ when DPI scaling is applied).
	// The ImGui plugin enables multi-viewports, so ImGui coordinates are desktop-screen coordinates:
	// offset by where the game viewport sits on screen (e.g. inside the editor window during PIE).
	ImGuiViewport* MainViewport = ImGui::GetMainViewport();
	const FVector2D ViewportScreenPos(MainViewport->Pos.x, MainViewport->Pos.y);
	const FVector2D PixelToImGui(MainViewport->Size.x / ViewportWidth, MainViewport->Size.y / ViewportHeight);

	// Pass the viewport explicitly: with no argument ImGui uses the current window's viewport, which can be
	// a separate platform window outside the game view, so the box would be drawn there (or clipped away)
	ImDrawList* DrawList = ImGui::GetBackgroundDrawList(MainViewport);

	for (const TWeakObjectPtr<AActor>& SelectedActor : SelectedActors) {
		const AActor* Actor = SelectedActor.Get();
		const int32 ObjectIndex = Layout.FindObject(Actor);
		if (ObjectIndex == INDEX_NONE) {
			continue;
		}

		// A spawner's agents start within its spawn radius: show it as a circle on the floor
		if (const ACrowdSpawner* Spawner = Cast<ACrowdSpawner>(Actor)) {
			constexpr int32 CircleSegments = 64;
			const FVector Centre = Spawner->GetActorLocation();
			TArray<ImVec2, TInlineAllocator<CircleSegments + 1>> Points;
			auto DrawPoints = [&Points, DrawList]() {
				if (Points.Num() > 1) {
					DrawList->AddPolyline(Points.GetData(), Points.Num(), HighlightColor, 2.f);
				}
				Points.Reset();
			};
			for (int32 Segment = 0; Segment <= CircleSegments; ++Segment) {
				const double Angle = UE_TWO_PI * Segment / CircleSegments;
				const FVector Point = Centre + Spawner->SpawnRadius * FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
				FVector2D ScreenPoint;
				if (PlayerController->ProjectWorldLocationToScreen(Point, ScreenPoint)) {
					const FVector2D ImGuiPoint = ViewportScreenPos + ScreenPoint * PixelToImGui;
					Points.Emplace(float(ImGuiPoint.X), float(ImGuiPoint.Y));
				} else {
					// Behind the camera: end the line here and start a new one where the circle comes back into view
					DrawPoints();
				}
			}
			DrawPoints();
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
			bOnScreen = PlayerController->ProjectWorldLocationToScreen(Origin + Extent * Sign, ScreenPoint); // False when partly behind the camera
			ScreenBox += ViewportScreenPos + ScreenPoint * PixelToImGui;
		}
		if (!bOnScreen) {
			continue;
		}

		// Name centred above the object
		const auto Name = StringCast<UTF8CHAR>(*Layout.GetObjects()[ObjectIndex].Name);
		const char* NameText = reinterpret_cast<const char*>(Name.Get());
		const ImVec2 TextSize = ImGui::CalcTextSize(NameText);
		const ImVec2 TextPos((ScreenBox.Min.X + ScreenBox.Max.X - TextSize.x) * 0.5f, ScreenBox.Min.Y - TextSize.y - 2.f);
		DrawList->AddText(TextPos, HighlightColor, NameText);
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

bool UImGuiSystem::TraceUnderMouse(FVector& OutLocation, AActor*& OutActor, bool bIgnoreGates) const {
	OutActor = nullptr;

	const APlayerController* PlayerController = GetWorld()->GetFirstPlayerController();
	FVector RayOrigin;
	FVector RayDirection;
	if (!PlayerController || !PlayerController->DeprojectMousePositionToWorld(RayOrigin, RayDirection)) {
		return false;
	}

	// Gates block Visibility traces so they can be clicked
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ImGuiTraceUnderMouse));
	if (bIgnoreGates) {
		TArray<AThroughputTrigger*> Gates;
		AThroughputTrigger::GetTriggers(GetWorld(), Gates);
		for (const AThroughputTrigger* Gate : Gates) {
			QueryParams.AddIgnoredActor(Gate);
		}
	}

	FHitResult Hit;
	if (GetWorld()->LineTraceSingleByChannel(Hit, RayOrigin, RayOrigin + RayDirection * TraceDistance, ECC_Visibility, QueryParams)) {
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
		SelectedActors.Add(Actor);
	}
	MoveGizmoTo(Actor);
}

void UImGuiSystem::ToggleSelectWithGizmo(AActor* Actor) {
	if (!Actor) {
		return;
	}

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

AActor* UImGuiSystem::GetPrimarySelection() const {
	return SelectedActors.IsEmpty() ? nullptr : SelectedActors.Last().Get();
}

bool UImGuiSystem::IsSelected(const AActor* Actor) const {
	return Actor && SelectedActors.Contains(Actor);
}

void UImGuiSystem::DeleteWithGizmo(ULayoutEditorSystem& Layout, AActor* Actor) {
	if (Layout.FindObject(Actor) == INDEX_NONE) {
		return;
	}

	// Hide the gizmo first so it isn't left holding a destroyed actor
	HideGizmoIf([Actor](const AActor* GizmoTarget) { return GizmoTarget == Actor; });
	Layout.DeleteObject(Actor);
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
	const TArray<TWeakObjectPtr<AActor>> ToDelete = SelectedActors;
	SelectedActors.Reset();
	for (const TWeakObjectPtr<AActor>& Actor : ToDelete) {
		DeleteWithGizmo(Layout, Actor.Get());
	}
}

void UImGuiSystem::DeleteAllWithGizmo(ULayoutEditorSystem& Layout) {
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
	// A model imported from the button or by drag-and-drop is ready to place straight away
	PlacingTypeIndex = TypeIndex;
}

void UImGuiSystem::HandleObjectTypeRemoved(int32 TypeIndex) {
	if (PlacingTypeIndex == TypeIndex) {
		PlacingTypeIndex = INDEX_NONE;
	}
	if (Thumbnails) {
		Thumbnails->Remove(TypeIndex);
	}
	TileLabels.Remove(TypeIndex);

	// Only if the gizmo is on an object of this type: its objects are about to be destroyed, the rest stay
	if (const ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>()) {
		HideGizmoIf([Layout, TypeIndex](const AActor* GizmoTarget) {
			const int32 ObjectIndex = Layout->FindObject(GizmoTarget);
			return ObjectIndex != INDEX_NONE && Layout->GetObjects()[ObjectIndex].TypeIndex == TypeIndex;
		});
	}
}

const UImGuiSystem::FTileLabel& UImGuiSystem::GetTileLabel(int32 TypeIndex, const FString& Name, float MaxWidth) {
	FTileLabel& Label = TileLabels.FindOrAdd(TypeIndex);
	// FullText always holds at least the null terminator once built, so an empty one is a new entry
	if (Label.Name == Name && Label.MaxWidth == MaxWidth && !Label.FullText.IsEmpty()) {
		return Label;
	}

	Label.Name = Name;
	Label.MaxWidth = MaxWidth;
	Label.FullText = ToUtf8(Name);
	Label.ShortText = Label.FullText;

	const char* Begin = Label.FullText.GetData();
	const char* End = Begin + Label.FullText.Num() - 1;
	if (ImGui::CalcTextSize(Begin, End).x > MaxWidth) {
		// Cut where the text plus "..." still fits. ImGui measures whole UTF-8 characters, so none is split.
		static const char Ellipsis[] = "...";
		const float EllipsisWidth = ImGui::CalcTextSize(Ellipsis).x;
		const char* Cut = Begin;
		ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FMath::Max(0.f, MaxWidth - EllipsisWidth), 0.f, Begin, End, &Cut);
		Label.ShortText = TArray<char>(Begin, static_cast<int32>(Cut - Begin));
		Label.ShortText.Append(Ellipsis, UE_ARRAY_COUNT(Ellipsis));	// with its null terminator
	}
	Label.ShortWidth = ImGui::CalcTextSize(Label.ShortText.GetData()).x;
	return Label;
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
		ImGui::TextColored(ImVec4(1.f, 0.8f, 0.2f, 1.f), "%s: bottom is off the floor, it may miss agents.\nMove it down or make it taller.", TCHAR_TO_UTF8(**Name));
	}

	if (ImGui::Button("Reset counts")) {
		for (const FGateRow& Row : Rows) {
			Row.Gate->ResetCounts();
		}
	}
	ImGui::TextDisabled("Only agents walking along the green arrow are counted.\nScale a gate with the gizmo to cover the whole opening.");
}

void UImGuiSystem::SaveLayout(ULayoutEditorSystem& Layout) {
	const FString LayoutName = FLayoutSaveLoad::CleanLayoutName(UTF8_TO_TCHAR(LayoutNameBuffer));
	bSaveLoadFailed = !FLayoutSaveLoad::Save(Layout, LayoutName, SaveLoadMessage);
	bSavedLayoutsDirty = true;
}

void UImGuiSystem::DrawLayoutsWindow(ULayoutEditorSystem& Layout) {
	if (!bShowLayoutsWindow) {
		return;
	}
	if (!ImGui::Begin(LayoutsWindowName, &bShowLayoutsWindow)) {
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
		SaveLayout(Layout);
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!bLayoutExists);
	if (ImGui::Button("Load")) {
		// Loading destroys every placed object, so let go of the gizmo and selection first
		HideGizmoIfOnPlacedObject(Layout);
		SelectedActors.Reset();
		bSaveLoadFailed = !FLayoutSaveLoad::Load(Layout, LayoutName, SaveLoadMessage);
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
		const ImVec4 MessageColor = bSaveLoadFailed ? ImVec4(1.f, 0.4f, 0.4f, 1.f) : ImVec4(0.5f, 1.f, 0.5f, 1.f);
		ImGui::PushStyleColor(ImGuiCol_Text, MessageColor);
		ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*SaveLoadMessage));
		ImGui::PopStyleColor();
	}

	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	const UProjectSystem* Projects = UProjectSystem::Get(this);
	if (Projects && Projects->HasOpenProject() && !Projects->IsCurrentProjectStationLevel()) {
		ImGui::TextWrapped("File > Save project saves to %s. Layouts saved here are separate copies.", TCHAR_TO_UTF8(*Projects->GetCurrentLayoutFile()));
	}
	ImGui::TextWrapped("Folder: %s", TCHAR_TO_UTF8(*FLayoutSaveLoad::GetLayoutDirectory()));
	if (!FolderUtils::IsSamePath(FLayoutSaveLoad::GetLayoutDirectory(), FLayoutSaveLoad::GetTeamLayoutDirectory())) {
		ImGui::TextWrapped("Also lists the team's layouts in %s; saving one keeps your own copy.", TCHAR_TO_UTF8(*FLayoutSaveLoad::GetTeamLayoutDirectory()));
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
