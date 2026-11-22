// The Import Floorplan panel of UImGuiSystem (File > Import floorplan), and its clicks on the floorplan (measuring the
// scale, drawing the keep area) and what it draws over the 3D view: kept out of ImGuiSystem.cpp, which is long enough.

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

	/**
	 * All / None buttons, a hint, and a scrolling list (at most MaxRows high) of Num names with a checkbox each and a
	 * detail beside it, ticked when in Ticked (case ignored, as CAD names are); ticking adds the name, unticking removes it.
	 * Id keeps the widgets of two lists apart
	 */
	void DrawNameChecklist(const char* Id, const char* Hint, int32 Num, int32 MaxRows, TFunctionRef<FString(int32)> Name,
		TFunctionRef<FString(int32)> Detail, TArray<FString>& Ticked) {
		ImGui::PushID(Id);
		if (ImGui::SmallButton("All")) {
			Ticked.Reset();
			for (int32 Index = 0; Index < Num; ++Index) {
				Ticked.Add(Name(Index));
			}
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("None")) {
			Ticked.Reset();
		}
		ImGui::SameLine();
		ImGui::TextDisabled("%s", Hint);
		const float RowHeight = ImGui::GetFrameHeightWithSpacing();
		const float ListHeight = FMath::Min(RowHeight * Num, RowHeight * MaxRows) + ImGui::GetStyle().WindowPadding.y;
		if (ImGui::BeginChild("##List", ImVec2(0.f, ListHeight), ImGuiChildFlags_Borders)) {
			for (int32 Index = 0; Index < Num; ++Index) {
				const FString ItemName = Name(Index);
				auto IsThis = [&ItemName](const FString& Other) { return Other.Equals(ItemName, ESearchCase::IgnoreCase); };
				bool bTicked = Ticked.ContainsByPredicate(IsThis);
				if (ImGui::Checkbox(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s##%d"), *ItemName, Index)), &bTicked)) {
					if (bTicked) {
						Ticked.Add(ItemName);
					} else {
						Ticked.RemoveAll(IsThis);
					}
				}
				ImGui::SameLine();
				ImGui::TextDisabled("%s", TCHAR_TO_UTF8(*Detail(Index)));
			}
		}
		ImGui::EndChild();
		ImGui::PopID();
	}
}

void UImGuiSystem::OpenSiteImportWindow() {
	bShowSiteImportWindow = true;
	ImGui::SetWindowFocus(SiteImportWindowName);
}

void UImGuiSystem::SetSiteImportMessage(const FString& Message, bool bFailed) {
	SiteImportMessage = Message;
	bSiteImportFailed = bFailed;
}

void UImGuiSystem::DrawSiteImportWindow() {
	USiteImportSubsystem* Importer = GetWorld()->GetSubsystem<USiteImportSubsystem>();
	if (!bShowSiteImportWindow || !Importer) {
		// Measuring and drawing the keep area belong to the panel: closing it stops them
		StopFloorplanClicks();
		return;
	}

	// A floating dialog like Save / Load: it's used once per station, not kept docked
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(440.f, 0.f), ImGuiCond_Appearing);
	if (!ImGui::Begin(SiteImportWindowName, &bShowSiteImportWindow, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
		ImGui::End();
		return;
	}

	// --- The picture or drawing
	if (ImGui::Button(ICON_FA_IMAGE "  Open floorplan (picture or DXF)...")) {
		FString Path, Error;
		if (Importer->OpenFileDialog(Path, Error)) {
			if (Importer->LoadFloorplan(Path, Error)) {
				if (Importer->IsDrawing()) {
					SetSiteImportMessage(FString::Printf(TEXT("Opened %s: %d of its %d layers ticked as walls. Check them, then generate"),
						*Importer->GetFloorplanName(), Importer->GetDrawingSettings().WallLayers.Num(), Importer->GetDrawing().Layers.Num()), false);
				} else {
					// A plan drawn at an angle would give staircase walls: measure its angle straight away (0 for a straight plan)
					FFloorplanSettings Settings = Importer->GetSettings();
					Settings.WallAngle = Importer->DetectWallAngle();
					Importer->SetSettings(Settings);
					SetSiteImportMessage(FMath::IsNearlyZero(Settings.WallAngle, 0.05)
						? FString::Printf(TEXT("Opened %s"), *Importer->GetFloorplanName())
						: FString::Printf(TEXT("Opened %s. Its walls run at %.1f degrees: Wall angle set to that"), *Importer->GetFloorplanName(), Settings.WallAngle), false);
				}
				StopFloorplanClicks();
			} else {
				SetSiteImportMessage(Error, true);
			}
		} else if (!Error.IsEmpty()) {
			SetSiteImportMessage(Error, true);
		}
	}
	const bool bUnreadable = !Importer->HasFloorplan() && !Importer->GetSourceFile().IsEmpty();
	if (bUnreadable) {
		// The layout's floorplan couldn't be read: still saved with it until removed
		ImGui::TextColored(ImGuiTheme::FailureColor, "%s couldn't be read", TCHAR_TO_UTF8(*Importer->GetFloorplanName()));
		ImGui::SameLine();
		if (ImGui::SmallButton("Remove")) {
			Importer->ClearFloorplan();
			SetSiteImportMessage(TEXT("Floorplan removed"), false);
		}
		ImGui::SetItemTooltip("It's kept with the layout until removed or replaced by another floorplan.");
	} else if (!Importer->HasFloorplan()) {
		ImGui::TextDisabled("A PNG, JPG or BMP picture, or a DXF drawing.\nA PDF: export the page as PNG. A DWG: convert it to DXF first.");
	} else {
		if (Importer->IsDrawing()) {
			const FDxfDrawing& Drawing = Importer->GetDrawing();
			ImGui::Text("%s  (%d lines on %d layers)", TCHAR_TO_UTF8(*Importer->GetFloorplanName()), Drawing.Segments.Num(), Drawing.Layers.Num());
		} else {
			const FIntPoint Size = Importer->GetFloorplanSize();
			ImGui::Text("%s  (%d x %d px)", TCHAR_TO_UTF8(*Importer->GetFloorplanName()), Size.X, Size.Y);
		}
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
			StopFloorplanClicks();
			SetSiteImportMessage(TEXT("Floorplan removed; the walls made from it stay"), false);
		}
		ImGui::SetItemTooltip("Takes the floorplan away (and out of the layout when it's next saved). The walls stay.");

		// --- Keep area: clicked on the floorplan, which must be shown (stopping is always possible)
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted("Keep area:");
		ImGui::SameLine();
		ImGui::BeginDisabled(!bPickingKeepArea && !Importer->IsShowingPicture());
		if (ImGui::SmallButton(bPickingKeepArea ? "Stop drawing" : (Importer->HasKeepArea() ? "Draw again" : "Draw"))) {
			bPickingKeepArea = !bPickingKeepArea;
			KeepAreaFirstCorner.Reset();
			// Clicks go to one thing at a time: measuring in progress stops (a finished measurement waiting for Set scale stays)
			if (bPickingKeepArea && bMeasuringScale) {
				bMeasuringScale = false;
				MeasurePoints.Reset();
			}
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Click two opposite corners on the floorplan: only walls inside are made.\n"
			"Cuts away a title block, tables or a legend beside the plan.");
		ImGui::SameLine();
		ImGui::BeginDisabled(!Importer->HasKeepArea());
		if (ImGui::SmallButton("Whole plan")) {
			Importer->ClearKeepArea();
			SetSiteImportMessage(TEXT("Keep area cleared: walls come from the whole plan. Generate again"), false);
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::TextDisabled(bPickingKeepArea ? (!KeepAreaFirstCorner.IsSet() ? "Click one corner" : "Click the opposite corner")
			: (Importer->HasKeepArea() ? "(outlined on the floor)" : "(the whole plan)"));
	}

	// An unreadable drawing has no layers to show (its settings stay saved); a picture's settings are always shown
	if (!Importer->IsDrawing()) {
		DrawPictureSettings(*Importer);
	} else if (!bUnreadable) {
		DrawDrawingSettings(*Importer);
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
		SetSiteImportMessage(Message, !bGenerated);
	}
	ImGui::EndDisabled();
	const int32 NumGenerated = Importer->GetGeneratedCount();
	ImGui::SameLine();
	ImGui::BeginDisabled(NumGenerated == 0);
	if (ImGui::Button(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s  Clear generated (%d)###ClearGenerated"), UTF8_TO_TCHAR(ICON_FA_TRASH), NumGenerated)))) {
		HideGizmoIfOnGeneratedWall();
		SetSiteImportMessage(FString::Printf(TEXT("Removed %d walls"), Importer->ClearGenerated()), false);
	}
	ImGui::EndDisabled();

	if (!SiteImportMessage.IsEmpty()) {
		ImGui::PushStyleColor(ImGuiCol_Text, bSiteImportFailed ? ImGuiTheme::FailureColor : ImGuiTheme::SuccessColor);
		ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*SiteImportMessage));
		ImGui::PopStyleColor();
	}

	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	ImGui::TextWrapped("The plan is centred on the world origin, the top of the plan towards +X. The walls are ordinary "
		"Wall objects: fix them with the gizmo, add start and end points, then save; the floorplan and these settings are saved "
		"with the layout. Generating again replaces the generated walls (also ones brought back by Ctrl+Z); one Ctrl+Z undoes "
		"a Generate or a Clear.");
	ImGui::PopStyleColor();

	ImGui::End();

	DrawFloorplanOverlay();
}

void UImGuiSystem::DrawDrawingSettings(USiteImportSubsystem& Importer) {
	// Edited on a copy, handed back when changed (SetDrawingSettings redraws the drawing on the floor when needed)
	FDxfSettings Settings = Importer.GetDrawingSettings();
	const FDxfDrawing& Drawing = Importer.GetDrawing();

	// --- Units: the file's own, or another when it has none or the wrong one
	ImGui::SeparatorText("Units");
	auto UnitsLabel = [&Drawing](int32 Code) {
		return Code >= 0 ? SiteImport::GetUnitsName(Code) : FString::Printf(TEXT("From the file (%s)"), *SiteImport::GetUnitsName(Drawing.FileUnits));
	};
	if (ImGui::BeginCombo("Drawing units", TCHAR_TO_UTF8(*UnitsLabel(Settings.Units)))) {
		TArray<int32> Choices = SiteImport::GetSupportedUnits();
		Choices.Insert(-1, 0);
		for (const int32 Code : Choices) {
			if (ImGui::Selectable(TCHAR_TO_UTF8(*UnitsLabel(Code)), Settings.Units == Code)) {
				Settings.Units = Code;
			}
		}
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("One drawing unit in the real station. Building plans are usually drawn in millimetres.");
	const FVector2D PlanSize = Importer.GetDrawingPlanSizeMetres();
	if (Importer.HasKeepArea() && PlanSize.IsZero()) {
		ImGui::TextColored(ImGuiTheme::FailureColor, "No wall lines inside the keep area");
	} else if (PlanSize.GetMax() < USiteImportSubsystem::MinDrawingSizeMetres) {
		ImGui::TextColored(ImGuiTheme::FailureColor, "The wall layers cover only %.2f x %.2f m: check the units", PlanSize.Y, PlanSize.X);
	} else {
		ImGui::TextDisabled("The wall layers cover %.1f x %.1f m", PlanSize.Y, PlanSize.X);
	}

	// --- Wall layers
	ImGui::SeparatorText("Wall layers");
	DrawNameChecklist("WallLayers", "Tick the layers the walls are drawn on (e.g. A-WALL)", Drawing.Layers.Num(), 8,
		[&Drawing](int32 Index) { return Drawing.Layers[Index].Name; },
		[&Drawing](int32 Index) { return FString::Printf(TEXT("%d lines"), Drawing.Layers[Index].NumSegments); },
		Settings.WallLayers);

	// --- Blocks left out, even on a wall layer (doors, furniture)
	if (!Drawing.Blocks.IsEmpty()) {
		ImGui::SeparatorText("Leave out blocks");
		DrawNameChecklist("ExcludedBlocks", "Ticked blocks are never walls (doors, furniture)", Drawing.Blocks.Num(), 6,
			[&Drawing](int32 Index) { return Drawing.Blocks[Index].Name; },
			[&Drawing](int32 Index) { return FString::Printf(TEXT("%d placed, %d lines"), Drawing.Blocks[Index].NumInserts, Drawing.Blocks[Index].NumSegments); },
			Settings.ExcludedBlocks);
		ImGui::SetItemTooltip("Blocks named *U... are dynamic blocks: CAD gives them no readable name. A block nested in\n"
			"another counts as the outer one (a whole plan inserted as one block can't have its doors left out).");
	}

	if (Drawing.EntitiesSkipped > 0) {
		ImGui::TextDisabled("%d texts, dimensions, hatches, arcs and circles skipped", Drawing.EntitiesSkipped);
	}
	if (ImGui::SmallButton("Centre on the wall layers")) {
		Importer.CentreDrawingOnWallLayers();
		Settings = Importer.GetDrawingSettings();
		SetSiteImportMessage(TEXT("The wall layers' centre is now at the world origin: generate again to move the walls"), false);
	}
	ImGui::SetItemTooltip("The drawing's place is fixed when it's opened, so ticking layers doesn't move it.\n"
		"This puts the middle of the ticked layers at the world origin instead (the walls move when generated again).");

	// --- Walls
	ImGui::SeparatorText("Walls");
	DragMetres("Two lines closer than", Settings.MaxPairGap, 0.01, 0.0, 2.0);
	ImGui::SetItemTooltip("Two parallel lines closer than this are one wall drawn as its two faces: one Wall as thick as\n"
		"they're apart. Keep it below the narrowest corridor.");
	DragMetres("Single-line thickness", Settings.SingleLineThickness, 0.01, ULayoutEditorSystem::MinBlockSize, 2.0);
	ImGui::SetItemTooltip("Thickness of a wall drawn as one line.");
	DragMetres("Ignore lines shorter than", Settings.MinSegmentLength, 0.01, 0.0, 5.0);
	ImGui::SetItemTooltip("Shorter lines on the wall layers (hatching, ticks) aren't made into walls,\n"
		"unless they're part of a longer outline (a small round column).");
	DragMetres("Wall height", Settings.WallHeight, 0.05, 0.5, 20.0);
	if (Settings != Importer.GetDrawingSettings()) {
		Importer.SetDrawingSettings(Settings);
	}
}

void UImGuiSystem::DrawPictureSettings(USiteImportSubsystem& Importer) {
	// Edited on a copy, handed back when changed (SetSettings resizes the picture to a new scale)
	FFloorplanSettings Settings = Importer.GetSettings();

	// --- Scale: typed, or measured by clicking the two ends of something of known length on the picture
	ImGui::SeparatorText("Scale");
	DragMetres("Metres per pixel", Settings.MetresPerPixel, 0.0005, USiteImportSubsystem::MinMetresPerPixel, USiteImportSubsystem::MaxMetresPerPixel, "%.4f m");
	ImGui::SetItemTooltip("Real size of one pixel. Easiest: Measure below. By hand: a length you know in metres / its length in pixels.");
	// Clicking on the picture needs it shown (stopping is always possible)
	ImGui::BeginDisabled(!bMeasuringScale && (!Importer.HasFloorplan() || !Importer.IsShowingPicture()));
	if (ImGui::Button(bMeasuringScale ? "Stop measuring" : "Measure on the picture")) {
		const bool bStart = !bMeasuringScale;
		StopFloorplanClicks();
		bMeasuringScale = bStart;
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
			if (Importer.SetScaleFromMeasurement(MeasuredPixels, MeasuredMetres)) {
				Settings = Importer.GetSettings();
				SetSiteImportMessage(FString::Printf(TEXT("Scale set: %.4f m per pixel"), Settings.MetresPerPixel), false);
				MeasurePoints.Reset();
			} else {
				SetSiteImportMessage(FString::Printf(TEXT("%.2f m over %.0f px is outside %.4f - %.0f m per pixel"), MeasuredMetres, MeasuredPixels,
					USiteImportSubsystem::MinMetresPerPixel, USiteImportSubsystem::MaxMetresPerPixel), true);
			}
		}
	}
	if (Importer.HasFloorplan()) {
		const FVector2D PlanSize = Importer.GetPlanSizeMetres();
		ImGui::TextDisabled("The plan is %.1f x %.1f m", PlanSize.Y, PlanSize.X);
	}

	ImGui::SeparatorText("Walls");
	// A negative threshold is the automatic one; unticking starts the slider from it
	bool bAutomaticThreshold = Settings.Threshold < 0;
	if (ImGui::Checkbox("Automatic threshold", &bAutomaticThreshold)) {
		Settings.Threshold = bAutomaticThreshold ? -1 : (Importer.HasFloorplan() ? Importer.GetAutomaticThreshold() : 128);
	}
	ImGui::SetItemTooltip("Picks the grey level between the walls and the paper from the picture.");
	if (bAutomaticThreshold) {
		if (Importer.HasFloorplan()) {
			ImGui::SameLine();
			ImGui::TextDisabled("(%d)", Importer.GetAutomaticThreshold());
		}
	} else {
		ImGui::SliderInt("Threshold", &Settings.Threshold, 0, 255, "%d", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SetItemTooltip("Pixels this dark or darker are walls (0 black, 255 white).");
	}
	ImGui::Checkbox("Light walls on dark background", &Settings.bInvert);
	DragMetres("Ignore marks smaller than", Settings.MinMarkSize, 0.01, 0.0, 10.0);
	ImGui::SetItemTooltip("Text, door numbers and symbols smaller than this (on both sides) aren't made into walls.");
	DragMetres("Ignore lines thinner than", Settings.MinLineThickness, 0.01, 0.0, 1.0);
	ImGui::SetItemTooltip("Lines thinner than this aren't made into walls, even where they touch one: door swings,\n"
		"table rules, dimension lines, frames. 0 = off. Keep it below the walls' thickness, and off for a\n"
		"plan that draws its walls as thin lines. Walls along the Wall angle are judged by their real\n"
		"thickness; lines at other angles count as up to 1.4 times thinner.");
	DragMetres("Close gaps up to", Settings.MaxGapWidth, 0.01, 0.0, 2.0);
	ImGui::SetItemTooltip("Fills gaps in walls (e.g. walls drawn as two lines). Keep it below the narrowest doorway,\n"
		"or doorways close. Rounded down to an even number of grid cells: the result says what was used.");
	DragMetres("Grid cell", Settings.CellSize, 0.01, ULayoutEditorSystem::MinBlockSize, 1.0);
	ImGui::SetItemTooltip("Walls are built on a grid this fine (at least one pixel). Coarser: fewer, blockier walls.");
	DragMetres("Wall angle", Settings.WallAngle, 0.1, -45.0, 45.0, "%.1f deg");
	ImGui::SetItemTooltip("The direction the walls run in. A plan drawn or scanned at an angle gives straight walls\n"
		"instead of staircases when this matches it. Detect measures it from the picture.");
	ImGui::SameLine();
	ImGui::BeginDisabled(!Importer.HasFloorplan());
	if (ImGui::SmallButton("Detect")) {
		Settings.WallAngle = Importer.DetectWallAngle();
		SetSiteImportMessage(FString::Printf(TEXT("The walls run at %.1f degrees"), Settings.WallAngle), false);
	}
	ImGui::EndDisabled();
	DragMetres("Wall height", Settings.WallHeight, 0.05, 0.5, 20.0);
	if (Settings != Importer.GetSettings()) {
		Importer.SetSettings(Settings);
	}
}

void UImGuiSystem::StopFloorplanClicks() {
	bMeasuringScale = false;
	MeasurePoints.Reset();
	bPickingKeepArea = false;
	KeepAreaFirstCorner.Reset();
}

bool UImGuiSystem::HandleFloorplanClick() {
	if (!IsTakingFloorplanClicks()) {
		return false;
	}
	USiteImportSubsystem* Importer = GetWorld()->GetSubsystem<USiteImportSubsystem>();
	// Measuring is for pictures (a drawing's scale is its units); the keep area for either
	if (!Importer || !Importer->HasFloorplan() || (bMeasuringScale && Importer->IsDrawing())) {
		StopFloorplanClicks();
		return false;
	}

	FVector Point;
	if (bPickingKeepArea) {
		ImGui::SetTooltip(!KeepAreaFirstCorner.IsSet() ? "Click one corner of the area to keep" : "Click the opposite corner");
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && GetFloorPointUnderMouse(Point)) {
			if (!KeepAreaFirstCorner.IsSet()) {
				KeepAreaFirstCorner = Point;
			} else {
				const bool bSet = Importer->SetKeepAreaFromWorld(KeepAreaFirstCorner.GetValue(), Point);
				SetSiteImportMessage(bSet ? TEXT("Keep area set: only walls inside it are made. Generate again")
					: TEXT("That's not an area over the plan's walls: draw it again"), !bSet);
				bPickingKeepArea = false;
				KeepAreaFirstCorner.Reset();
			}
		}
		return true;
	}

	ImGui::SetTooltip(MeasurePoints.IsEmpty() ? "Click one end of something you know the length of" : "Click the other end");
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

void UImGuiSystem::DrawFloorplanOverlay() const {
	ImDrawList* DrawList = ImGui::GetBackgroundDrawList(ImGui::GetMainViewport());
	// A closed outline through the corners (world), skipping edges with a corner behind the camera
	auto DrawOutline = [this, DrawList](const TArray<FVector>& Corners) {
		for (int32 Index = 0; Index < Corners.Num(); ++Index) {
			FVector2D From, To;
			if (ProjectToImGui(Corners[Index], From) && ProjectToImGui(Corners[(Index + 1) % Corners.Num()], To)) {
				DrawList->AddLine(ImVec2(float(From.X), float(From.Y)), ImVec2(float(To.X), float(To.Y)), ImGuiTheme::HighlightColor, 2.f);
			}
		}
	};

	// The keep area: the one being drawn (to the mouse), or the one set
	FVector Mouse;
	if (bPickingKeepArea && KeepAreaFirstCorner.IsSet() && GetFloorPointUnderMouse(Mouse)) {
		const FVector& First = KeepAreaFirstCorner.GetValue();
		DrawOutline({ First, FVector(Mouse.X, First.Y, First.Z), FVector(Mouse.X, Mouse.Y, First.Z), FVector(First.X, Mouse.Y, First.Z) });
	} else if (const USiteImportSubsystem* Importer = GetWorld()->GetSubsystem<USiteImportSubsystem>()) {
		TArray<FVector> Corners;
		if (Importer->IsShowingPicture() && Importer->GetKeepAreaWorldCorners(Corners)) {
			DrawOutline(Corners);
		}
	}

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
	const ImVec2 Start(float(Start2D.X), float(Start2D.Y));
	DrawList->AddCircleFilled(Start, 5.f, ImGuiTheme::HighlightColor);
	if (bHasEnd && ProjectToImGui(End, End2D)) {
		const ImVec2 EndPoint(float(End2D.X), float(End2D.Y));
		DrawList->AddLine(Start, EndPoint, ImGuiTheme::HighlightColor, 2.f);
		DrawList->AddCircleFilled(EndPoint, 5.f, ImGuiTheme::HighlightColor);
	}
}
