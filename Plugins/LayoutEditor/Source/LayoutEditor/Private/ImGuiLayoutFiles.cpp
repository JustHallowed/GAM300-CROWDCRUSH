// UImGuiSystem while a project opens: the overlay while its level loads, and the result of loading its layout, shown in
// the top bar (saves refuse to write over a layout that couldn't be loaded: UProjectSystem::CanWriteLayoutFile). Kept
// out of ImGuiSystem.cpp, which is long enough.

#include "ImGuiSystem.h"

#include "Engine/Engine.h"
#include "ImGuiConfig.h"
#include "ProjectSystem.h"

#include <imgui.h>

bool UImGuiSystem::IsLevelOpening() const {
	const FWorldContext* Context = GEngine ? GEngine->GetWorldContextFromWorld(GetWorld()) : nullptr;
	return Context && !Context->TravelURL.IsEmpty();
}

void UImGuiSystem::DrawLevelOpeningOverlay() const {
	// OpenLevel travels at the start of the next frame and holds the window while the level loads, so this frame is
	// what stays on screen meanwhile
	if (!IsLevelOpening()) {
		return;
	}
	const ImGui::FScopedContext ScopedContext;
	if (!ScopedContext) {
		return;
	}
	const UProjectSystem* Projects = GetProjectSystem();
	const FString Text = Projects && Projects->HasOpenProject()
		? FString::Printf(TEXT("Opening %s..."), *Projects->GetCurrentProjectName()) : FString(TEXT("Loading..."));

	const ImGuiViewport* Viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(Viewport->Pos);
	ImGui::SetNextWindowSize(Viewport->Size);
	ImGui::SetNextWindowBgAlpha(0.6f);
	constexpr ImGuiWindowFlags OverlayFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings
		| ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking;
	if (ImGui::Begin("##LevelOpening", nullptr, OverlayFlags)) {
		const FTCHARToUTF8 TextUtf8(*Text);
		const ImVec2 TextSize = ImGui::CalcTextSize(TextUtf8.Get());
		ImGui::SetCursorPos(ImVec2((Viewport->Size.x - TextSize.x) * 0.5f, (Viewport->Size.y - TextSize.y) * 0.5f));
		ImGui::TextUnformatted(TextUtf8.Get());
	}
	ImGui::End();
}

void UImGuiSystem::ShowPendingLayoutLoadResult() {
	UProjectSystem* Projects = GetProjectSystem();
	FLayoutLoadResult Result;
	if (!Projects || !Projects->TakeLayoutLoadResult(Result)) {
		return;
	}
	// In the top bar like a load from the Save / Load dialog, with what it found (models missing, floorplan, ...)
	SaveLoadMessage = Result.Message;
	if (Result.bFailed) {
		SaveLoadMessage = FString::Printf(TEXT("Couldn't open the layout: %s. It's left as it is"), *Result.Message);
		// In the .exe a station without a user copy loads the team's file, which Save never writes (it makes the user copy)
		if (Projects->IsUnreadableLayoutFile(Projects->GetCurrentLayoutFile())) {
			SaveLoadMessage += TEXT(", and Save won't replace it: save it under another name, or move the file away first");
		}
	}
	bSaveLoadFailed = Result.bFailed;
	SaveLoadMessageTime = FPlatformTime::Seconds();
}
