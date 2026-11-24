// The Heatmap panel of UImGuiSystem (View > Heatmap): where the heatmaps and their levels are (Show areas), the levels,
// the Fruin tables per kind of area and how it's drawn, all saved with the layout (UHeatmapLayoutSubsystem); and the
// selected Density Area's kind. Kept out of ImGuiSystem.cpp, which is long enough.
//
// "Level" is a floor of the station here (FHeatmapLevel); a level of service is "LOS".

#include "ImGuiSystem.h"
#include "ImGuiTheme.h"
#include "Components/BoxComponent.h"
#include "DensityArea.h"
#include "DensityHeatmap.h"
#include "Engine/World.h"
#include "HeatmapLayoutSubsystem.h"
#include "LayoutUndoRedoSystem.h"
#include "ThirdParty/IconsFontAwesome6.h"

#include <imgui.h>

namespace {
	/** Shown name###ID: also the key ImGui.ini saves its place under */
	const char* const HeatmapWindowName = "Heatmap###HeatmapSettings";

	/** A new level goes this far above the highest (cm) */
	constexpr float NewLevelSpacing = 500.f;

	constexpr ImGuiTableFlags TableFlags = ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH;

	const ImU32 HeatmapAreaColor = IM_COL32(255, 165, 0, 220);	// Orange, like the Area box in the editor
	const ImU32 SplitColor = IM_COL32(255, 255, 255, 160);

	constexpr const char* LosLetters[] = { "A", "B", "C", "D", "E", "F" };

	/** A LOS's colour (0 A ... 5 F) as the heatmap draws it, opaque */
	ImVec4 LosColor(int32 LosIndex) {
		const FColor Color = FruinLOS::GetLosColor(LosIndex);	// sRGB, as ImGui takes it
		return ImVec4(Color.R / 255.f, Color.G / 255.f, Color.B / 255.f, 1.f);
	}

	/** A level's own colour (its plane's), for its outline and label */
	ImU32 LevelColor(int32 LevelIndex, uint8 Alpha = 230) {
		const FColor Color = UHeatmapLayoutSubsystem::GetLevelColor(LevelIndex).ToFColor(true);
		return IM_COL32(Color.R, Color.G, Color.B, Alpha);
	}

	ImVec4 AreaTypeColor(EFruinAreaType Type) {
		const FColor Color = ADensityArea::GetAreaTypeColor(Type);
		return ImVec4(Color.R / 255.f, Color.G / 255.f, Color.B / 255.f, 1.f);
	}

	const char* AreaTypeTooltip(EFruinAreaType Type) {
		switch (Type) {
		case EFruinAreaType::Stairway:
			return "Stairs and escalators (Fruin's stairway table). Escalators are stairways without a Density Area.";
		case EFruinAreaType::Queuing:
			return "Where people stand and wait: platforms, queues before gantries and escalators (Fruin's queuing table).";
		default:
			return "Where people walk: concourses, corridors, passageways (Fruin's walkway table). Everything is a walkway\n"
				"unless an escalator or a Density Area makes it something else.";
		}
	}

	/** One combo row per kind of area; true when Type changed */
	bool AreaTypeCombo(const char* Label, EFruinAreaType& Type) {
		bool bChanged = false;
		if (ImGui::BeginCombo(Label, TCHAR_TO_UTF8(GetFruinAreaTypeName(Type)))) {
			for (int32 Index = 0; Index < FruinAreaTypeCount; ++Index) {
				const EFruinAreaType Option = EFruinAreaType(Index);
				ImGui::PushStyleColor(ImGuiCol_Text, AreaTypeColor(Option));
				if (ImGui::Selectable(TCHAR_TO_UTF8(GetFruinAreaTypeName(Option)), Option == Type)) {
					Type = Option;
					bChanged = true;
				}
				ImGui::PopStyleColor();
				ImGui::SetItemTooltip("%s", AreaTypeTooltip(Option));
			}
			ImGui::EndCombo();
		}
		return bChanged;
	}

	/**
	 * Show areas' outlines over the 3D view (the planes are UHeatmapLayoutSubsystem's): each heatmap's box in orange, each
	 * level's floor in its colour with its name and height, and each split between two levels in white, labelled.
	 * Project: a world point to the ImGui screen, false behind the camera
	 */
	void DrawHeatmapAreas(TConstArrayView<ADensityHeatmap*> Heatmaps, TFunctionRef<bool(const FVector&, FVector2D&)> Project) {
		ImDrawList* DrawList = ImGui::GetBackgroundDrawList(ImGui::GetMainViewport());	// Under the panels, like the selection's

		// A line between two world points; skipped if either is behind the camera
		auto Line = [&Project, DrawList](const FVector& A, const FVector& B, ImU32 Color, float Thickness) {
			FVector2D ScreenA, ScreenB;
			if (Project(A, ScreenA) && Project(B, ScreenB)) {
				DrawList->AddLine(ImVec2(float(ScreenA.X), float(ScreenA.Y)), ImVec2(float(ScreenB.X), float(ScreenB.Y)), Color, Thickness);
			}
		};
		auto Label = [&Project, DrawList](const FVector& At, ImU32 Color, const FString& Text) {
			FVector2D Screen;
			if (Project(At, Screen)) {
				const ImVec2 Position(float(Screen.X) + 4.f, float(Screen.Y) - ImGui::GetFontSize() - 2.f);
				DrawList->AddText(ImVec2(Position.x + 1.f, Position.y + 1.f), IM_COL32(0, 0, 0, 200), TCHAR_TO_UTF8(*Text));
				DrawList->AddText(Position, Color, TCHAR_TO_UTF8(*Text));
			}
		};
		// The four corners of the area's footprint at a world height (the area is only turned about the vertical)
		auto FloorCorners = [](const FTransform& AreaTransform, const FVector& Extent, double Z, FVector (&OutCorners)[4]) {
			const FVector2D Signs[4] = { FVector2D(-1, -1), FVector2D(1, -1), FVector2D(1, 1), FVector2D(-1, 1) };
			for (int32 Index = 0; Index < 4; ++Index) {
				FVector Corner = AreaTransform.TransformPosition(FVector(Signs[Index].X * Extent.X, Signs[Index].Y * Extent.Y, 0.0));
				Corner.Z = Z;
				OutCorners[Index] = Corner;
			}
		};
		auto Rectangle = [&Line](const FVector (&Corners)[4], ImU32 Color, float Thickness) {
			for (int32 Index = 0; Index < 4; ++Index) {
				Line(Corners[Index], Corners[(Index + 1) % 4], Color, Thickness);
			}
		};

		for (int32 HeatmapIndex = 0; HeatmapIndex < Heatmaps.Num(); ++HeatmapIndex) {
			const ADensityHeatmap* Heatmap = Heatmaps[HeatmapIndex];
			if (!Heatmap || !Heatmap->Area) {
				continue;
			}
			const FTransform AreaTransform = Heatmap->Area->GetComponentTransform();
			const FVector Extent = Heatmap->Area->GetUnscaledBoxExtent();
			const FBox Bounds = Heatmap->Area->Bounds.GetBox();

			// The measured box: its bottom and top outlines and the edges joining them
			FVector Bottom[4], Top[4];
			FloorCorners(AreaTransform, Extent, Bounds.Min.Z, Bottom);
			FloorCorners(AreaTransform, Extent, Bounds.Max.Z, Top);
			Rectangle(Bottom, HeatmapAreaColor, 2.f);
			Rectangle(Top, HeatmapAreaColor, 2.f);
			for (int32 Index = 0; Index < 4; ++Index) {
				Line(Bottom[Index], Top[Index], HeatmapAreaColor, 1.f);
			}
			const FVector Size = Bounds.GetSize() / 100.0;
			Label(Top[3], HeatmapAreaColor, FString::Printf(TEXT("Heatmap %d  (%.0f x %.0f m, %.1f to %.1f m high)"),
				HeatmapIndex + 1, Size.X, Size.Y, Bounds.Min.Z / 100.0, Bounds.Max.Z / 100.0));

			// Each level's floor, labelled; and above every band but the highest, the split to the next one
			const TArray<FHeatmapLevel>& Levels = Heatmap->GetLevels();
			const TArray<HeatmapLevels::FBand> Bands = Heatmap->GetLevelBands();
			auto LevelName = [&Levels](const HeatmapLevels::FBand& Band) {
				return Levels.IsValidIndex(Band.LevelIndex) ? Levels[Band.LevelIndex].Name : FString();
			};
			for (int32 Index = 0; Index < Bands.Num(); ++Index) {
				const int32 LevelIndex = Bands[Index].LevelIndex;
				if (!Levels.IsValidIndex(LevelIndex)) {
					continue;	// No levels: the box is all there is
				}
				const FHeatmapLevel& Level = Levels[LevelIndex];
				FVector Floor[4];
				FloorCorners(AreaTransform, Extent, Level.FloorZ, Floor);
				Rectangle(Floor, LevelColor(LevelIndex), 2.5f);
				Label(Floor[0], LevelColor(LevelIndex), FString::Printf(TEXT("%s  (%.2f m)%s"), *Level.Name, Level.FloorZ / 100.0,
					Level.bVisible ? TEXT("") : TEXT("  hidden")));

				if (Index + 1 < Bands.Num()) {
					FVector Split[4];
					FloorCorners(AreaTransform, Extent, Bands[Index].Top, Split);
					Rectangle(Split, SplitColor, 1.5f);
					Label(Split[0], SplitColor, FString::Printf(TEXT("Split %s / %s  (%.2f m): escalators change level here"),
						*LevelName(Bands[Index]), *LevelName(Bands[Index + 1]), Bands[Index].Top / 100.0));
				}
			}
		}
	}

	/** Show areas, and where each heatmap is */
	void DrawHeatmapAreaSection(UHeatmapLayoutSubsystem& HeatmapLayout, TConstArrayView<ADensityHeatmap*> Heatmaps) {
		bool bShowAreas = HeatmapLayout.IsShowingAreas();
		if (ImGui::Checkbox("Show areas", &bShowAreas)) {
			HeatmapLayout.SetShowAreas(bShowAreas);
		}
		ImGui::SetItemTooltip("Shows each level as a see-through plane in its own colour across the whole heatmap, just above its floor,\n"
			"labelled with its name and height (hidden levels have none), and each heatmap's measured box (orange outline).\n"
			"White planes are the splits halfway between levels: on an escalator, agents below one count on the lower level,\n"
			"above it on the upper level.");
		for (int32 Index = 0; Index < Heatmaps.Num(); ++Index) {
			const FBox Bounds = Heatmaps[Index]->Area->Bounds.GetBox();
			const FVector Centre = Bounds.GetCenter() / 100.0;
			const FVector Size = Bounds.GetSize() / 100.0;
			ImGui::TextDisabled("Heatmap %d: centre (%.1f, %.1f) m, %.0f x %.0f m, %.1f to %.1f m high", Index + 1, Centre.X, Centre.Y,
				Size.X, Size.Y, Bounds.Min.Z / 100.0, Bounds.Max.Z / 100.0);
		}
	}

	/**
	 * The levels: shown, name, floor height, worst LOS now, remove; Add level, Detect levels. Edits Settings.Levels;
	 * Detect levels applies at once (Settings is then the subsystem's). Message: the last warning shown under it.
	 * True when Settings changed and should be given back.
	 */
	bool DrawLevelsSection(UHeatmapLayoutSubsystem& HeatmapLayout, const ADensityHeatmap* Heatmap, FDensityHeatmapSettings& Settings,
		FString& Message) {
		bool bChanged = false;
		ImGuiTheme::SeparatorHeading("Levels");
		ImGui::TextDisabled(HeatmapLayout.AreLevelsAuto() ? "Found in the navmesh, again after every change" : "Set by hand");
		ImGui::SameLine();
		ImGui::TextDisabled("(?)");
		ImGui::SetItemTooltip(
			"Each level (a concourse, a platform above it) is measured and drawn on its own, so stacked floors aren't added up.\n"
			"A level counts the people from halfway down to the level below up to halfway to the level above:\n"
			"an escalator between two levels is split at its middle.\n"
			"Changing a height or adding a level by hand stops them being found again; Detect levels starts it again.");

		const TArray<FHeatmapLevelPeak> Peaks = Heatmap ? Heatmap->GetLevelPeaks() : TArray<FHeatmapLevelPeak>();
		auto FindPeak = [&Peaks](int32 LevelIndex) {
			return Peaks.FindByPredicate([LevelIndex](const FHeatmapLevelPeak& Peak) { return Peak.LevelIndex == LevelIndex; });
		};

		int32 LevelToRemove = INDEX_NONE;
		if (Settings.Levels.IsEmpty()) {
			ImGui::TextDisabled("One level over the whole station.");
			if (const FHeatmapLevelPeak* Peak = FindPeak(INDEX_NONE)) {
				ImGui::Text("Worst now: %c (%.2f people/m\xC2\xB2, %s)", Peak->WorstLos, Peak->WorstDensity,
					TCHAR_TO_UTF8(GetFruinAreaTypeName(Peak->WorstAreaType)));
			}
		} else if (ImGui::BeginTable("##Levels", 5, TableFlags)) {
			ImGui::TableSetupColumn("Show", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.6f);
			ImGui::TableSetupColumn("Floor", ImGuiTableColumnFlags_WidthStretch, 1.f);
			ImGui::TableSetupColumn("Worst now", ImGuiTableColumnFlags_WidthStretch, 1.4f);
			ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableHeadersRow();
			for (int32 Index = 0; Index < Settings.Levels.Num(); ++Index) {
				FHeatmapLevel& Level = Settings.Levels[Index];
				ImGui::PushID(Index);
				ImGui::TableNextRow();

				ImGui::TableNextColumn();
				bChanged |= ImGui::Checkbox("##Show", &Level.bVisible);
				ImGui::SetItemTooltip("Show its colours (hide an upper level to see the one under it from above)");

				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-FLT_MIN);
				char NameBuffer[64];
				FCStringAnsi::Strncpy(NameBuffer, TCHAR_TO_UTF8(*Level.Name), UE_ARRAY_COUNT(NameBuffer));
				if (ImGui::InputText("##Name", NameBuffer, UE_ARRAY_COUNT(NameBuffer))) {
					Level.Name = UTF8_TO_TCHAR(NameBuffer);
					bChanged = true;
				}

				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-FLT_MIN);
				float FloorMetres = Level.FloorZ / 100.f;
				if (ImGui::DragFloat("##Floor", &FloorMetres, 0.05f, -500.f, 500.f, "%.2f m", ImGuiSliderFlags_AlwaysClamp)) {
					Level.FloorZ = FloorMetres * 100.f;
					bChanged = true;
				}
				ImGui::SetItemTooltip("Height of its floor (world Z)");

				ImGui::TableNextColumn();
				if (const FHeatmapLevelPeak* Peak = FindPeak(Index); Peak && Peak->WorstDensity > 0.f) {
					ImGui::TextColored(LosColor(FruinLOS::GetLevelIndex(Peak->WorstLos)), "%c", Peak->WorstLos);
					ImGui::SameLine();
					ImGui::TextDisabled("%.2f/m\xC2\xB2 %s", Peak->WorstDensity, TCHAR_TO_UTF8(GetFruinAreaTypeName(Peak->WorstAreaType)));
				} else {
					ImGui::TextDisabled("-");
				}

				ImGui::TableNextColumn();
				if (ImGui::SmallButton(ICON_FA_XMARK)) {
					LevelToRemove = Index;
				}
				ImGui::SetItemTooltip("Remove this level");
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		if (LevelToRemove != INDEX_NONE) {
			Settings.Levels.RemoveAt(LevelToRemove);
			bChanged = true;
		}

		ImGui::BeginDisabled(Settings.Levels.Num() >= FDensityHeatmapSettings::MaxLevels);
		if (ImGui::Button(ICON_FA_PLUS "  Add level")) {
			float Highest = -TNumericLimits<float>::Max();
			for (const FHeatmapLevel& Level : Settings.Levels) {
				Highest = FMath::Max(Highest, Level.FloorZ);
			}
			FHeatmapLevel& Level = Settings.Levels.AddDefaulted_GetRef();
			Level.FloorZ = Settings.Levels.Num() == 1 ? 0.f : Highest + NewLevelSpacing;
			Level.Name = FString::Printf(TEXT("Level %d"), Settings.Levels.Num());
			bChanged = true;
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button(ICON_FA_MAGNIFYING_GLASS "  Detect levels")) {
			if (HeatmapLayout.DetectLevels()) {
				if (ULayoutUndoRedoSystem* Undo = UWorld::GetSubsystem<ULayoutUndoRedoSystem>(HeatmapLayout.GetWorld())) {
					Undo->MarkChanged();	// Saved with the layout, not undoable
				}
				Message.Reset();
			} else {
				Message = TEXT("No floor big enough for a level in the navmesh yet (it may still be building)");
			}
			Settings = HeatmapLayout.GetSettings();	// What was edited this frame is replaced by what's found
			bChanged = false;
		}
		ImGui::SetItemTooltip("Find the levels in the navmesh: flat walkable floors of at least %.0f m\xC2\xB2, at least %.1f m apart.\n"
			"Found again whenever the navmesh is rebuilt, until a level is changed by hand.",
			HeatmapLevels::FDetectParams().MinAreaM2, HeatmapLevels::FDetectParams().MinSeparation / 100.0);
		if (!Message.IsEmpty()) {
			ImGui::TextColored(ImGuiTheme::WarningColor, "%s", TCHAR_TO_UTF8(*Message));
		}
		return bChanged;
	}

	/** The Fruin tables: the density each LOS starts at per kind of area, Reset to Fruin, and the kinds' legend */
	bool DrawFruinSection(FDensityHeatmapSettings& Settings) {
		bool bChanged = false;
		ImGuiTheme::SeparatorHeading("Levels of service (people/m\xC2\xB2)");
		ImGui::TextDisabled("The density each level of service starts at, per kind of area");
		if (ImGui::BeginTable("##Fruin", 1 + FruinAreaTypeCount, TableFlags)) {
			ImGui::TableSetupColumn("LOS", ImGuiTableColumnFlags_WidthFixed);
			for (int32 Type = 0; Type < FruinAreaTypeCount; ++Type) {
				ImGui::TableSetupColumn(TCHAR_TO_UTF8(GetFruinAreaTypeName(EFruinAreaType(Type))));
			}
			ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
			ImGui::TableNextColumn();
			ImGui::TableHeader("LOS");
			for (int32 Type = 0; Type < FruinAreaTypeCount; ++Type) {
				ImGui::TableNextColumn();
				ImGui::PushStyleColor(ImGuiCol_Text, AreaTypeColor(EFruinAreaType(Type)));
				ImGui::TableHeader(TCHAR_TO_UTF8(GetFruinAreaTypeName(EFruinAreaType(Type))));
				ImGui::PopStyleColor();
				ImGui::SetItemTooltip("%s", AreaTypeTooltip(EFruinAreaType(Type)));
			}

			for (int32 Los = 0; Los <= FFruinScale::NumThresholds; ++Los) {
				ImGui::PushID(Los);
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextColored(LosColor(Los), "%s", LosLetters[Los]);
				for (int32 Type = 0; Type < FruinAreaTypeCount; ++Type) {
					ImGui::TableNextColumn();
					if (Los == 0) {
						ImGui::TextDisabled("0");	// A starts at no one
						continue;
					}
					ImGui::PushID(Type);
					ImGui::SetNextItemWidth(-FLT_MIN);
					float* Threshold = Settings.Scales.Get(EFruinAreaType(Type)).GetThreshold(Los - 1);
					bChanged |= ImGui::DragFloat("##Start", Threshold, 0.01f, FFruinScale::MinStep, 20.f, "%.2f+", ImGuiSliderFlags_AlwaysClamp);
					ImGui::PopID();
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		if (ImGui::Button(ICON_FA_ROTATE_LEFT "  Reset to Fruin")) {
			Settings.Scales = FFruinScales();
			bChanged = true;
		}
		ImGui::SetItemTooltip("Fruin's standard tables (Pedestrian Planning and Design, 1971), in people per m\xC2\xB2.\n"
			"Each level of service must start above the one before; the congestion markers use the same tables.");

		ImGuiTheme::SeparatorHeading("Kinds of area");
		for (int32 Type = 0; Type < FruinAreaTypeCount; ++Type) {
			if (Type > 0) {
				ImGui::SameLine();
			}
			ImGui::TextColored(AreaTypeColor(EFruinAreaType(Type)), ICON_FA_SQUARE " %s", TCHAR_TO_UTF8(GetFruinAreaTypeName(EFruinAreaType(Type))));
			ImGui::SetItemTooltip("%s", AreaTypeTooltip(EFruinAreaType(Type)));
		}
		ImGui::TextWrapped("Escalators are stairways. Mark platforms and queues with a Density Area (Create menu), "
			"drawn in its kind's colour; where they overlap, the one placed last counts.");
		return bChanged;
	}

	/** How it's drawn: colours, gradient maximum, mode (Reset for cumulative), smoothing, cell size */
	bool DrawDisplaySection(FDensityHeatmapSettings& Settings, TConstArrayView<ADensityHeatmap*> Heatmaps) {
		bool bChanged = false;
		ImGuiTheme::SeparatorHeading("Display");
		int32 ColorScale = Settings.ColorScale == EHeatmapColorScale::FruinLOS ? 0 : 1;
		static const char* const ColorScaleNames[] = { "Level of service", "Gradient" };
		if (ImGui::Combo("Colours", &ColorScale, ColorScaleNames, UE_ARRAY_COUNT(ColorScaleNames))) {
			Settings.ColorScale = ColorScale == 0 ? EHeatmapColorScale::FruinLOS : EHeatmapColorScale::Gradient;
			bChanged = true;
		}
		ImGui::SetItemTooltip("Level of service: A-F colours, each spot by its kind of area's table.\n"
			"Gradient: blue to red, up to the density below.");
		if (Settings.ColorScale == EHeatmapColorScale::Gradient) {
			bChanged |= ImGui::DragFloat("Full red at", &Settings.MaxDensity, 0.05f, FDensityHeatmapSettings::MinMaxDensity,
				FDensityHeatmapSettings::MaxMaxDensity, "%.2f people/m\xC2\xB2", ImGuiSliderFlags_AlwaysClamp);
		}

		int32 Mode = Settings.Mode == EHeatmapMode::Live ? 0 : 1;
		static const char* const ModeNames[] = { "Live", "Cumulative" };
		if (ImGui::Combo("Mode", &Mode, ModeNames, UE_ARRAY_COUNT(ModeNames))) {
			Settings.Mode = Mode == 0 ? EHeatmapMode::Live : EHeatmapMode::Cumulative;
			bChanged = true;
		}
		ImGui::SetItemTooltip("Live: the density now. Cumulative: the average since the start (or the last reset).");
		if (Settings.Mode == EHeatmapMode::Cumulative) {
			ImGui::SameLine();
			if (ImGui::SmallButton("Reset")) {
				for (ADensityHeatmap* Heatmap : Heatmaps) {
					Heatmap->ResetCumulative();
					Heatmap->RefreshDisplay();
				}
			}
		} else {
			bChanged |= ImGui::DragFloat("Smoothing", &Settings.SmoothingTime, 0.05f, 0.f, FDensityHeatmapSettings::MaxSmoothingTime,
				"%.2f s", ImGuiSliderFlags_AlwaysClamp);
			ImGui::SetItemTooltip("How long the live map takes to catch up with a change. 0: none.");
		}

		float CellMetres = Settings.CellSize / 100.f;
		if (ImGui::DragFloat("Cell size", &CellMetres, 0.05f, FDensityHeatmapSettings::MinCellSize / 100.f,
			FDensityHeatmapSettings::MaxCellSize / 100.f, "%.2f m", ImGuiSliderFlags_AlwaysClamp)) {
			Settings.CellSize = CellMetres * 100.f;
			bChanged = true;
		}
		ImGui::SetItemTooltip("Width of one heatmap square. Smaller shows more detail but is noisier. Changing it starts the map again.");
		return bChanged;
	}
}

void UImGuiSystem::DrawHeatmapWindow() {
	UHeatmapLayoutSubsystem* HeatmapLayout = GetWorld()->GetSubsystem<UHeatmapLayoutSubsystem>();
	if (!HeatmapLayout) {
		return;
	}
	const TArray<ADensityHeatmap*> Heatmaps = HeatmapLayout->GetHeatmaps();

	// The outlines go with the planes, even with the panel closed
	if (HeatmapLayout->IsShowingAreas()) {
		DrawHeatmapAreas(Heatmaps, [this](const FVector& World, FVector2D& Screen) { return ProjectToImGui(World, Screen); });
	}
	if (!bShowHeatmapWindow) {
		return;
	}
	ImGui::SetNextWindowSize(ImVec2(460.f, 0.f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin(HeatmapWindowName, &bShowHeatmapWindow)) {
		ImGui::End();
		return;
	}

	const ADensityHeatmap* Heatmap = Heatmaps.IsEmpty() ? nullptr : Heatmaps[0];
	if (!Heatmap) {
		ImGui::TextDisabled("No heatmap yet: it appears once objects are placed.");
	}
	DrawHeatmapAreaSection(*HeatmapLayout, Heatmaps);

	// Edited on a copy and given back in one go (made valid there)
	FDensityHeatmapSettings Settings = HeatmapLayout->GetSettings();
	bool bChanged = DrawLevelsSection(*HeatmapLayout, Heatmap, Settings, HeatmapMessage);
	bChanged |= DrawFruinSection(Settings);
	bChanged |= DrawDisplaySection(Settings, Heatmaps);
	if (bChanged) {
		HeatmapLayout->SetSettings(Settings);
		if (ULayoutUndoRedoSystem* Undo = GetUndoRedoSystem()) {
			Undo->MarkChanged();	// Saved with the layout, not undoable
		}
	}
	ImGui::End();
}

void UImGuiSystem::DrawSelectedDensityAreaSettings(ADensityArea& DensityArea) {
	ImGuiTheme::SeparatorHeading("Density area");
	EFruinAreaType Type = DensityArea.AreaType;
	if (AreaTypeCombo("Kind of area", Type)) {
		DensityArea.SetAreaType(Type);
	}
	ImGui::SetItemTooltip("The heatmap judges the density under it by this kind's Fruin table (View > Heatmap).\n"
		"Size it with scale mode (R): X, Y, Z in metres. Its height decides which levels it marks: keep it on its own floor.");
	ImGui::Separator();
}
