// The replay parts of UImGuiSystem: the timeline in the Simulation bar with its markers and their hover pictures
// (UReplaySnapshotSubsystem), the congestion controls, jumping to a marker, and the Replays dialog (File > Save / Load
// Replay). Kept out of ImGuiSystem.cpp, which is long enough.

#include "ImGuiSystem.h"

#include "CameraFraming.h"
#include "CongestionMarkerSubsystem.h"
#include "CrowdReportStyle.h"
#include "HeatmapLayoutSubsystem.h"
#include "CrowdReplaySubsystem.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "FruinScale.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "ImGuiTheme.h"
#include "ReplaySnapshotSubsystem.h"
#include "ThirdParty/IconsFontAwesome6.h"

#include <imgui.h>

namespace {
	/** Shown name###ID: also the key ImGui.ini saves its place under */
	const char* const ReplayWindowName = "Replays###ReplaysDialog";

	/** Replay time as m:ss.s, or h:mm:ss.s from an hour on; bTenths false leaves the tenths out (timeline ticks) */
	FString FormatReplayTime(double Seconds, bool bTenths = true) {
		Seconds = FMath::Max(Seconds, 0.0);
		const int32 Hours = int32(Seconds / 3600.0);
		const int32 Minutes = int32(Seconds / 60.0) % 60;
		const double Rest = FMath::Fmod(Seconds, 60.0);
		const FString SecondsText = bTenths ? FString::Printf(TEXT("%04.1f"), FMath::FloorToDouble(Rest * 10.0) / 10.0) : FString::Printf(TEXT("%02d"), int32(Rest));
		return Hours > 0 ? FString::Printf(TEXT("%d:%02d:%s"), Hours, Minutes, *SecondsText) : FString::Printf(TEXT("%d:%s"), Minutes, *SecondsText);
	}
}

void UImGuiSystem::OpenReplayWindow() {
	bShowReplayWindow = true;
	bSavedReplaysDirty = true;
	ImGui::SetWindowFocus(ReplayWindowName);
}

void UImGuiSystem::DrawReplayTimeline(UCrowdReplaySubsystem& Replay) {
	const ImGuiStyle& Style = ImGui::GetStyle();
	const double Start = Replay.GetStartTime();
	const double End = Replay.GetEndTime();
	const double Head = Replay.GetHeadTime();
	const double Span = FMath::Max(End - Start, 0.001);

	const FString Readout = FormatReplayTime(Head) + TEXT(" / ") + FormatReplayTime(End);
	const float ReadoutWidth = ImGui::CalcTextSize("0:00:00.0 / 0:00:00.0").x;
	const float Width = FMath::Max(ImGui::GetContentRegionAvail().x - ReadoutWidth - Style.ItemSpacing.x, 50.f);
	const float Height = ImGui::GetFrameHeight();

	const ImVec2 Min = ImGui::GetCursorScreenPos();
	const ImVec2 Max(Min.x + Width, Min.y + Height);
	auto TimeToX = [&](double Time) { return Min.x + float((Time - Start) / Span) * Width; };
	auto XToTime = [&](float X) { return Start + FMath::Clamp((X - Min.x) / Width, 0.f, 1.f) * Span; };

	// Markers (e.g. congestion) clipped to the recording, as bands; at least MinMarkerWidth wide so short ones can be clicked
	constexpr float MinMarkerWidth = 4.f;
	struct FMarkerBand {
		FName Source;
		const FReplayTimelineMarker* Marker;
		float X0;
		float X1;
	};
	TArray<FMarkerBand> Bands;
	for (const TPair<FName, TArray<FReplayTimelineMarker>>& Source : Replay.GetMarkers()) {
		for (const FReplayTimelineMarker& Marker : Source.Value) {
			const double BandStart = FMath::Max(Marker.Start, Start);
			const double BandEnd = FMath::Min(Marker.End, End);
			if (BandEnd >= BandStart) {
				const float X0 = TimeToX(BandStart);
				Bands.Add({ Source.Key, &Marker, X0, FMath::Max(TimeToX(BandEnd), X0 + MinMarkerWidth) });
			}
		}
	}

	// Clicking or dragging shows that moment (and pauses); letting go also rebuilds the cumulative heatmap for it.
	// Clicking a marker without dragging shows the clicked moment and also looks at where it happened (JumpToMarker).
	ImGui::InvisibleButton("##ReplayTimeline", ImVec2(Width, Height));
	const bool bHovered = ImGui::IsItemHovered();
	const float MouseX = ImGui::GetIO().MousePos.x;
	const FMarkerBand* HoveredBand = nullptr;
	if (bHovered) {
		for (int32 Index = Bands.Num() - 1; Index >= 0 && !HoveredBand; --Index) {	// The last drawn is on top
			if (MouseX >= Bands[Index].X0 && MouseX <= Bands[Index].X1) {
				HoveredBand = &Bands[Index];
			}
		}
	}
	if (ImGui::IsItemActivated()) {
		ReleaseSelection();
		Replay.StopPlayback(/*bSettleTracks*/ false);	// The user takes the head; letting go settles
		bMarkerPressed = HoveredBand != nullptr;
		if (HoveredBand) {
			PressedMarkerTime = FMath::Clamp(XToTime(MouseX), Start, End);
			PressedMarkerFocus = HoveredBand->Marker->Focus;
		}
	}
	if (bMarkerPressed && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
		bMarkerPressed = false;	// A drag that started on a marker scrubs
	}
	if (ImGui::IsItemActive() && !bMarkerPressed && End > Start) {
		const double Time = XToTime(MouseX);
		if (!Replay.IsScrubbing() || Time != Head) {
			Replay.Seek(Time);
		}
	}
	if (ImGui::IsItemDeactivated()) {
		if (bMarkerPressed) {
			JumpToMarker(Replay, PressedMarkerTime, PressedMarkerFocus);
		} else {
			Replay.SettleSeek();
		}
		bMarkerPressed = false;
	}

	ImDrawList* DrawList = ImGui::GetWindowDrawList();
	const float Rounding = Style.FrameRounding;
	DrawList->AddRectFilled(Min, Max, ImGui::GetColorU32(ImGuiCol_FrameBg), Rounding);
	const float HeadX = TimeToX(Replay.GetHeadTime());
	DrawList->AddRectFilled(Min, ImVec2(HeadX, Max.y), ImGui::GetColorU32(ImGuiCol_SliderGrab, 0.35f), Rounding);

	// Marker bands in their own colour, opaque, so a band drawn later covers the one under it instead of blending with it
	// (worse congestion over the milder around it); the hovered one outlined on top. Under the ticks and the head
	for (const FMarkerBand& Band : Bands) {
		const FLinearColor& Color = Band.Marker->Color;
		DrawList->AddRectFilled(ImVec2(Band.X0, Min.y), ImVec2(Band.X1, Max.y), ImGui::GetColorU32(ImVec4(Color.R, Color.G, Color.B, 1.f)));
	}
	if (HoveredBand) {
		DrawList->AddRect(ImVec2(HoveredBand->X0, Min.y), ImVec2(HoveredBand->X1, Max.y), ImGui::GetColorU32(ImGuiCol_Text), 0.f, 2.f);
	}

	// Ticks with labels, spaced at least MinTickSpacing apart
	constexpr float MinTickSpacing = 70.f;
	static constexpr double Steps[] = { 1.0, 5.0, 10.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1800.0, 3600.0 };
	double Step = Steps[UE_ARRAY_COUNT(Steps) - 1];
	for (const double Candidate : Steps) {
		if (Candidate / Span * Width >= MinTickSpacing) {
			Step = Candidate;
			break;
		}
	}
	const ImU32 TickColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
	for (double Time = FMath::CeilToDouble(Start / Step) * Step; Time <= End; Time += Step) {
		const float X = TimeToX(Time);
		DrawList->AddLine(ImVec2(X, Max.y - Height * 0.3f), ImVec2(X, Max.y), TickColor);
		const FTCHARToUTF8 Label(*FormatReplayTime(Time, false));
		if (X + ImGui::CalcTextSize(Label.Get()).x + 4.f < Max.x) {
			DrawList->AddText(ImVec2(X + 3.f, Min.y + (Height - ImGui::GetTextLineHeight()) * 0.5f), TickColor, Label.Get());
		}
	}

	// The head: a line with a handle on top
	const ImU32 HeadColor = ImGui::GetColorU32(Replay.IsScrubbing() ? ImGuiTheme::WarningColor : ImGui::GetStyleColorVec4(ImGuiCol_Text));
	DrawList->AddLine(ImVec2(HeadX, Min.y), ImVec2(HeadX, Max.y), HeadColor, 2.f);
	DrawList->AddTriangleFilled(ImVec2(HeadX - 5.f, Min.y), ImVec2(HeadX + 5.f, Min.y), ImVec2(HeadX, Min.y + 6.f), HeadColor);

	if (bHovered && !ImGui::IsItemActive()) {
		DrawList->AddLine(ImVec2(MouseX, Min.y), ImVec2(MouseX, Max.y), ImGui::GetColorU32(ImGuiCol_Text, 0.4f));
		if (HoveredBand) {
			DrawMarkerTooltip(HoveredBand->Source, *HoveredBand->Marker, XToTime(MouseX));
		} else {
			HoveredMarkerKey.Reset();
			ImGui::SetTooltip("%s\nClick to see the simulation at this moment", TCHAR_TO_UTF8(*FormatReplayTime(XToTime(MouseX))));
		}
	} else {
		HoveredMarkerKey.Reset();
	}

	ImGui::SameLine();
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(TCHAR_TO_UTF8(*Readout));
}

void UImGuiSystem::DrawMarkerTooltip(FName Source, const FReplayTimelineMarker& Marker, double MouseTime) {
	ImGui::BeginTooltip();
	ImGui::Text("%s\n%s - %s", TCHAR_TO_UTF8(*Marker.Label),
		TCHAR_TO_UTF8(*FormatReplayTime(Marker.Start)), TCHAR_TO_UTF8(*FormatReplayTime(Marker.End)));

	// A picture of its moment (the worst, for congestion), rendered once and cached. Only once the pointer has rested on
	// the band a moment: sweeping across the timeline doesn't render a picture for every band it passes. Keyed on the
	// start, not the end, which a live congestion keeps moving.
	const double Now = FPlatformTime::Seconds();
	const TPair<FName, double> MarkerKey(Source, Marker.Start);
	const bool bNewMarker = !HoveredMarkerKey.IsSet() || !(HoveredMarkerKey.GetValue() == MarkerKey);
	if (bNewMarker) {
		HoveredMarkerKey = MarkerKey;
		HoverMarkerSince = Now;
	}
	UReplaySnapshotSubsystem* Snapshots = GetWorld()->GetSubsystem<UReplaySnapshotSubsystem>();
	const bool bRested = (Now - HoverMarkerSince) >= SnapshotHoverDelay;
	if (UTexture2D* Picture = (Snapshots && bRested) ? Snapshots->FindOrRender(Marker) : nullptr) {
		ImGui::Image(Picture, ImVec2(UReplaySnapshotSubsystem::Width, UReplaySnapshotSubsystem::Height));
		ImGui::TextDisabled("At %s", TCHAR_TO_UTF8(*FormatReplayTime(Marker.FocusTime.GetValue())));
	}

	ImGui::Text("Click to see the simulation at %s%s", TCHAR_TO_UTF8(*FormatReplayTime(MouseTime)),
		Marker.Focus.IsSet() ? ", looking at where it happened" : "");
	ImGui::EndTooltip();
}

void UImGuiSystem::DrawCongestionControls(UCrowdReplaySubsystem& Replay) {
	UCongestionMarkerSubsystem* Congestion = GetWorld()->GetSubsystem<UCongestionMarkerSubsystem>();
	if (!Congestion) {
		return;
	}

	// The filter: which congestion levels (Fruin levels of service) get bands, each with the density it starts at in each
	// kind of area (the layout's tables, View > Heatmap). None ticked: all of them
	const UHeatmapLayoutSubsystem* HeatmapLayout = GetWorld()->GetSubsystem<UHeatmapLayoutSubsystem>();
	const FFruinScales Scales = HeatmapLayout ? HeatmapLayout->GetSettings().Scales : FFruinScales();
	FString Preview = TEXT("Congestion: ");
	if (Congestion->IsFilterCleared()) {
		Preview += TEXT("All");
	} else {
		TArray<FString> Ticked;
		for (const ECongestionLevel Level : UCongestionMarkerSubsystem::Levels) {
			if (Congestion->IsLevelTicked(Level)) {
				Ticked.Add(GetCongestionLevelName(Level));
			}
		}
		Preview += FString::Join(Ticked, TEXT(", "));
	}
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.f);
	if (ImGui::BeginCombo("##CongestionLevels", TCHAR_TO_UTF8(*Preview))) {
		for (const ECongestionLevel Level : UCongestionMarkerSubsystem::Levels) {
			const TCHAR Letter = GetCongestionLetter(Level);
			const FLinearColor Color(FruinLOS::GetColor(Letter));
			ImGui::PushID(int32(Level));
			ImGui::ColorButton("##Swatch", ImVec4(Color.R, Color.G, Color.B, 1.f), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoBorder,
				ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
			ImGui::SameLine(0.f, ImGui::GetStyle().ItemInnerSpacing.x);
			bool bTicked = Congestion->IsLevelTicked(Level);
			if (ImGui::Checkbox(TCHAR_TO_UTF8(*GetCongestionLevelName(Level)), &bTicked)) {
				Congestion->SetLevelTicked(Level, bTicked);
			}
			ImGui::SetItemTooltip("LOS %c from walkway %.2f, stairway %.2f, queuing %.2f people/m²", char(Letter),
				Scales.Walkway.GetMinDensity(Letter), Scales.Stairway.GetMinDensity(Letter), Scales.Queuing.GetMinDensity(Letter));
			ImGui::PopID();
		}
		ImGui::Separator();
		ImGui::BeginDisabled(Congestion->IsFilterCleared());
		if (ImGui::Button("Clear filter")) {
			Congestion->ClearLevelFilter();
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Shows every level (D, E and F) again");
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("Congestion on the timeline (Fruin levels of service, each spot by its kind of area's table):\n"
		"a band in a level's colour where the worst spot stays at that level or worse for a while, worse levels drawn over milder ones.\n"
		"Tick levels to show only those. Click a band to see what led to it.");

	// Previous / next congestion marker from the head
	const TArray<FReplayTimelineMarker>* Markers = Replay.GetMarkers().Find(UCongestionMarkerSubsystem::MarkerSource);
	const TConstArrayView<FReplayTimelineMarker> MarkerView = Markers ? TConstArrayView<FReplayTimelineMarker>(*Markers) : TConstArrayView<FReplayTimelineMarker>();
	const double Head = Replay.GetHeadTime();
	const FReplayTimelineMarker* Previous = UCongestionMarkerSubsystem::FindAdjacentMarker(MarkerView, Head, MarkerLeadSeconds, Replay.GetStartTime(), false);
	const FReplayTimelineMarker* Next = UCongestionMarkerSubsystem::FindAdjacentMarker(MarkerView, Head, MarkerLeadSeconds, Replay.GetStartTime(), true);
	// Copied before jumping: a jump may change the markers
	auto Jump = [this, &Replay](const FReplayTimelineMarker& Marker) {
		const double Time = FMath::Max(Marker.Start - MarkerLeadSeconds, Replay.GetStartTime());
		const TOptional<FVector> Focus = Marker.Focus;
		JumpToMarker(Replay, Time, Focus);
	};

	ImGui::SameLine(0.f, ImGui::GetStyle().ItemInnerSpacing.x);
	ImGui::BeginDisabled(!Previous);
	if (ImGui::Button(ICON_FA_CHEVRON_LEFT "##PreviousCongestion")) {
		Jump(*Previous);
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Previous congestion: shows it from %.0f s before, looking at where it happened", MarkerLeadSeconds);
	ImGui::SameLine(0.f, ImGui::GetStyle().ItemInnerSpacing.x);
	ImGui::BeginDisabled(!Next);
	if (ImGui::Button(ICON_FA_CHEVRON_RIGHT "##NextCongestion")) {
		Jump(*Next);
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Next congestion: shows it from %.0f s before, looking at where it happened", MarkerLeadSeconds);
}

void UImGuiSystem::JumpToMarker(UCrowdReplaySubsystem& Replay, double Time, const TOptional<FVector>& Focus) {
	// The seek may delete or make again objects: let go of the gizmo and selection first
	ReleaseSelection();
	Replay.StopPlayback(/*bSettleTracks*/ false);	// Settled below, at the new head
	Replay.Seek(Time);
	Replay.SettleSeek();
	ReplayMessage.Reset();
	bReplayFailed = false;
	if (Focus.IsSet()) {
		const TOptional<FCameraFramingResult> View = FocusCameraOn(Focus.GetValue());
		if (View.IsSet() && !View->bFullyVisible) {
			ReplayMessage = FString::Printf(TEXT("No clear view of that spot: %.0f%% of it in sight from the best place found"), View->Visibility * 100.f);
		}
	}
}

TOptional<FCameraFramingResult> UImGuiSystem::FocusCameraOn(const FVector& Point) {
	APlayerController* PlayerController = GetWorld()->GetFirstPlayerController();
	APawn* Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
	if (!Pawn) {
		return {};
	}
	// A view with nothing in the way, as close as can be to the camera's own heading (no spinning round); the pawn and
	// what it owns (the gizmo) aren't in the way
	const FCameraFramingResult View = FrameCameraOn(*GetWorld(), MakePlayerFramingRequest(*GetWorld(), Point));
	Pawn->SetActorLocation(View.Location, false, nullptr, ETeleportType::TeleportPhysics);
	Pawn->SetActorRotation(View.Rotation);
	PlayerController->SetControlRotation(View.Rotation);
	return View;
}

void UImGuiSystem::DrawReplayWindow() {
	if (!bShowReplayWindow) {
		return;
	}
	UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	if (!Replay) {
		bShowReplayWindow = false;
		return;
	}
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(400.f, 0.f), ImGuiCond_Appearing);
	if (!ImGui::Begin(ReplayWindowName, &bShowReplayWindow, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}

	if (bSavedReplaysDirty) {
		SavedReplays = UCrowdReplaySubsystem::FindSavedReplays();
		bSavedReplaysDirty = false;
	}

	ImGui::InputText("Name", ReplayNameBuffer, UE_ARRAY_COUNT(ReplayNameBuffer));
	const FString ReplayName = UCrowdReplaySubsystem::CleanReplayName(UTF8_TO_TCHAR(ReplayNameBuffer));
	const bool bExists = SavedReplays.Contains(ReplayName);

	ImGui::BeginDisabled(ReplayName.IsEmpty());
	if (ImGui::Button(bExists ? "Overwrite" : "Save")) {
		const auto Save = [this, ReplayName](FString&) {
			if (UCrowdReplaySubsystem* ReplayNow = UCrowdReplaySubsystem::Get(GetWorld())) {
				bReplayFailed = !ReplayNow->SaveToFile(UCrowdReplaySubsystem::GetReplayFilePath(ReplayName), ReplayMessage);
				bSavedReplaysDirty = true;
			}
			return true;
		};
		ConfirmIf(bExists, FLayoutConfirmRequest::Ask(TEXT("Overwrite?"),
			FString::Printf(TEXT("The saved replay \"%s\" is replaced by this run."), *ReplayName), TEXT("Overwrite"), Save));
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Saves everything recorded so far: the crowd, the layout's changes and the gate counts");

	ImGui::SameLine();
	ImGui::BeginDisabled(!bExists);
	if (ImGui::Button("Load")) {
		const auto Load = [this, ReplayName](FString&) {
			if (UCrowdReplaySubsystem* ReplayNow = UCrowdReplaySubsystem::Get(GetWorld())) {
				// The replay's layout replaces the placed objects: let go of the gizmo and selection first
				ReleaseSelection();
				bReplayFailed = !ReplayNow->LoadFromFile(UCrowdReplaySubsystem::GetReplayFilePath(ReplayName), ReplayMessage);
			}
			return true;
		};
		ConfirmIf(IsRecordingWorthAsking(*Replay), FLayoutConfirmRequest::Ask(FString::Printf(TEXT("Load \"%s\"?"), *ReplayName),
			FString::Printf(TEXT("The current run (%s recorded) and its layout are replaced by the replay.\nSave it first to keep it."),
				*CrowdReportStyle::FormatTime(GetRecordedSeconds(*Replay))),
			TEXT("Load"), Load));
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Replaces the current run with the replay, shown paused at its end.\nRun from Here carries on from any moment of it.");

	ImGui::SameLine();
	if (ImGui::Button("Refresh")) {
		bSavedReplaysDirty = true;
	}

	if (ImGui::BeginListBox("##SavedReplays", ImVec2(-FLT_MIN, 5.f * ImGui::GetTextLineHeightWithSpacing()))) {
		for (const FString& Saved : SavedReplays) {
			if (ImGui::Selectable(TCHAR_TO_UTF8(*Saved), Saved == ReplayName)) {
				FCStringAnsi::Strncpy(ReplayNameBuffer, TCHAR_TO_UTF8(*Saved), UE_ARRAY_COUNT(ReplayNameBuffer));
			}
		}
		ImGui::EndListBox();
	}

	if (!ReplayMessage.IsEmpty()) {
		ImGui::PushStyleColor(ImGuiCol_Text, bReplayFailed ? ImGuiTheme::FailureColor : ImGuiTheme::SuccessColor);
		ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*ReplayMessage));
		ImGui::PopStyleColor();
	}
	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	ImGui::TextWrapped("Recorded: %s of simulation", TCHAR_TO_UTF8(*FormatReplayTime(Replay->GetEndTime() - Replay->GetStartTime())));
	ImGui::TextWrapped("Folder: %s", TCHAR_TO_UTF8(*UCrowdReplaySubsystem::GetReplayDirectory()));
	ImGui::TextWrapped("A replay doesn't include imported model files: load it where the same models are in the palette.");
	ImGui::PopStyleColor();

	ImGui::End();
}
