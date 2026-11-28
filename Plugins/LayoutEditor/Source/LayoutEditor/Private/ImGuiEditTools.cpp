// Editing helpers of UImGuiSystem: which shortcut keys work when, focusing the camera on the selection (F), rotating
// (T) and the snapping menu. The gizmo's own snap settings are applied in ImGuiSystem.cpp (ApplyGizmoSnap).

#include "ImGuiSystem.h"

#include "CameraFraming.h"
#include "Engine/Console.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "LayoutUndoRedoSystem.h"
#include "ThirdParty/IconsFontAwesome6.h"

#include <imgui.h>

namespace {
	/** Steps offered in the Snap menu */
	constexpr double MoveStepChoicesMetres[] = { 0.1, 0.25, 0.5, 1.0 };
	constexpr double RotateStepChoicesDegrees[] = { 5.0, 10.0, 15.0, 45.0, 90.0 };

	/** A heading and one item per step, with its Unit. True when one was picked, then in Step. */
	bool DrawSnapStepChoices(const char* Heading, const char* Unit, TConstArrayView<double> Choices, double& Step) {
		bool bPicked = false;
		ImGui::SeparatorText(Heading);
		for (const double Choice : Choices) {
			char Label[32];
			FCStringAnsi::Snprintf(Label, UE_ARRAY_COUNT(Label), "%g%s", Choice, Unit);
			if (ImGui::MenuItem(Label, nullptr, Step == Choice)) {
				Step = Choice;
				bPicked = true;
			}
		}
		return bPicked;
	}
}

bool UImGuiSystem::IsTyping() const {
	if (ImGui::GetIO().WantTextInput) {
		return true;
	}
	// ImGui sees the keys typed into Unreal's console too (the plugin takes them before the game does)
	const UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	return Viewport && Viewport->ViewportConsole && Viewport->ViewportConsole->ConsoleActive();
}

bool UImGuiSystem::AreShortcutsBlocked() const {
	return IsTyping() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
}

void UImGuiSystem::HandleEditKeys() {
	const ImGuiIO& IO = ImGui::GetIO();
	if (AreShortcutsBlocked() || IO.KeyCtrl || IsUserEditing()) {
		return;
	}

	// Not while scaling: scale is always Local
	if (!bGizmoScaling && ImGui::IsKeyPressed(ImGuiKey_1, false)) {
		bLocalGizmoSpace = !bLocalGizmoSpace;
	}
	if (ImGui::IsKeyPressed(ImGuiKey_2, false)) {
		bSnapEnabled = !bSnapEnabled;
	}
	if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
		FocusCameraOnSelection();
	}
	if (ImGui::IsKeyPressed(ImGuiKey_T, false)) {
		RotateSelectionOrPlacement(IO.KeyShift ? -RotateStepDegrees : RotateStepDegrees);
	}
}

TOptional<FCameraFramingResult> UImGuiSystem::MoveCameraTo(const FCameraFramingRequest& Request) {
	APlayerController* PlayerController = GetWorld()->GetFirstPlayerController();
	APawn* Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
	if (!Pawn) {
		return {};
	}
	const FCameraFramingResult View = FrameCameraOn(*GetWorld(), Request);
	Pawn->SetActorLocation(View.Location, false, nullptr, ETeleportType::TeleportPhysics);
	Pawn->SetActorRotation(View.Rotation);
	PlayerController->SetControlRotation(View.Rotation);
	return View;
}

void UImGuiSystem::FocusCameraOnSelection() {
	const TOptional<FCameraFramingRequest> Request = MakeObjectFramingRequest(*GetWorld(), GetSelectedActors());
	if (Request.IsSet()) {
		MoveCameraTo(Request.GetValue());
	}
}

void UImGuiSystem::RotateSelectionOrPlacement(double Degrees) {
	if (PlacingTypeIndex != INDEX_NONE) {
		PlacementYaw = float(FRotator::ClampAxis(PlacementYaw + Degrees));
	} else {
		RotateSelection(Degrees);
	}
}

void UImGuiSystem::RotateSelection(double Degrees) {
	AActor* Pivot = GetPrimarySelection();
	if (!Pivot) {
		return;
	}
	StopReplayPlayback();	// Its next seek would turn it back
	ULayoutUndoRedoSystem* UndoRedoSystem = GetUndoRedoSystem();
	if (UndoRedoSystem) {
		UndoRedoSystem->RecordPendingChanges();	// A change still settling (e.g. the last T) is a step of its own
	}
	// The rest of a multi-selection turns with it (MoveSelectionWithGizmoObject), and undo sees the change like a drag's
	FRotator Rotation = Pivot->GetActorRotation();
	Rotation.Yaw += Degrees;
	Pivot->SetActorRotation(Rotation);
	MoveGizmoTo(Pivot);
}

FVector UImGuiSystem::SnapPlacement(const FVector& Location) const {
	if (!bSnapEnabled) {
		return Location;
	}
	const double Step = MoveStepMetres * 100.0;
	return FVector(FMath::GridSnap(Location.X, Step), FMath::GridSnap(Location.Y, Step), Location.Z);
}

FString UImGuiSystem::GetSnapLabel() const {
	// "###" keeps the button's ID when its label changes
	const FString Steps = bSnapEnabled ? FString::Printf(TEXT("%g m / %g\u00B0"), MoveStepMetres, RotateStepDegrees) : FString(TEXT("Snap off"));
	return FString::Printf(TEXT("%s  %s###Snap"), UTF8_TO_TCHAR(ICON_FA_MAGNET), *Steps);
}

void UImGuiSystem::DrawSnapMenu() {
	ImGui::MenuItem("Snapping", "2", &bSnapEnabled);
	ImGui::SetItemTooltip("Dragging the gizmo moves and rotates in these steps, and new objects are placed on the grid");

	if (DrawSnapStepChoices("Move", " m", MoveStepChoicesMetres, MoveStepMetres)) {
		bSnapEnabled = true;
	}
	// T turns by it with snapping off too, so picking one doesn't switch snapping on
	DrawSnapStepChoices("Rotate (also T)", "\xC2\xB0", RotateStepChoicesDegrees, RotateStepDegrees);
}
