// The Personalities panel of UImGuiSystem (Edit > Personalities...): the personalities every station shares
// (UCrowdPersonalityLibrary), listed, made, duplicated, renamed, edited, reset to their asset and deleted, saved in their own
// file once an edit is finished. Not undoable (like the heatmap settings); a spawner's choice of personality is. Kept out of
// ImGuiSystem.cpp, which is long enough.

#include "ImGuiSystem.h"
#include "CrowdPersonalityLibrary.h"
#include "CrowdPersonalityProfile.h"
#include "Engine/World.h"
#include "ImGuiTheme.h"
#include "EngineUtils.h"
#include "LayoutUndoRedoSystem.h"
#include "SpawnerWaypoint.h"
#include "ThirdParty/IconsFontAwesome6.h"

#include <imgui.h>

namespace {
	/** Shown name###ID: also the key ImGui.ini saves its place under */
	const char* const PersonalitiesWindowName = "Personalities###Personalities";
	const char* const DeletePopupName = "Delete personality?###DeletePersonality";
	const char* const ResetPopupName = "Reset personality?###ResetPersonality";

	constexpr float ListWidth = 230.f;
	const ImVec4 NameErrorColor(1.f, 0.35f, 0.35f, 1.f);

	/** A personality's debug colour as ImGui shows it (sRGB) */
	ImVec4 ToImGuiColor(const FLinearColor& Color) {
		const FColor Srgb = Color.ToFColor(true);
		return ImVec4(Srgb.R / 255.f, Srgb.G / 255.f, Srgb.B / 255.f, 1.f);
	}

	/** One trait (0..1) as a min-max range. Returns true if changed */
	bool DragTrait(const char* Label, FCrowdFloatRange& Range, const char* Tooltip) {
		const bool bChanged = ImGui::DragFloatRange2(Label, &Range.Min, &Range.Max, 0.005f, 0.f, 1.f, "%.2f", "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SetItemTooltip("%s", Tooltip);
		return bChanged;
	}

	/** A stat in real units as a min-max range, within the asset's limits */
	bool DragStat(const char* Label, FFloatInterval& Range, float Lowest, float Highest, const char* Format, const char* Tooltip) {
		const bool bChanged = ImGui::DragFloatRange2(Label, &Range.Min, &Range.Max, 0.005f, Lowest, Highest, Format, Format, ImGuiSliderFlags_AlwaysClamp);
		ImGui::SetItemTooltip("%s", Tooltip);
		return bChanged;
	}

	/** A trait's tooltip: a fuller one for the traits ST_Crowd and route choice read, else its header comment (editor
	 *  only: the .exe has no metadata) */
	FString TraitTooltip(const FProperty& Trait) {
		static const TMap<FName, FString> Known{
			{ TEXT("Pace"), TEXT("How quickly it sets off (a short hesitation before walking). Not the walking speed.") },
			{ TEXT("Curiosity"), TEXT("Chance to stop (linger) or look around (wander) between steps.") },
			{ TEXT("Sociability"), TEXT("Not used yet.") },
			{ TEXT("Patience"), TEXT("How long it lingers, and waits before trying again after a failed path.") },
			{ TEXT("Nervousness"), TEXT("How much crowded stretches put it off a route when choosing its path (smart pathing).") },
			{ TEXT("Defiance"), TEXT("How readily it walks against a lane zone's flow where the zone allows it,\nrather than going round or waiting. 0: never.") },
		};
		const FString* Text = Known.Find(Trait.GetFName());
		if (Text) {
			return *Text;
		}
#if WITH_EDITORONLY_DATA
		return Trait.GetToolTipText().ToString();
#else
		return FString();
#endif
	}

	template<int32 Size>
	void CopyName(const FString& Name, char (&Buffer)[Size]) {
		// Every name fits (4 bytes at most per character), so none is cut in the middle of a character
		static_assert(Size > UCrowdPersonalityLibrary::MaxNameLength * 4, "The Name field must hold the longest name");
		FCStringAnsi::Strncpy(Buffer, TCHAR_TO_UTF8(*Name), Size);
	}
}

void UImGuiSystem::OpenPersonalitiesWindow(UCrowdPersonalityProfile* Select) {
	bShowPersonalitiesWindow = true;
	if (Select) {
		SelectedPersonality = Select;
	}
	ImGui::SetWindowFocus(PersonalitiesWindowName);
}

void UImGuiSystem::DrawPersonalitiesWindow() {
	UCrowdPersonalityLibrary* Library = UCrowdPersonalityLibrary::Get(GetWorld());
	if (!Library) {
		return;
	}
	// Edits are saved to the shared file once finished: when nothing is being dragged or typed in, not on every step of
	// a slider. Also with the panel closed (it may have been closed mid-edit)
	if (Library->HasUnsavedChanges() && !ImGui::IsAnyItemActive()) {
		FString Error;
		PersonalitySaveError = Library->SaveIfChanged(Error) ? FString() : Error;
	}
	// A file that couldn't be read is said at once, not only once someone opens the panel
	if (!Library->GetLoadWarning().IsEmpty() && !bShownPersonalityLoadWarning) {
		bShownPersonalityLoadWarning = true;
		bShowPersonalitiesWindow = true;
	}
	if (!bShowPersonalitiesWindow) {
		return;
	}
	ImGui::SetNextWindowSize(ImVec2(680.f, 520.f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin(PersonalitiesWindowName, &bShowPersonalitiesWindow)) {
		ImGui::End();
		return;
	}

	const TArray<UCrowdPersonalityProfile*> All = Library->GetAll();
	// A selection gone (deleted) falls back to the first
	if (!All.Contains(SelectedPersonality.Get())) {
		SelectedPersonality = All.IsEmpty() ? nullptr : All[0];
	}
	UCrowdPersonalityProfile* Selected = SelectedPersonality.Get();
	if (Selected != NameBufferOwner.Get()) {
		NameBufferOwner = Selected;
		CopyName(Selected ? Selected->GetDisplayName() : FString(), PersonalityNameBuffer);
	}

	const float FooterHeight = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;

	// How many spawners in this station use each, counted once a frame
	TMap<const UCrowdPersonalityProfile*, int32> UserCounts;
	for (TActorIterator<ASpawnerWaypoint> It(GetWorld()); It; ++It) {
		if (It->personality) {
			++UserCounts.FindOrAdd(It->personality.Get());
		}
	}

	// The list
	ImGui::BeginGroup();
	if (ImGui::BeginChild("PersonalityList", ImVec2(ListWidth, -FooterHeight - ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_Borders)) {
		for (UCrowdPersonalityProfile* Profile : All) {
			ImGui::PushID(Profile);
			ImGui::ColorButton("##Colour", ToImGuiColor(Profile->DebugColor), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker,
				ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
			ImGui::SameLine();
			const int32 Users = UserCounts.FindRef(Profile);
			// The name, then how many spawners use it
			const float CountWidth = ImGui::CalcTextSize("99 here").x;
			const float NameWidth = FMath::Max(ImGui::GetContentRegionAvail().x - CountWidth - ImGui::GetStyle().ItemSpacing.x, 40.f);
			if (ImGui::Selectable(TCHAR_TO_UTF8(*Profile->GetDisplayName()), Profile == Selected, ImGuiSelectableFlags_None, ImVec2(NameWidth, 0.f))) {
				SelectedPersonality = Profile;
			}
			ImGui::SameLine();
			ImGui::TextDisabled("%d here", Users);
			ImGui::SetItemTooltip("Spawners in this station using it (other stations may use it too).");
			ImGui::PopID();
		}
	}
	ImGui::EndChild();
	if (ImGui::Button(ICON_FA_PLUS "  New")) {
		SelectedPersonality = Library->Create();
	}
	ImGui::SetItemTooltip("A new personality with the default values.");
	ImGui::SameLine();
	ImGui::BeginDisabled(!Selected);
	if (ImGui::Button(ICON_FA_COPY "  Duplicate")) {
		SelectedPersonality = Library->Duplicate(*Selected);
	}
	ImGui::SetItemTooltip("A copy of the selected personality, to change.");
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_TRASH "  Delete")) {
		// Always asked: other stations' spawners may use it even if none here does
		PendingDelete = Selected;
		DeleteReplacement = nullptr;
		ImGui::OpenPopup(DeletePopupName);
	}
	ImGui::SetItemTooltip("Asks what its spawners get instead, here and in every other station. Can't be undone.");
	ImGui::EndDisabled();
	ImGui::EndGroup();

	// The selected personality
	ImGui::SameLine();
	if (ImGui::BeginChild("PersonalityDetails", ImVec2(0.f, -FooterHeight)) && Selected) {
		DrawPersonalityDetails(*Library, *Selected);
	}
	ImGui::EndChild();

	ImGui::Separator();
	if (!Library->GetLoadWarning().IsEmpty()) {
		ImGui::PushTextWrapPos(0.f);
		ImGui::TextColored(ImGuiTheme::WarningColor, "%s", TCHAR_TO_UTF8(*Library->GetLoadWarning()));
		ImGui::PopTextWrapPos();
	}
	if (!PersonalitySaveError.IsEmpty()) {
		ImGui::PushTextWrapPos(0.f);
		ImGui::TextColored(NameErrorColor, "Not saved: %s. Your changes are kept while this station is open and saved with your next edit, or when you leave it.", TCHAR_TO_UTF8(*PersonalitySaveError));
		ImGui::PopTextWrapPos();
	}
	ImGui::TextDisabled("Shared by every station. Changes apply to agents spawned from now on.");
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_ROTATE_RIGHT "  Restart Simulation")) {
		RestartSimulation();
	}
	ImGui::SetItemTooltip("Removes the crowd and starts spawning again, so every agent has its personality's new values.");

	DrawDeletePersonalityPopup(*Library);
	ImGui::End();
}

void UImGuiSystem::DrawPersonalityDetails(UCrowdPersonalityLibrary& Library, UCrowdPersonalityProfile& Profile) {
	// Name: applied when typing ends; a taken or empty one is shown red and not applied
	const FString Typed = UTF8_TO_TCHAR(PersonalityNameBuffer);
	const FString Trimmed = Typed.TrimStartAndEnd();
	const UCrowdPersonalityProfile* NameOwner = Library.FindByName(Trimmed);
	const char* NameError = Trimmed.IsEmpty() ? "A name is needed" : (NameOwner && NameOwner != &Profile ? "Another personality has this name" : nullptr);
	if (NameError) {
		ImGui::PushStyleColor(ImGuiCol_Text, NameErrorColor);
	}
	ImGui::InputText("Name", PersonalityNameBuffer, UE_ARRAY_COUNT(PersonalityNameBuffer));
	if (NameError) {
		ImGui::PopStyleColor();
		ImGui::SetItemTooltip("%s", NameError);
	}
	if (ImGui::IsItemDeactivatedAfterEdit()) {
		if (!Library.RenamePersonality(Profile, Typed)) {
			// Kept: the field shows the name it still has
			NameBufferOwner = nullptr;
		} else {
			CopyName(Profile.GetDisplayName(), PersonalityNameBuffer);
		}
	}

	float Colour[3];
	const ImVec4 Shown = ToImGuiColor(Profile.DebugColor);
	Colour[0] = Shown.x;
	Colour[1] = Shown.y;
	Colour[2] = Shown.z;
	bool bValuesChanged = false;
	if (ImGui::ColorEdit3("Colour", Colour)) {
		Profile.DebugColor = FLinearColor(FColor(uint8(FMath::RoundToInt(Colour[0] * 255.f)), uint8(FMath::RoundToInt(Colour[1] * 255.f)),
			uint8(FMath::RoundToInt(Colour[2] * 255.f))));
		bValuesChanged = true;
	}
	ImGui::SetItemTooltip("Its agents' colour in the agent debug view (View > Agent debug).");

	// Ranges: each agent rolls its own value in each when it spawns
	ImGuiTheme::SeparatorHeading("Traits (0-1)");
	// Every 0..1 trait the class has, so a new one shows here by itself
	for (const FStructProperty* Trait : UCrowdPersonalityProfile::GetTraitProperties()) {
		const FString Label = FName::NameToDisplayString(Trait->GetName(), false);
		bValuesChanged |= DragTrait(TCHAR_TO_UTF8(*Label), *Trait->ContainerPtrToValuePtr<FCrowdFloatRange>(&Profile), TCHAR_TO_UTF8(*TraitTooltip(*Trait)));
	}

	ImGuiTheme::SeparatorHeading("Stats");
	bValuesChanged |= DragStat("Walking speed", Profile.WalkSpeed, UCrowdPersonalityProfile::MinWalkSpeed, UCrowdPersonalityProfile::MaxWalkSpeed, "%.2f m/s",
		"Adults walk about 1.3 m/s, older people about 1 m/s, hurrying commuters 1.5+.\nCapped by the agent config's MaxSpeed.");
	bValuesChanged |= DragStat("Personal space", Profile.PersonalSpace, UCrowdPersonalityProfile::MinPersonalSpace, UCrowdPersonalityProfile::MaxPersonalSpace, "%.2f m",
		"Body radius it keeps clear of other agents. 0.28 m is about 4 people/m² packed.");

	// Disabled agents (FCrowdPersonality::bDisabled): how many are, and the kinds of zone they never go through
	ImGuiTheme::SeparatorHeading("Disabled agents");
	bValuesChanged |= ImGui::SliderFloat("Disabled chance", &Profile.DisabledChance, 0.f, 1.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip("The share (0-1) of its agents who are disabled: they use the accessible gantry and the lift instead of\n"
		"the kinds of zone ticked below. 0: none are.");
	ImGui::BeginDisabled(Profile.DisabledChance <= 0.f);
	const auto BlockedZoneBox = [&Profile](const char* Label, ECrowdZoneKind Kind) {
		bool bBlocked = (Profile.BlockedZones & uint8(Kind)) != 0;
		if (!ImGui::Checkbox(Label, &bBlocked)) {
			return false;
		}
		Profile.BlockedZones = bBlocked ? (Profile.BlockedZones | uint8(Kind)) : (Profile.BlockedZones & ~uint8(Kind));
		return true;
	};
	bValuesChanged |= BlockedZoneBox("Avoid standard gantries", ECrowdZoneKind::StandardGate);
	ImGui::SetItemTooltip("Its disabled agents use the accessible gantry instead.");
	bValuesChanged |= BlockedZoneBox("Avoid escalators", ECrowdZoneKind::Escalator);
	ImGui::SetItemTooltip("Its disabled agents use the lift (or another way) instead.");
	ImGui::EndDisabled();
	if (bValuesChanged) {
		Library.MarkChanged();	// Saved once the drag or typing ends (DrawPersonalitiesWindow)
	}

	// Spawners using it, to go to
	ImGuiTheme::SeparatorHeading("Used by");
	const TArray<ASpawnerWaypoint*> Users = Library.FindUsers(Profile);
	if (Users.IsEmpty()) {
		ImGui::TextDisabled("No spawner. Set one's Personality in its panel.");
	}
	for (ASpawnerWaypoint* Spawner : Users) {
		ImGui::PushID(Spawner);
		if (ImGui::Selectable(TCHAR_TO_UTF8(*Spawner->GetWaypointName()))) {
			StopReplayPlayback();
			SelectWithGizmo(Spawner);
		}
		ImGui::PopID();
	}

	// Reset to its asset's values, asked first
	if (!Profile.SourceAsset.IsNull()) {
		ImGui::Spacing();
		if (ImGui::Button(ICON_FA_ROTATE_LEFT "  Reset to defaults")) {
			ImGui::OpenPopup(ResetPopupName);
		}
		ImGui::SetItemTooltip("Its values back to the %s asset's. Its name stays.", TCHAR_TO_UTF8(*Profile.SourceAsset.GetAssetName()));
	}
	if (ImGui::BeginPopupModal(ResetPopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::Text("Put %s back to %s's values? Its name stays.", TCHAR_TO_UTF8(*Profile.GetDisplayName()), TCHAR_TO_UTF8(*Profile.SourceAsset.GetAssetName()));
		if (ImGui::Button("Reset")) {
			Library.ResetToSource(Profile);
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) {
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
}

void UImGuiSystem::DeletePersonality(UCrowdPersonalityLibrary& Library, UCrowdPersonalityProfile& Profile, UCrowdPersonalityProfile* Replacement) {
	StopReplayPlayback();	// Like any edit of the layout
	// Deleting can't be undone: its re-pointing of selected spawners mustn't become an undo step (that would do nothing
	// and clear Redo), but an edit of them still settling is kept as its own
	ULayoutUndoRedoSystem* Undo = GetWorld()->GetSubsystem<ULayoutUndoRedoSystem>();
	if (Undo) {
		Undo->RecordPendingChanges();
	}
	Library.Delete(Profile, Replacement);
	if (Undo) {
		Undo->ForgetPendingChanges();
	}
}

void UImGuiSystem::DrawDeletePersonalityPopup(UCrowdPersonalityLibrary& Library) {
	if (!ImGui::BeginPopupModal(DeletePopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		return;
	}
	UCrowdPersonalityProfile* ToDelete = PendingDelete.Get();
	if (!ToDelete || !Library.GetAll().Contains(ToDelete)) {
		ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}
	const int32 UserCount = Library.FindUsers(*ToDelete).Num();
	ImGui::Text("Delete %s? %d %s in this station %s it.", TCHAR_TO_UTF8(*ToDelete->GetDisplayName()), UserCount,
		UserCount == 1 ? "spawner" : "spawners", UserCount == 1 ? "uses" : "use");
	ImGui::TextUnformatted("Its spawners here, and in other stations when they're next opened, get:");
	UCrowdPersonalityProfile* Replacement = DeleteReplacement.Get();
	if (ImGui::BeginCombo("##Replacement", Replacement ? TCHAR_TO_UTF8(*Replacement->GetDisplayName()) : "None")) {
		if (ImGui::Selectable("None", !Replacement)) {
			DeleteReplacement = nullptr;
		}
		for (UCrowdPersonalityProfile* Profile : Library.GetAll()) {
			if (Profile == ToDelete) {
				continue;
			}
			ImGui::PushID(Profile);
			if (ImGui::Selectable(TCHAR_TO_UTF8(*Profile->GetDisplayName()), Profile == Replacement)) {
				DeleteReplacement = Profile;
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	ImGui::TextDisabled("Every station shares the personalities. Can't be undone.");
	if (ImGui::Button(ICON_FA_TRASH "  Delete")) {
		DeletePersonality(Library, *ToDelete, DeleteReplacement.Get());
		PendingDelete = nullptr;
		ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button("Cancel")) {
		PendingDelete = nullptr;
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
}
