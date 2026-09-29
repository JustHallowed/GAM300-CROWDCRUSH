// Fill out your copyright notice in the Description page of Project Settings.

#include "ImGuiSystem.h"

#include "Components/ActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "CrowdSettingsSubsystem.h"
#include "CrowdSimulationSubsystem.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LayoutEditorSystem.h"
#include "LayoutSaveLoad.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

#include <imgui.h>

DEFINE_LOG_CATEGORY_STATIC(LogImGuiSystem, Log, All);

namespace {
	constexpr double TraceDistance = 1000000.0; // 10 km
	const ImU32 HighlightColor = IM_COL32(255, 200, 50, 255);

	/** Turns Custom Depth on or off for every primitive of Actor, which adds or removes it from the selection outline */
	void SetOutlined(AActor* Actor, bool bOutlined) {
		if (!IsValid(Actor)) {
			return;
		}
		Actor->ForEachComponent<UPrimitiveComponent>(false, [bOutlined](UPrimitiveComponent* Primitive) {
			Primitive->SetRenderCustomDepth(bOutlined);
		});
	}

	// The transform gizmo is a Blueprint (BP_TransformGizmo, spawned by BP_CCPawn),
	// so it is driven through reflection using its Blueprint function and variable names.
	const TCHAR* GizmoClassPrefix = TEXT("BP_TransformGizmo");
	const FName GizmoActivateFunction(TEXT("ActivateGizmo"));
	const FName GizmoDeactivateFunction(TEXT("DeactivateGizmo"));
	const FName GizmoTargetVariable(TEXT("Target"));

	AActor* FindTransformGizmo(UWorld* World) {
		for (TActorIterator<AActor> It(World); It; ++It) {
			if (It->GetClass()->GetName().StartsWith(GizmoClassPrefix)) {
				return *It;
			}
		}
		return nullptr;
	}

	/** Calls BP_TransformGizmo::ActivateGizmo(Target Actor). */
	void ActivateGizmo(AActor* Gizmo, AActor* Target) {
		UFunction* Function = Gizmo ? Gizmo->FindFunction(GizmoActivateFunction) : nullptr;
		if (!Function || !Target) {
			return;
		}

		// Expect exactly one parameter that can hold Target; anything else means the Blueprint changed
		FObjectProperty* TargetParam = nullptr;
		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It) {
			TargetParam = CastField<FObjectProperty>(*It);
		}
		if (Function->NumParms != 1 || !TargetParam || !Target->IsA(TargetParam->PropertyClass)) {
			UE_LOG(LogImGuiSystem, Warning, TEXT("%s::ActivateGizmo no longer takes a single actor parameter, gizmo not moved"), *Gizmo->GetClass()->GetName());
			return;
		}

		uint8* Params = static_cast<uint8*>(FMemory_Alloca(Function->ParmsSize));
		FMemory::Memzero(Params, Function->ParmsSize);
		TargetParam->SetObjectPropertyValue_InContainer(Params, Target);
		Gizmo->ProcessEvent(Function, Params);
	}

	/** Calls BP_TransformGizmo::DeactivateGizmo(). */
	void DeactivateGizmo(AActor* Gizmo) {
		UFunction* Function = Gizmo ? Gizmo->FindFunction(GizmoDeactivateFunction) : nullptr;
		if (!Function) {
			return;
		}

		if (Function->NumParms != 0) {
			UE_LOG(LogImGuiSystem, Warning, TEXT("%s::DeactivateGizmo now takes parameters, gizmo not hidden"), *Gizmo->GetClass()->GetName());
			return;
		}

		Gizmo->ProcessEvent(Function, nullptr);
	}

	/** Reads the actor the gizmo is attached to. Returns false if its Target variable can't be read. */
	bool GetGizmoTarget(const AActor* Gizmo, const AActor*& OutTarget) {
		const FObjectProperty* TargetProperty = FindFProperty<FObjectProperty>(Gizmo->GetClass(), GizmoTargetVariable);
		if (!TargetProperty) {
			return false;
		}

		// Target may hold the actor itself or one of its components
		const UObject* Target = TargetProperty->GetObjectPropertyValue_InContainer(Gizmo);
		const UActorComponent* TargetComponent = Cast<UActorComponent>(Target);
		OutTarget = TargetComponent ? TargetComponent->GetOwner() : Cast<AActor>(Target);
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

void UImGuiSystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);

	UpdateSelectionOutline();

	const ImGui::FScopedContext ScopedContext;
	if (!ScopedContext) {
		return;
	}

#if !UE_BUILD_SHIPPING
	// Debug overlay: not shown in the final Shipping build
	ImGui::Begin("CrowdCrush");
	ImGui::Text("FPS: %.1f (%.2f ms)", DeltaTime > 0.f ? 1.f / DeltaTime : 0.f, DeltaTime * 1000.f);
	ImGui::Checkbox("Show ImGui demo window", &bShowDemoWindow);
	ImGui::End();

	if (bShowDemoWindow) {
		ImGui::ShowDemoWindow(&bShowDemoWindow);
	}
#endif

	if (ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>()) {
		HandleWorldInput(*Layout);
		DrawLayoutEditorWindow(*Layout);
		DrawSelectionHighlight(*Layout);
	}
}

void UImGuiSystem::HandleWorldInput(ULayoutEditorSystem& Layout) {
	const ImGuiIO& IO = ImGui::GetIO();

	// Delete key removes the selected object, unless the user is typing into an ImGui text field
	if (!IO.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
		DeleteWithGizmo(Layout, SelectedActor.Get());
	}

	// The mouse is over an ImGui window, so clicks belong to the UI
	if (IO.WantCaptureMouse) {
		return;
	}

	FVector Location;
	AActor* HitActor = nullptr;
	const bool bHit = TraceUnderMouse(Location, HitActor);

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
		// Clicking a placed object selects it, clicking anything else clears the selection.
		// BP_CCPawn handles the gizmo for world clicks itself, so only the list selection changes here.
		SelectedActor = (Layout.FindObject(HitActor) != INDEX_NONE) ? HitActor : nullptr;
	}
}

void UImGuiSystem::DrawLayoutEditorWindow(ULayoutEditorSystem& Layout) {
	ImGui::SetNextWindowSize(ImVec2(380.f, 700.f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin("Layout Editor")) {
		ImGui::End();
		return;
	}

	// Exit button (red), which asks first because anything not saved is lost
	ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.6f, 0.15f, 0.15f, 1.f));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.8f, 0.2f, 0.2f, 1.f));
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.9f, 0.1f, 0.1f, 1.f));
	if (ImGui::Button("Exit")) {
		ImGui::OpenPopup("Exit?");
	}
	ImGui::PopStyleColor(3);

	bool bExit = false;
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	if (ImGui::BeginPopupModal("Exit?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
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

	DrawSimulationSection();
	DrawAgentSettingsSection();

	const TArray<FLayoutObjectType>& Types = Layout.GetObjectTypes();

	// Palette: pick a type, then left-click in the world to place it
	ImGui::SeparatorText("Add");
	for (int32 TypeIndex = 0; TypeIndex < Types.Num(); ++TypeIndex) {
		if (TypeIndex > 0) {
			ImGui::SameLine();
		}

		const bool bActive = (PlacingTypeIndex == TypeIndex);
		if (bActive) {
			ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
		}

		if (ImGui::Button(TCHAR_TO_UTF8(*Types[TypeIndex].Name))) {
			// Clicking the active type again stops placing
			PlacingTypeIndex = bActive ? INDEX_NONE : TypeIndex;
		}

		if (bActive) {
			ImGui::PopStyleColor();
		}
	}

	ImGui::SliderFloat("Rotation", &PlacementYaw, 0.f, 360.f, "%.0f deg");

	if (Types.IsValidIndex(PlacingTypeIndex)) {
		ImGui::TextColored(ImVec4(1.f, 0.8f, 0.2f, 1.f), "Placing %s: left-click in the world", TCHAR_TO_UTF8(*Types[PlacingTypeIndex].Name));
		if (ImGui::Button("Stop placing")) {
			PlacingTypeIndex = INDEX_NONE;
		}
	} else {
		ImGui::TextDisabled("Pick a type, then left-click in the world");
	}

	// Object list
	const TArray<FLayoutObject>& Objects = Layout.GetObjects();
	ImGui::SeparatorText("Objects");
	ImGui::Text("%d placed", Objects.Num());
	if (Layout.GetWaypointCount() == 0) {
		ImGui::TextColored(ImVec4(1.f, 0.8f, 0.2f, 1.f), "No waypoints: agents have nowhere to walk");
	}

	// Deleted after the list is drawn so the array isn't changed while iterating it
	AActor* ActorToDelete = nullptr;

	if (ImGui::BeginTable("ObjectTable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.f, 250.f))) {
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
				const bool bSelected = (SelectedActor.Get() == Actor);
				if (ImGui::Selectable(TCHAR_TO_UTF8(*Object.Name), bSelected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
					SelectWithGizmo(Actor);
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

	ImGui::BeginDisabled(!SelectedActor.IsValid());
	if (ImGui::Button("Delete selected")) {
		ActorToDelete = SelectedActor.Get();
	}
	ImGui::EndDisabled();

	ImGui::SameLine();
	ImGui::BeginDisabled(Objects.IsEmpty());
	const bool bDeleteAll = ImGui::Button("Delete all");
	ImGui::EndDisabled();

	ImGui::TextDisabled("Click an object in the world to select it.\nThe Delete key removes the selected object.");

	DrawSaveLoadSection(Layout);

	ImGui::End();

	if (bDeleteAll) {
		DeleteAllWithGizmo(Layout);
	} else if (ActorToDelete) {
		DeleteWithGizmo(Layout, ActorToDelete);
	}

	if (bExit) {
		// Closes the program in the packaged .exe. In the editor it only stops Play.
		UKismetSystemLibrary::QuitGame(GetWorld(), GetWorld()->GetFirstPlayerController(), EQuitPreference::Quit, false);
	}
}

void UImGuiSystem::DrawSimulationSection() {
	ImGui::SeparatorText("Simulation");

	UCrowdSimulationSubsystem* Simulation = GetWorld()->GetSubsystem<UCrowdSimulationSubsystem>();
	if (!Simulation) {
		return;
	}

	// Pausing freezes the whole game world; the camera, gizmo and layout editing keep working
	const bool bPaused = Simulation->IsPaused();
	const ImVec4 ButtonColor = bPaused ? ImVec4(0.15f, 0.5f, 0.2f, 1.f) : ImVec4(0.6f, 0.45f, 0.1f, 1.f);
	ImGui::PushStyleColor(ImGuiCol_Button, ButtonColor);
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(ButtonColor.x + 0.15f, ButtonColor.y + 0.15f, ButtonColor.z + 0.15f, 1.f));
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(ButtonColor.x + 0.25f, ButtonColor.y + 0.25f, ButtonColor.z + 0.25f, 1.f));
	if (ImGui::Button(bPaused ? "Play" : "Pause", ImVec2(80.f, 0.f))) {
		Simulation->SetPaused(!bPaused);
	}
	ImGui::PopStyleColor(3);

	ImGui::SameLine();
	if (bPaused) {
		ImGui::TextColored(ImVec4(1.f, 0.8f, 0.2f, 1.f), "Paused");
	}
	else {
		ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.4f, 1.f), "Running");
	}
}

void UImGuiSystem::DrawAgentSettingsSection() {
	UCrowdSettingsSubsystem* SettingsSubsystem = GetWorld()->GetSubsystem<UCrowdSettingsSubsystem>();
	if (!SettingsSubsystem || !ImGui::CollapsingHeader("Agents", ImGuiTreeNodeFlags_DefaultOpen)) {
		return;
	}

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
}

void UImGuiSystem::DrawSelectionHighlight(const ULayoutEditorSystem& Layout) const {
	const AActor* Actor = SelectedActor.Get();
	const APlayerController* PlayerController = GetWorld()->GetFirstPlayerController();
	const int32 ObjectIndex = Layout.FindObject(Actor);
	if (!PlayerController || ObjectIndex == INDEX_NONE) {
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

	FVector Origin;
	FVector Extent;
	Actor->GetActorBounds(false, Origin, Extent);

	// Screen rectangle around the 8 corners of the object's bounding box, used to place the label
	FBox2D ScreenBox(ForceInit);
	for (int32 Corner = 0; Corner < 8; ++Corner) {
		const FVector Sign((Corner & 1) ? 1.0 : -1.0, (Corner & 2) ? 1.0 : -1.0, (Corner & 4) ? 1.0 : -1.0);

		FVector2D ScreenPoint;
		if (!PlayerController->ProjectWorldLocationToScreen(Origin + Extent * Sign, ScreenPoint)) {
			return; // Partly behind the camera
		}
		ScreenBox += ViewportScreenPos + ScreenPoint * PixelToImGui;
	}

	// Pass the viewport explicitly: with no argument ImGui uses the current window's viewport, which can be
	// a separate platform window outside the game view, so the box would be drawn there (or clipped away)
	ImDrawList* DrawList = ImGui::GetBackgroundDrawList(MainViewport);

	// Name centred above the object
	const auto Name = StringCast<UTF8CHAR>(*Layout.GetObjects()[ObjectIndex].Name);
	const char* NameText = reinterpret_cast<const char*>(Name.Get());
	const ImVec2 TextSize = ImGui::CalcTextSize(NameText);
	const ImVec2 TextPos((ScreenBox.Min.X + ScreenBox.Max.X - TextSize.x) * 0.5f, ScreenBox.Min.Y - TextSize.y - 2.f);
	DrawList->AddText(TextPos, HighlightColor, NameText);
}

void UImGuiSystem::UpdateSelectionOutline() {
	AActor* Selected = SelectedActor.Get();
	if (OutlinedActor.Get() == Selected) {
		return;
	}

	SetOutlined(OutlinedActor.Get(), false);
	SetOutlined(Selected, true);
	OutlinedActor = Selected;
}

bool UImGuiSystem::TraceUnderMouse(FVector& OutLocation, AActor*& OutActor) const {
	OutActor = nullptr;

	const APlayerController* PlayerController = GetWorld()->GetFirstPlayerController();
	FVector RayOrigin;
	FVector RayDirection;
	if (!PlayerController || !PlayerController->DeprojectMousePositionToWorld(RayOrigin, RayDirection)) {
		return false;
	}

	FHitResult Hit;
	if (GetWorld()->LineTraceSingleByChannel(Hit, RayOrigin, RayOrigin + RayDirection * TraceDistance, ECC_Visibility)) {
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
	SelectedActor = Actor;

	AActor* Gizmo = FindTransformGizmo(GetWorld());
	if (Actor) {
		ActivateGizmo(Gizmo, Actor);
	} else {
		DeactivateGizmo(Gizmo);
	}
}

void UImGuiSystem::DeleteWithGizmo(ULayoutEditorSystem& Layout, AActor* Actor) {
	if (Layout.FindObject(Actor) == INDEX_NONE) {
		return;
	}

	// Hide the gizmo first so it isn't left holding a destroyed actor
	if (AActor* Gizmo = FindTransformGizmo(GetWorld())) {
		const AActor* GizmoTarget = nullptr;
		if (!GetGizmoTarget(Gizmo, GizmoTarget) || GizmoTarget == Actor) {
			DeactivateGizmo(Gizmo);
		}
	}

	Layout.DeleteObject(Actor);
}

void UImGuiSystem::DeleteAllWithGizmo(ULayoutEditorSystem& Layout) {
	HideGizmoIfOnPlacedObject(Layout);
	Layout.DeleteAllObjects();
}

void UImGuiSystem::HideGizmoIfOnPlacedObject(const ULayoutEditorSystem& Layout) {
	if (AActor* Gizmo = FindTransformGizmo(GetWorld())) {
		const AActor* GizmoTarget = nullptr;
		if (!GetGizmoTarget(Gizmo, GizmoTarget) || Layout.FindObject(GizmoTarget) != INDEX_NONE) {
			DeactivateGizmo(Gizmo);
		}
	}
}

void UImGuiSystem::DrawSaveLoadSection(ULayoutEditorSystem& Layout) {
	ImGui::SeparatorText("Save / Load");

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
		bSaveLoadFailed = !FLayoutSaveLoad::Save(Layout, LayoutName, SaveLoadMessage);
		bSavedLayoutsDirty = true;
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!bLayoutExists);
	if (ImGui::Button("Load")) {
		// Loading destroys every placed object, so let go of the gizmo and selection first
		HideGizmoIfOnPlacedObject(Layout);
		SelectedActor = nullptr;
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
	ImGui::TextWrapped("Folder: %s", TCHAR_TO_UTF8(*FLayoutSaveLoad::GetLayoutDirectory()));
	ImGui::PopStyleColor();
}

TStatId UImGuiSystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UImGuiSystem, STATGROUP_Tickables);
}

bool UImGuiSystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}
