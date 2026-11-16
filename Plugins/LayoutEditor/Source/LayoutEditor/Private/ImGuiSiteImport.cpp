// The Import Floorplan panel of UImGuiSystem (File > Import floorplan): kept out of ImGuiSystem.cpp, which is long enough.

#include "ImGuiSystem.h"
#include "ImGuiTheme.h"
#include "Engine/World.h"
#include "LayoutEditorSystem.h"
#include "SiteImportSubsystem.h"
#include "ThirdParty/IconsFontAwesome6.h"

#include <imgui.h>

namespace {
	/** Shown name###ID: also the key ImGui.ini saves its place under */
	const char* const SiteImportWindowName = "Import Floorplan###SiteImport";

	/** DragScalar on a double setting in metres, clamped to [Min, Max]. Returns true when it changed. */
	bool DragMetres(const char* Label, double& Value, double Speed, double Min, double Max, const char* Format = "%.2f m") {
		return ImGui::DragScalar(Label, ImGuiDataType_Double, &Value, float(Speed), &Min, &Max, Format, ImGuiSliderFlags_AlwaysClamp);
	}
}

void UImGuiSystem::OpenSiteImportWindow() {
	bShowSiteImportWindow = true;
	ImGui::SetWindowFocus(SiteImportWindowName);
}

void UImGuiSystem::DrawSiteImportWindow() {
	if (!bShowSiteImportWindow) {
		return;
	}
	USiteImportSubsystem* Importer = GetWorld()->GetSubsystem<USiteImportSubsystem>();
	if (!Importer) {
		return;
	}

	// A floating dialog like Save / Load: it's used once per station, not kept docked
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(440.f, 0.f), ImGuiCond_Appearing);
	if (!ImGui::Begin(SiteImportWindowName, &bShowSiteImportWindow, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}

	FFloorplanSettings& Settings = Importer->GetSettings();
	auto SetMessage = [this](const FString& Message, bool bFailed) {
		SiteImportMessage = Message;
		bSiteImportFailed = bFailed;
	};

	// --- The picture
	if (ImGui::Button(ICON_FA_IMAGE "  Open floorplan image...")) {
		FString Path, Error;
		if (Importer->OpenFileDialog(Path, Error)) {
			if (Importer->LoadFloorplan(Path, Error)) {
				SetMessage(FString::Printf(TEXT("Opened %s"), *Importer->GetFloorplanName()), false);
			} else {
				SetMessage(Error, true);
			}
		} else if (!Error.IsEmpty()) {
			SetMessage(Error, true);
		}
	}
	if (!Importer->HasFloorplan()) {
		ImGui::TextDisabled("PNG, JPG or BMP. A PDF: export the page as PNG first.");
	} else {
		const FIntPoint Size = Importer->GetFloorplanSize();
		ImGui::Text("%s  (%d x %d px)", TCHAR_TO_UTF8(*Importer->GetFloorplanName()), Size.X, Size.Y);
	}

	ImGui::SeparatorText("Scale");
	DragMetres("Metres per pixel", Settings.MetresPerPixel, 0.0005, 0.0005, 10.0, "%.4f m");
	ImGui::SetItemTooltip("Real size of one pixel. Measure something you know on the picture, e.g. a platform:\nits length in metres / its length in pixels.");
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
	DragMetres("Wall height", Settings.WallHeight, 0.05, 0.5, 20.0);

	// --- Generate / Clear. Both may delete generated walls: take the gizmo off them first (the selection drops deleted
	// objects by itself)
	auto HideGizmoIfOnGeneratedWall = [this, Importer]() {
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
		"Wall objects: fix them with the gizmo, add start and end points, then save. Generating again replaces the generated "
		"walls (also ones brought back by Ctrl+Z); one Ctrl+Z undoes a Generate or a Clear.");
	ImGui::PopStyleColor();

	ImGui::End();
}
