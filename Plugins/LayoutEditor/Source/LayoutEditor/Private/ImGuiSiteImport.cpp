// The Import Floorplan panel of UImGuiSystem (File > Import floorplan) and its scale measuring on the picture: kept out of
// ImGuiSystem.cpp, which is long enough.

#include "ImGuiSystem.h"
#include "ImGuiTheme.h"
#include "Engine/World.h"
#include "FloorplanUnderlay.h"
#include "GameFramework/PlayerController.h"
#include "LayoutEditorSystem.h"
#include "SiteImportSubsystem.h"
#include "ThirdParty/IconsFontAwesome6.h"

#include <imgui.h>

namespace {
	/** Shown name###ID: also the key ImGui.ini saves its place under */
	const char* const SiteImportWindowName = "Import Floorplan###SiteImport";

	/** DragScalar on a double setting in metres (or another unit given in Format), clamped to [Min, Max]. Returns true when it changed. */
	bool DragMetres(const char* Label, double& Value, double Speed, double Min, double Max, const char* Format = "%.2f m") {
		return ImGui::DragScalar(Label, ImGuiDataType_Double, &Value, float(Speed), &Min, &Max, Format, ImGuiSliderFlags_AlwaysClamp);
	}
}

void UImGuiSystem::OpenSiteImportWindow() {
	bShowSiteImportWindow = true;
	ImGui::SetWindowFocus(SiteImportWindowName);
}

void UImGuiSystem::DrawSiteImportWindow() {
	USiteImportSubsystem* Importer = GetWorld()->GetSubsystem<USiteImportSubsystem>();
	if (!bShowSiteImportWindow || !Importer) {
		// Measuring belongs to the panel: closing it stops
		bMeasuringScale = false;
		MeasurePoints.Reset();
		return;
	}

	// A floating dialog like Save / Load: it's used once per station, not kept docked
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(440.f, 0.f), ImGuiCond_Appearing);
	if (!ImGui::Begin(SiteImportWindowName, &bShowSiteImportWindow, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}

	// Edited on a copy, handed back when changed (SetSettings resizes the picture to a new scale)
	FFloorplanSettings Settings = Importer->GetSettings();
	auto SetMessage = [this](const FString& Message, bool bFailed) {
		SiteImportMessage = Message;
		bSiteImportFailed = bFailed;
	};

	// --- The picture
	if (ImGui::Button(ICON_FA_IMAGE "  Open floorplan image...")) {
		FString Path, Error;
		if (Importer->OpenFileDialog(Path, Error)) {
			if (Importer->LoadFloorplan(Path, Error)) {
				// A plan drawn at an angle would give staircase walls: measure its angle straight away (0 for a straight plan)
				Settings.WallAngle = Importer->DetectWallAngle();
				Importer->SetSettings(Settings);
				SetMessage(FMath::IsNearlyZero(Settings.WallAngle, 0.05)
					? FString::Printf(TEXT("Opened %s"), *Importer->GetFloorplanName())
					: FString::Printf(TEXT("Opened %s. Its walls run at %.1f degrees: Wall angle set to that"), *Importer->GetFloorplanName(), Settings.WallAngle), false);
				MeasurePoints.Reset();
			} else {
				SetMessage(Error, true);
			}
		} else if (!Error.IsEmpty()) {
			SetMessage(Error, true);
		}
	}
	if (!Importer->HasFloorplan() && !Importer->GetSourceFile().IsEmpty()) {
		// The layout's picture couldn't be read: still saved with it until removed
		ImGui::TextColored(ImGuiTheme::FailureColor, "%s couldn't be read", TCHAR_TO_UTF8(*Importer->GetFloorplanName()));
		ImGui::SameLine();
		if (ImGui::SmallButton("Remove")) {
			Importer->ClearFloorplan();
			SetMessage(TEXT("Picture removed"), false);
		}
		ImGui::SetItemTooltip("It's kept with the layout until removed or replaced by another picture.");
	} else if (!Importer->HasFloorplan()) {
		ImGui::TextDisabled("PNG, JPG or BMP. A PDF: export the page as PNG first.");
	} else {
		const FIntPoint Size = Importer->GetFloorplanSize();
		ImGui::Text("%s  (%d x %d px)", TCHAR_TO_UTF8(*Importer->GetFloorplanName()), Size.X, Size.Y);
		bool bShowPicture = Importer->IsShowingPicture();
		if (ImGui::Checkbox("Show on the floor", &bShowPicture)) {
			Importer->SetShowPicture(bShowPicture);
		}
		ImGui::SameLine();
		float Opacity = Importer->GetPictureOpacity();
		ImGui::SetNextItemWidth(120.f);
		if (ImGui::SliderFloat("Opacity", &Opacity, 0.05f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
			Importer->SetPictureOpacity(Opacity);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Remove")) {
			Importer->ClearFloorplan();
			bMeasuringScale = false;
			MeasurePoints.Reset();
			SetMessage(TEXT("Picture removed; the walls made from it stay"), false);
		}
		ImGui::SetItemTooltip("Takes the picture away (and out of the layout when it's next saved). The walls stay.");
	}

	// --- Scale: typed, or measured by clicking the two ends of something of known length on the picture
	ImGui::SeparatorText("Scale");
	DragMetres("Metres per pixel", Settings.MetresPerPixel, 0.0005, USiteImportSubsystem::MinMetresPerPixel, USiteImportSubsystem::MaxMetresPerPixel, "%.4f m");
	ImGui::SetItemTooltip("Real size of one pixel. Easiest: Measure below. By hand: a length you know in metres / its length in pixels.");
	// Clicking on the picture needs it shown (stopping is always possible)
	ImGui::BeginDisabled(!bMeasuringScale && (!Importer->HasFloorplan() || !Importer->IsShowingPicture()));
	if (ImGui::Button(bMeasuringScale ? "Stop measuring" : "Measure on the picture")) {
		bMeasuringScale = !bMeasuringScale;
		MeasurePoints.Reset();
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Click both ends of something whose real length you know (a platform, a gantry line), then type that length.");
	if (bMeasuringScale) {
		ImGui::SameLine();
		ImGui::TextDisabled(MeasurePoints.IsEmpty() ? "Click one end" : "Click the other end");
	} else if (MeasurePoints.Num() == 2 && MeasuredPixels > 0.0) {
		ImGui::Text("Measured %.0f px. Its real length:", MeasuredPixels);
		ImGui::SetNextItemWidth(120.f);
		ImGui::InputDouble("##MeasuredMetres", &MeasuredMetres, 0.0, 0.0, "%.2f m");
		ImGui::SameLine();
		if (ImGui::Button("Set scale")) {
			if (Importer->SetScaleFromMeasurement(MeasuredPixels, MeasuredMetres)) {
				Settings = Importer->GetSettings();
				SetMessage(FString::Printf(TEXT("Scale set: %.4f m per pixel"), Settings.MetresPerPixel), false);
				MeasurePoints.Reset();
			} else {
				SetMessage(FString::Printf(TEXT("%.2f m over %.0f px is outside %.4f - %.0f m per pixel"), MeasuredMetres, MeasuredPixels,
					USiteImportSubsystem::MinMetresPerPixel, USiteImportSubsystem::MaxMetresPerPixel), true);
			}
		}
	}
	if (Importer->HasFloorplan()) {
		const FVector2D PlanSize = Importer->GetPlanSizeMetres();
		ImGui::TextDisabled("The plan is %.1f x %.1f m", PlanSize.Y, PlanSize.X);
	}

	ImGui::SeparatorText("Walls");
	// A negative threshold is the automatic one; unticking starts the slider from it
	bool bAutomaticThreshold = Settings.Threshold < 0;
	if (ImGui::Checkbox("Automatic threshold", &bAutomaticThreshold)) {
		Settings.Threshold = bAutomaticThreshold ? -1 : (Importer->HasFloorplan() ? Importer->GetAutomaticThreshold() : 128);
	}
	ImGui::SetItemTooltip("Picks the grey level between the walls and the paper from the picture.");
	if (bAutomaticThreshold) {
		if (Importer->HasFloorplan()) {
			ImGui::SameLine();
			ImGui::TextDisabled("(%d)", Importer->GetAutomaticThreshold());
		}
	} else {
		ImGui::SliderInt("Threshold", &Settings.Threshold, 0, 255, "%d", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SetItemTooltip("Pixels this dark or darker are walls (0 black, 255 white).");
	}
	ImGui::Checkbox("Light walls on dark background", &Settings.bInvert);
	DragMetres("Ignore marks smaller than", Settings.MinMarkSize, 0.01, 0.0, 10.0);
	ImGui::SetItemTooltip("Text, door numbers and symbols smaller than this (on both sides) aren't made into walls.");
	DragMetres("Close gaps up to", Settings.MaxGapWidth, 0.01, 0.0, 2.0);
	ImGui::SetItemTooltip("Fills gaps in walls (e.g. walls drawn as two lines). Keep it below the narrowest doorway,\n"
		"or doorways close. Rounded down to an even number of grid cells: the result says what was used.");
	DragMetres("Grid cell", Settings.CellSize, 0.01, ULayoutEditorSystem::MinBlockSize, 1.0);
	ImGui::SetItemTooltip("Walls are built on a grid this fine (at least one pixel). Coarser: fewer, blockier walls.");
	DragMetres("Wall angle", Settings.WallAngle, 0.1, -45.0, 45.0, "%.1f deg");
	ImGui::SetItemTooltip("The direction the walls run in. A plan drawn or scanned at an angle gives straight walls\n"
		"instead of staircases when this matches it. Detect measures it from the picture.");
	ImGui::SameLine();
	ImGui::BeginDisabled(!Importer->HasFloorplan());
	if (ImGui::SmallButton("Detect")) {
		Settings.WallAngle = Importer->DetectWallAngle();
		SetMessage(FString::Printf(TEXT("The walls run at %.1f degrees"), Settings.WallAngle), false);
	}
	ImGui::EndDisabled();
	DragMetres("Wall height", Settings.WallHeight, 0.05, 0.5, 20.0);
	if (Settings != Importer->GetSettings()) {
		Importer->SetSettings(Settings);
	}

	// --- Generate / Clear. Both may delete generated walls: take the gizmo off them first (the selection drops deleted
	// objects by itself), and stop replay playback, whose next seek would put the old walls back
	auto HideGizmoIfOnGeneratedWall = [this, Importer]() {
		StopReplayPlayback();
		const TArray<AActor*> Generated = Importer->GetGeneratedActors();
		HideGizmoIf([&Generated](const AActor* GizmoTarget) { return Generated.Contains(GizmoTarget); });
	};
	ImGui::Separator();
	ImGui::BeginDisabled(!Importer->HasFloorplan());
	if (ImGui::Button(ICON_FA_FILE_IMPORT "  Generate walls")) {
		HideGizmoIfOnGeneratedWall();
		FString Message;
		const bool bGenerated = Importer->Generate(Message);
		SetMessage(Message, !bGenerated);
	}
	ImGui::EndDisabled();
	const int32 NumGenerated = Importer->GetGeneratedCount();
	ImGui::SameLine();
	ImGui::BeginDisabled(NumGenerated == 0);
	if (ImGui::Button(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s  Clear generated (%d)###ClearGenerated"), UTF8_TO_TCHAR(ICON_FA_TRASH), NumGenerated)))) {
		HideGizmoIfOnGeneratedWall();
		SetMessage(FString::Printf(TEXT("Removed %d walls"), Importer->ClearGenerated()), false);
	}
	ImGui::EndDisabled();

	if (!SiteImportMessage.IsEmpty()) {
		ImGui::PushStyleColor(ImGuiCol_Text, bSiteImportFailed ? ImGuiTheme::FailureColor : ImGuiTheme::SuccessColor);
		ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*SiteImportMessage));
		ImGui::PopStyleColor();
	}

	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	ImGui::TextWrapped("The plan is centred on the world origin, the top of the picture towards +X. The walls are ordinary "
		"Wall objects: fix them with the gizmo, add start and end points, then save; the picture and these settings are saved "
		"with the layout. Generating again replaces the generated walls (also ones brought back by Ctrl+Z); one Ctrl+Z undoes "
		"a Generate or a Clear.");
	ImGui::PopStyleColor();

	ImGui::End();

	DrawScaleMeasurement();
}

bool UImGuiSystem::HandleScaleMeasureClick() {
	if (!bMeasuringScale) {
		return false;
	}
	const USiteImportSubsystem* Importer = GetWorld()->GetSubsystem<USiteImportSubsystem>();
	if (!Importer || !Importer->HasFloorplan()) {
		bMeasuringScale = false;
		return false;
	}

	ImGui::SetTooltip(MeasurePoints.IsEmpty() ? "Click one end of something you know the length of" : "Click the other end");
	FVector Point;
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && GetFloorPointUnderMouse(Point)) {
		MeasurePoints.Add(Point);
		if (MeasurePoints.Num() == 2) {
			bMeasuringScale = false;
			MeasuredPixels = Importer->GetPixelsBetween(MeasurePoints[0], MeasurePoints[1]);
		}
	}
	return true;
}

bool UImGuiSystem::GetFloorPointUnderMouse(FVector& OutPoint) const {
	// The picture's plane, not a trace: walls on the picture mustn't stop the click
	const APlayerController* PlayerController = GetWorld()->GetFirstPlayerController();
	FVector RayOrigin, RayDirection;
	if (!PlayerController || !PlayerController->DeprojectMousePositionToWorld(RayOrigin, RayDirection) || RayDirection.Z > -UE_KINDA_SMALL_NUMBER) {
		return false;
	}
	const double PlaneZ = AFloorplanUnderlay::HeightAboveGround;
	OutPoint = RayOrigin + RayDirection * ((PlaneZ - RayOrigin.Z) / RayDirection.Z);
	return true;
}

void UImGuiSystem::DrawScaleMeasurement() const {
	if (MeasurePoints.IsEmpty()) {
		return;
	}
	// The line being measured: to the mouse while waiting for the second click
	FVector End;
	bool bHasEnd = true;
	if (MeasurePoints.Num() == 2) {
		End = MeasurePoints[1];
	} else {
		bHasEnd = GetFloorPointUnderMouse(End);
	}
	FVector2D Start2D, End2D;
	if (!ProjectToImGui(MeasurePoints[0], Start2D)) {
		return;
	}
	ImDrawList* DrawList = ImGui::GetBackgroundDrawList(ImGui::GetMainViewport());
	const ImVec2 Start(float(Start2D.X), float(Start2D.Y));
	DrawList->AddCircleFilled(Start, 5.f, ImGuiTheme::HighlightColor);
	if (bHasEnd && ProjectToImGui(End, End2D)) {
		const ImVec2 EndPoint(float(End2D.X), float(End2D.Y));
		DrawList->AddLine(Start, EndPoint, ImGuiTheme::HighlightColor, 2.f);
		DrawList->AddCircleFilled(EndPoint, 5.f, ImGuiTheme::HighlightColor);
	}
}
