// Fill out your copyright notice in the Description page of Project Settings.

#include "ImGuiSystem.h"

#include "Components/ActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "CrowdAudioSubsystem.h"
#include "CrowdSettingsSubsystem.h"
#include "CrowdSimulationSubsystem.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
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

	// Keep every ImGui window inside the game window. The plugin turns multi-viewports on, which lets windows
	// be dragged out as separate OS windows and saves their positions in desktop space, so they turned up
	// somewhere else whenever the game window moved. In single-viewport mode positions are relative to the
	// game window and are saved to Saved/Config/<Platform>/ImGui.ini, so a window stays where it was dragged.
	ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_ViewportsEnable;

#if !UE_BUILD_SHIPPING
	// Debug overlay: not shown in the final Shipping build
	const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(ImVec2(MainViewport->WorkPos.x + 10.f, MainViewport->WorkPos.y + 10.f), ImGuiCond_FirstUseEver);
	ImGui::Begin("CrowdCrush");
	ImGui::Text("FPS: %.1f (%.2f ms)", DeltaTime > 0.f ? 1.f / DeltaTime : 0.f, DeltaTime * 1000.f);
	ImGui::Checkbox("Show ImGui demo window", &bShowDemoWindow);
	ImGui::Checkbox("Show crowd audio reverb window", &bShowCrowdAudioWindow);
	ImGui::End();

	if (bShowDemoWindow) {
		ImGui::ShowDemoWindow(&bShowDemoWindow);
	}
	if (bShowCrowdAudioWindow) {
		DrawCrowdAudioWindow();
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
		// Level objects (floors, ramps...) are only selected from the list, so clicking the ground doesn't grab the floor.
		// BP_CCPawn handles the gizmo for world clicks itself, so only the list selection changes here.
		SelectedActor = (Layout.FindObject(HitActor) != INDEX_NONE && !Layout.IsLevelObject(HitActor)) ? HitActor : nullptr;
	}
}

void UImGuiSystem::DrawLayoutEditorWindow(ULayoutEditorSystem& Layout) {
	// First launch only: top-right corner of the game window. After that ImGui.ini remembers where it was dragged.
	const ImGuiViewport* MainViewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(ImVec2(MainViewport->WorkPos.x + MainViewport->WorkSize.x - 10.f, MainViewport->WorkPos.y + 10.f), ImGuiCond_FirstUseEver, ImVec2(1.f, 0.f));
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
	if (ImGui::CollapsingHeader("Add", ImGuiTreeNodeFlags_DefaultOpen)) {
		bool bFirstButton = true;
		for (int32 TypeIndex = 0; TypeIndex < Types.Num(); ++TypeIndex) {
			// Level objects were already in the map; they can't be placed
			if (Types[TypeIndex].bLevelObject) {
				continue;
			}

			if (!bFirstButton) {
				ImGui::SameLine();
			}
			bFirstButton = false;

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
	}

	// Outside the Objects section so it still shows while that section is collapsed
	if (Layout.GetWaypointCount() == 0) {
		ImGui::TextColored(ImVec4(1.f, 0.8f, 0.2f, 1.f), "No waypoints: agents have nowhere to walk");
	}

	// Object list. Deleted after the list is drawn so the array isn't changed while iterating it
	AActor* ActorToDelete = nullptr;
	bool bDeleteAll = false;
	const TArray<FLayoutObject>& Objects = Layout.GetObjects();
	// The count is in the header so it shows while collapsed; ### keeps the open/closed state when it changes
	if (ImGui::CollapsingHeader(TCHAR_TO_UTF8(*FString::Printf(TEXT("Objects (%d)###Objects"), Objects.Num())), ImGuiTreeNodeFlags_DefaultOpen)) {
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
		// The map's own objects are only deleted one at a time, never all at once
		ImGui::BeginDisabled(Layout.GetPlacedObjectCount() == 0);
		bDeleteAll = ImGui::Button("Delete all placed");
		ImGui::EndDisabled();

		ImGui::TextDisabled("Click a placed object in the world to select it.\nThe map's own objects are selected from this list.\nThe Delete key removes the selected object.");
	}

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
	UCrowdSimulationSubsystem* Simulation = GetWorld()->GetSubsystem<UCrowdSimulationSubsystem>();
	if (!Simulation || !ImGui::CollapsingHeader("Simulation", ImGuiTreeNodeFlags_DefaultOpen)) {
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

	APawn* Pawn = GetEditorPawn(GetWorld());
	if (Actor) {
		ActivateGizmo(Pawn, Actor);
	} else {
		DeactivateGizmo(Pawn);
	}
}

void UImGuiSystem::DeleteWithGizmo(ULayoutEditorSystem& Layout, AActor* Actor) {
	if (Layout.FindObject(Actor) == INDEX_NONE) {
		return;
	}

	// Hide the gizmo first so it isn't left holding a destroyed actor
	if (APawn* Pawn = GetEditorPawn(GetWorld())) {
		const AActor* GizmoTarget = nullptr;
		if (!GetGizmoTarget(Pawn, GizmoTarget) || GizmoTarget == Actor) {
			DeactivateGizmo(Pawn);
		}
	}

	Layout.DeleteObject(Actor);
}

void UImGuiSystem::DeleteAllWithGizmo(ULayoutEditorSystem& Layout) {
	HideGizmoIfOnPlacedObject(Layout);
	Layout.DeleteAllObjects();
}

void UImGuiSystem::HideGizmoIfOnPlacedObject(const ULayoutEditorSystem& Layout) {
	if (APawn* Pawn = GetEditorPawn(GetWorld())) {
		const AActor* GizmoTarget = nullptr;
		if (!GetGizmoTarget(Pawn, GizmoTarget) || Layout.FindObject(GizmoTarget) != INDEX_NONE) {
			DeactivateGizmo(Pawn);
		}
	}
}

void UImGuiSystem::DrawSaveLoadSection(ULayoutEditorSystem& Layout) {
	if (!ImGui::CollapsingHeader("Save / Load", ImGuiTreeNodeFlags_DefaultOpen)) {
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
