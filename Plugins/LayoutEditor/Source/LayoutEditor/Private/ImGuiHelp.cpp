// The Help menu of UImGuiSystem and its Controls window: every key and mouse control of the editor and a short "first
// station" list (Getting started), shown by itself the first time the editor is used. Kept out of ImGuiSystem.cpp, which is
// long enough.

#include "ImGuiSystem.h"

#include "ImGuiTheme.h"
#include "Misc/ConfigCacheIni.h"
#include "ThirdParty/IconsFontAwesome6.h"

#include <imgui.h>

namespace {
	/** Shown name, also the key ImGui.ini saves its place under */
	const char* const ControlsWindowName = "Controls";

	/** Where the first-run Controls window is remembered (GGameUserSettingsIni: per user, kept in the .exe too). */
	const TCHAR* const FirstRunConfigSection = TEXT("/Script/LayoutEditor.ImGuiSystem");
	const TCHAR* const ShownControlsConfigKey = TEXT("bShownControls");

	/** One row of the Controls window's table: the key or mouse action, then what it does. */
	void ControlsRow(const char* Keys, const char* Action) {
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(Keys);
		ImGui::TableNextColumn();
		ImGui::TextWrapped("%s", Action);
	}

	/** A group heading row of the Controls window's table (Camera, Gizmo, ...). */
	void ControlsGroupRow(const char* Group) {
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::Spacing();
		ImGui::TextDisabled("%s", Group);
	}
}

void UImGuiSystem::DrawHelpMenu() {
	if (ImGui::MenuItem(ICON_FA_KEYBOARD "  Controls...")) {
		bShowControlsWindow = true;
		ImGui::SetWindowFocus(ControlsWindowName);
	}
	if (ImGui::MenuItem(ICON_FA_CIRCLE_QUESTION "  Getting started")) {
		bShowControlsWindow = true;
		bScrollToGettingStarted = true;
		ImGui::SetWindowFocus(ControlsWindowName);
	}
}

void UImGuiSystem::ShowControlsOnFirstRun() {
	if (bCheckedFirstRun || !GConfig) {
		return;
	}
	bCheckedFirstRun = true;
	bool bShownControls = false;
	GConfig->GetBool(FirstRunConfigSection, ShownControlsConfigKey, bShownControls, GGameUserSettingsIni);
	if (bShownControls) {
		return;
	}
	bShowControlsWindow = true;
	bScrollToGettingStarted = true;
	// Written straight away, so a crash or a closed PIE session doesn't show it again
	GConfig->SetBool(FirstRunConfigSection, ShownControlsConfigKey, true, GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
}

void UImGuiSystem::DrawControlsWindow() {
	if (!bShowControlsWindow) {
		return;
	}
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(520.f, 560.f), ImGuiCond_Appearing);
	if (!ImGui::Begin(ControlsWindowName, &bShowControlsWindow, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}

	constexpr ImGuiTableFlags ControlsTableFlags = ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg;
	if (ImGui::BeginTable("##Controls", 2, ControlsTableFlags)) {
		ImGui::TableSetupColumn("Keys", ImGuiTableColumnFlags_WidthStretch, 0.4f);
		ImGui::TableSetupColumn("Does", ImGuiTableColumnFlags_WidthStretch, 0.6f);

		ControlsGroupRow("Camera");
		ControlsRow("W A S D / arrow keys", "Fly forward, left, back, right");
		ControlsRow("Q / E", "Fly down / up");
		ControlsRow("Hold right mouse", "Look around");
		ControlsRow("Mouse wheel", "Zoom in / out");

		ControlsGroupRow("Gizmo");
		ControlsRow("R", "Switch move / rotate / scale");
		ControlsRow("1", "Switch World / Local axes (move and rotate)");

		ControlsGroupRow("Editing");
		ControlsRow("Click", "Select an object");
		ControlsRow("Ctrl+click", "Add to or remove from the selection");
		ControlsRow("Delete", "Delete the selected objects");
		ControlsRow("Ctrl+Z", "Undo");
		ControlsRow("Ctrl+Y / Ctrl+Shift+Z", "Redo");
		ControlsRow("Ctrl+C / Ctrl+V", "Copy / paste");
		ControlsRow("Ctrl+D", "Duplicate the selected objects");
		ControlsRow("Ctrl+A", "Select every placed object");
		ControlsRow("3", "Place the last placed type again");
		ControlsRow("Shift+click", "Place and keep placing");
		ControlsRow("Esc (` in the editor)", "Stop placing, or clear the selection");

		ControlsGroupRow("Station");
		ControlsRow("M", "Back to the station map (a station opened from the map)");
		ImGui::EndTable();
	}

	ImGui::Spacing();
	ImGuiTheme::SeparatorHeading("Getting started");
	if (bScrollToGettingStarted) {
		ImGui::SetScrollHereY(0.f);
		bScrollToGettingStarted = false;
	}
	// Keep in step with steps 2-5 of the start menu's Getting started text (UMainMenuWidget::SetUpHomeAndGettingStartedText,
	// MainMenuWidget.cpp)
	ImGui::TextWrapped("A first station in five steps:");
	ImGui::TextWrapped("1. Lay out the floor and walls: pick blocks in Place / Edit (or Create) and click in the 3D view.");
	ImGui::TextWrapped("2. Click Add Start Point and Add End Point in Place / Edit, and place one of each.");
	ImGui::TextWrapped("3. Select the start point and give it a Walk to step that targets the end point.");
	ImGui::TextWrapped("4. Press Run Simulation in the bar under the 3D view.");
	ImGui::TextWrapped("5. Watch the heatmap (View > Heatmap) and press Report in the same bar for the analysis.");
	ImGui::End();
}
