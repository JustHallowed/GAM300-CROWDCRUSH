// The analysis report window of UImGuiSystem (File > Analysis Report..., the Simulation bar's Report button): the
// pedestrian flow analysis report built from the replay recording (UCrowdReportSubsystem), laid out like the mockup's
// sections, with the user's written sections, the charts (ImPlot), the problem areas' pictures and the HTML export.
// One function per section (or a few related ones) in the anonymous namespace; colours, words, times and titles come
// from CrowdReportStyle, so the window and the HTML agree. Kept out of ImGuiSystem.cpp, which is long enough.

#include "ImGuiSystem.h"

#include "CrowdReplaySubsystem.h"
#include "CrowdReportPictures.h"
#include "CrowdReportStyle.h"
#include "CrowdReportSubsystem.h"
#include "CrowdSimulationSubsystem.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "ImGuiTheme.h"
#include "Misc/ScopeExit.h"
#include "ReplaySnapshotSubsystem.h"
#include "ThirdParty/IconsFontAwesome6.h"

#include <imgui.h>
#include <implot.h>

namespace {
	/** Shown name###ID: also the key ImGui.ini saves its place under */
	const char* const ReportWindowName = "Pedestrian Flow Analysis Report###AnalysisReport";

	/** Size the gallery's pictures are drawn at (the replay pictures are 320 x 180) */
	const ImVec2 GalleryPictureSize(224.f, 126.f);

	/** A section the toolbar's Go to asked for (1..19), scrolled to when its heading is drawn; 0: none */
	int32 ScrollToSection = 0;

	/**
	 * Pauses a running simulation, as the report is built from the recording as it is (a growing one never settles).
	 * True if it was running.
	 */
	bool PauseForReport(UWorld& World) {
		UCrowdSimulationSubsystem* Simulation = World.GetSubsystem<UCrowdSimulationSubsystem>();
		if (!Simulation || Simulation->IsPaused()) {
			return false;
		}
		Simulation->SetPaused(true);
		return true;
	}

	const TCHAR* const PausedMessage = TEXT("Paused the simulation: the report is of the recording so far. Press Play to carry on (the report then needs a Rebuild).");

	// A replay time as the report shows it: the replay's clock, to the second, as in the HTML
	using CrowdReportStyle::FormatTime;

	/** A level of service's colour (CrowdReportStyle::GetLOSColor: the heatmap's Fruin colours) */
	ImVec4 GetLOSColor(TCHAR Level) {
		const FColor Color = CrowdReportStyle::GetLOSColor(Level);
		return ImVec4(Color.R / 255.f, Color.G / 255.f, Color.B / 255.f, 1.f);
	}

	/** "02  Key performance indicators" as a section heading (CrowdReportStyle::GetSectionTitle) */
	void SectionHeading(int32 Number) {
		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();
		char Label[128];
		FCStringAnsi::Snprintf(Label, UE_ARRAY_COUNT(Label), "%02d  %s", Number, TCHAR_TO_UTF8(CrowdReportStyle::GetSectionTitle(Number)));
		if (ScrollToSection == Number) {
			ImGui::SetScrollHereY(0.f);
			ScrollToSection = 0;
		}
		ImGuiTheme::Heading(Label);
	}

	/** A note in place of a section that needs areas, when the layout has none */
	void NoAreas() {
		ImGui::TextDisabled(ICON_FA_CIRCLE_INFO "  %s", TCHAR_TO_UTF8(CrowdReportStyle::GetNoAreasNote()));
	}

	/** Text in the bold font at Size */
	void BigText(const char* Text, float Size, const ImVec4* Color = nullptr) {
		ImGui::PushFont(ImGuiTheme::GetHeadingFont(*ImGui::GetIO().Fonts), Size);
		if (Color) {
			ImGui::TextColored(*Color, "%s", Text);
		} else {
			ImGui::TextUnformatted(Text);
		}
		ImGui::PopFont();
	}

	/** A wrapped note in the muted text colour */
	void MutedNote(const char* Text) {
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
		ImGui::TextWrapped("%s", Text);
		ImGui::PopStyleColor();
	}

	/** A tooltip on the last item, also while it's disabled */
	void ItemTooltip(const char* Text) {
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
			ImGui::SetTooltip("%s", Text);
		}
	}

	/**
	 * A row of KPI tiles: BeginKpiRow, a KpiTile per column, EndKpiRow (only if BeginKpiRow returned true). A table, not
	 * fixed-size child windows: the row grows to its tallest tile, so a wrapped detail line is never clipped, and every
	 * tile gets the same width.
	 */
	bool BeginKpiRow(const char* Id, int32 Count) {
		ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(ImGui::GetFontSize() * 0.7f, ImGui::GetFontSize() * 0.45f));
		const bool bOpen = ImGui::BeginTable(Id, Count, ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame);
		if (!bOpen) {
			ImGui::PopStyleVar();
		}
		return bOpen;
	}

	void EndKpiRow() {
		ImGui::EndTable();
		ImGui::PopStyleVar();
	}

	/** One tile of a KPI row: a label, a big value and a (wrapped) line under it */
	void KpiTile(const char* Label, const FString& Value, const FString& Detail, const ImVec4* ValueColor = nullptr) {
		ImGui::TableNextColumn();
		ImGui::TextDisabled("%s", Label);
		BigText(TCHAR_TO_UTF8(*Value), ImGui::GetFontSize() * 1.7f, ValueColor);
		if (!Detail.IsEmpty()) {
			ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
			ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*Detail));
			ImGui::PopStyleColor();
		}
	}

	int ResizeTextBuffer(ImGuiInputTextCallbackData* Data) {
		if (Data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
			TArray<ANSICHAR>* Buffer = static_cast<TArray<ANSICHAR>*>(Data->UserData);
			Buffer->SetNumZeroed(FMath::Max(Data->BufSize, Data->BufTextLen + 1));
			Data->Buf = Buffer->GetData();
		}
		return 0;
	}

	/**
	 * A written section: a multiline box over Text (any length), with Hint shown above it while empty. True when the
	 * text changed this frame.
	 */
	bool EditText(const char* Id, FString& Text, const char* Hint, float Lines = 5.f) {
		if (Text.IsEmpty()) {
			ImGui::TextDisabled("%s", Hint);
		}
		const FTCHARToUTF8 Utf8(*Text);
		TArray<ANSICHAR> Buffer;
		Buffer.SetNumZeroed(Utf8.Length() + 1);
		FMemory::Memcpy(Buffer.GetData(), Utf8.Get(), Utf8.Length());
		// A dark, bordered box: the theme's bright field colour reads as a solid block at this size
		const ImVec4 Dark = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg);
		ImGui::PushStyleColor(ImGuiCol_FrameBg, Dark);
		ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(Dark.x * 1.12f, Dark.y * 1.12f, Dark.z * 1.12f, 1.f));
		ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(Dark.x * 1.2f, Dark.y * 1.2f, Dark.z * 1.2f, 1.f));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
		const bool bChanged = ImGui::InputTextMultiline(Id, Buffer.GetData(), size_t(Buffer.Num()),
			ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * Lines), ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_WordWrap,
			&ResizeTextBuffer, &Buffer);
		ImGui::PopStyleVar();
		ImGui::PopStyleColor(3);
		if (bChanged) {
			Text = UTF8_TO_TCHAR(Buffer.GetData());
		}
		return bChanged;
	}

	/** Strings kept as UTF-8 for as long as ImPlot needs their pointers (axis tick labels) */
	struct FUtf8Labels {
		TArray<TArray<ANSICHAR>> Storage;
		TArray<const char*> Pointers;

		void Add(const FString& Label) {
			const FTCHARToUTF8 Utf8(*Label);
			TArray<ANSICHAR>& Stored = Storage.AddDefaulted_GetRef();
			Stored.SetNumZeroed(Utf8.Length() + 1);
			FMemory::Memcpy(Stored.GetData(), Utf8.Get(), Utf8.Length());
		}

		/** Call once every label is added (adding moves the storage) */
		const char* const* Get() {
			Pointers.Reset();
			for (const TArray<ANSICHAR>& Stored : Storage) {
				Pointers.Add(Stored.GetData());
			}
			return Pointers.GetData();
		}
	};

	/** A small square in Color, on the text's line */
	void Swatch(const ImVec4& Color) {
		const float Size = ImGui::GetTextLineHeight();
		const ImVec2 Min = ImGui::GetCursorScreenPos();
		ImGui::Dummy(ImVec2(Size, Size));
		ImGui::GetWindowDrawList()->AddRectFilled(Min, ImVec2(Min.x + Size, Min.y + Size), ImGui::GetColorU32(Color), 3.f);
	}

	/** A level's swatch and letter, on one line */
	void LevelBadge(TCHAR Level) {
		Swatch(GetLOSColor(Level));
		ImGui::SameLine();
		ImGui::Text("%c", char(Level));
	}

	/** An ImPlot axis formatter: seconds as the report's times (CrowdReportStyle::FormatTime) */
	int FormatTimeTick(double Value, char* Buffer, int Size, void*) {
		// Ticks sit on round values give or take a rounding error: a hair under a minute mustn't read as 0:59
		const FString Text = CrowdReportStyle::FormatTime(FMath::Abs(Value) + 1e-6);
		return FCStringAnsi::Snprintf(Buffer, Size, "%s%s", Value <= -0.5 ? "-" : "", TCHAR_TO_UTF8(*Text));
	}

	// --- Sections

	/** What every section draws from */
	struct FReportView {
		UCrowdReportSubsystem& Reports;
		const FCrowdReport& Report;
		FCrowdReportUserText& Text;
		/** Shows a problem area like clicking its congestion band (UImGuiSystem::JumpToMarker); only if bCanJump */
		TFunctionRef<void(const FCrowdReportProblemArea&)> ShowProblem;
		/** The report's moments are in the recording (UCrowdReportSubsystem::IsFromCurrentRecording): pictures and jumps work */
		bool bCanJump = false;

		/** A written section's box; the subsystem saves it a moment after it changes */
		void Edit(const char* Id, FString& Value, const char* Hint, float Lines = 5.f) const {
			if (EditText(Id, Value, Hint, Lines)) {
				Reports.MarkUserTextChanged();
			}
		}
	};

	const char* const JumpTooltip = "Click to see it on the timeline, a moment before it starts, looking at where it happened.\n"
		"The report folds to its title bar so the view is clear: its arrow (or a double-click on it) opens it again.";
	const char* const NoJumpTooltip = "This report is of an earlier recording: Rebuild to see it on the timeline";

	/** A problem area's picture (a button showing it), or a placeholder while it's being made. Unique IDs need a PushID per place it's drawn. */
	void ProblemPicture(const FReportView& View, int32 Index, const ImVec2& Size) {
		ImGui::PushID(Index);
		UTexture2D* Picture = View.Reports.GetProblemThumbnail(Index);
		ImGui::BeginDisabled(!View.bCanJump);
		bool bClicked = false;
		if (Picture) {
			bClicked = ImGui::ImageButton("##Picture", Picture, Size);
		} else {
			const char* Placeholder = (Index >= UCrowdReportSubsystem::MaxThumbnails || !View.bCanJump) ? "No picture##Picture" : "Making the picture...##Picture";
			const ImVec2 Padding = ImGui::GetStyle().FramePadding;
			bClicked = ImGui::Button(Placeholder, ImVec2(Size.x + Padding.x * 2.f, Size.y + Padding.y * 2.f));
		}
		ImGui::EndDisabled();
		ItemTooltip(View.bCanJump ? JumpTooltip : NoJumpTooltip);
		if (bClicked && View.bCanJump) {
			View.ShowProblem(View.Report.ProblemAreas[Index]);
		}
		ImGui::PopID();
	}

	/** Rebuild (with its progress), Export HTML, whether the report is up to date, and the last export's result */
	void DrawToolbar(UCrowdReportSubsystem& Reports, UWorld& World, FString& Message, bool& bFailed) {
		// A build waits for the recording to hold still: Rebuild pauses, so it never just sits waiting
		auto Build = [&Reports, &World, &Message, &bFailed]() {
			Message.Reset();
			bFailed = false;
			if (PauseForReport(World)) {
				Message = PausedMessage;
			}
			Reports.BuildReport();
		};
		const bool bStale = Reports.HasReport() && !Reports.IsBuilding() && !Reports.IsWaitingToBuild() && Reports.IsStale();
		ImGui::BeginDisabled(!Reports.CanBuild());
		// Stands out while the report is out of date
		if (bStale) {
			ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
		}
		const bool bRebuild = ImGui::Button(ICON_FA_ARROWS_ROTATE "  Rebuild");
		if (bStale) {
			ImGui::PopStyleColor();
		}
		if (bRebuild) {
			Build();
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Builds the report again from the recording as it is now (pausing the simulation)");

		// Jump to a section of the long report body
		ImGui::SameLine();
		ImGui::BeginDisabled(!Reports.HasReport() || !Reports.GetReport().bValid);
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11.f);
		if (ImGui::BeginCombo("##GoTo", ICON_FA_LIST "  Go to section", ImGuiComboFlags_HeightLarge)) {
			for (int32 Number = 1; Number <= 19; ++Number) {
				char Label[128];
				FCStringAnsi::Snprintf(Label, UE_ARRAY_COUNT(Label), "%02d  %s", Number, TCHAR_TO_UTF8(CrowdReportStyle::GetSectionTitle(Number)));
				if (ImGui::Selectable(Label)) {
					ScrollToSection = Number;
				}
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		const bool bCurrent = Reports.IsFromCurrentRecording();
		ImGui::BeginDisabled(!Reports.HasReport() || !Reports.GetReport().bValid || !bCurrent || Reports.IsBuilding());
		if (ImGui::Button(ICON_FA_FILE_EXPORT "  Export HTML")) {
			bFailed = Reports.ExportHtml(Message).IsEmpty();
		}
		ImGui::EndDisabled();
		if (Reports.HasReport() && !bCurrent) {
			ItemTooltip("This report is of an earlier recording: Rebuild it to export");
		} else {
			ImGui::SetItemTooltip("Writes the report as a web page and opens it in the browser, where printing it saves a PDF.\nFolder: %s",
				TCHAR_TO_UTF8(*UCrowdReportSubsystem::GetReportDirectory()));
		}

		// SameLine only before something that follows on the toolbar: a dangling one would put the report body beside it
		const UCrowdSimulationSubsystem* Simulation = World.GetSubsystem<UCrowdSimulationSubsystem>();
		const bool bRunning = Simulation && !Simulation->IsPaused();
		if (Reports.IsBuilding()) {
			ImGui::SameLine();
			const float Progress = Reports.GetProgress();
			const FString Overlay = FString::Printf(TEXT("Building the report... %d%%"), FMath::RoundToInt(Progress * 100.f));
			ImGui::ProgressBar(Progress, ImVec2(ImGui::GetFontSize() * 16.f, 0.f), TCHAR_TO_UTF8(*Overlay));
		} else if (Reports.IsWaitingToBuild()) {
			ImGui::SameLine();
			ImGui::AlignTextToFramePadding();
			if (bRunning) {
				// The simulation was set running again with the window open: one click instead of a trip to the Play button
				if (ImGui::Button(ICON_FA_PAUSE "  Pause and build")) {
					Build();
				}
				ImGui::SetItemTooltip("The report is built from the recording as it is; while the simulation runs the recording keeps growing.");
			} else {
				ImGui::TextDisabled("Building the report...");
			}
		} else if (Reports.HasReport() && !bCurrent) {
			ImGui::SameLine();
			ImGui::AlignTextToFramePadding();
			ImGui::TextColored(ImGuiTheme::WarningColor, ICON_FA_TRIANGLE_EXCLAMATION "  This report is of an earlier recording: Rebuild");
			ImGui::SetItemTooltip("The simulation was restarted, a replay loaded or the recording cut since it was built.\n"
				"Its moments aren't in the recording any more: no new pictures, jumps or export until it's rebuilt.");
		} else if (bStale) {
			ImGui::SameLine();
			ImGui::AlignTextToFramePadding();
			ImGui::TextColored(ImGuiTheme::WarningColor, ICON_FA_TRIANGLE_EXCLAMATION "  The recording, heatmaps, throughput gates or congestion level changed since: Rebuild");
		}
		if (!Message.IsEmpty()) {
			ImGui::PushStyleColor(ImGuiCol_Text, bFailed ? ImGuiTheme::FailureColor : ImGuiTheme::SuccessColor);
			ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*Message));
			ImGui::PopStyleColor();
		}
		if (!Reports.GetUserTextWarning().IsEmpty()) {
			ImGui::PushStyleColor(ImGuiCol_Text, ImGuiTheme::WarningColor);
			ImGui::TextWrapped(ICON_FA_TRIANGLE_EXCLAMATION "  %s", TCHAR_TO_UTF8(*Reports.GetUserTextWarning()));
			ImGui::PopStyleColor();
		}
	}

	/** Title, station, date, version */
	void DrawHeader(const FReportView& View) {
		BigText("Pedestrian Flow Analysis Report", ImGui::GetFontSize() * 1.8f);
		ImGui::Text("%s", TCHAR_TO_UTF8(*View.Report.StationName));
		ImGui::TextDisabled("Simulation date %s   |   Report version %d", TCHAR_TO_UTF8(*View.Report.SimulationDate.ToString(TEXT("%d/%m/%Y %H:%M"))), FCrowdReport::Version);
	}

	/** A section that is only the user's text */
	void DrawWrittenSection(const FReportView& View, int32 Number, const char* Id, FString& Value, const char* Hint) {
		SectionHeading(Number);
		View.Edit(Id, Value, Hint);
	}

	/** §2: peak pedestrians, peak density, overall grade, simulated time */
	void DrawKpis(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		SectionHeading(2);
		if (BeginKpiRow("##Kpis", 4)) {
			KpiTile("Peak pedestrians", FString::FromInt(Report.PeakAgents), FString::Printf(TEXT("at %s"), *FormatTime(Report.PeakAgentsTime)));
			const ImVec4 DensityColor = GetLOSColor(Report.WorstCellLevel);
			KpiTile("Density at worst spot", FString::Printf(TEXT("%.2f p/m²"), Report.WorstCellDensity), FString::Printf(TEXT("LOS %c (%s) at %s"), Report.WorstCellLevel,
				*CrowdReportStyle::GetAreaTypeWord(Report.WorstCellAreaType), *FormatTime(Report.WorstCellTime)), &DensityColor);
			const ImVec4 GradeColor = GetLOSColor(Report.OverallGrade);
			KpiTile("Overall grade", FString::Printf(TEXT("LOS %c"), Report.OverallGrade),
				FString::Printf(TEXT("%s, held at least %.0f s"), CrowdReportStyle::GetLOSRating(Report.OverallGrade), Report.Params.MinCongestionSeconds), &GradeColor);
			KpiTile("Simulated time", FormatTime(Report.GetElapsed()), FString::Printf(TEXT("%d problem area(s)"), Report.ProblemAreas.Num()));
			EndKpiRow();
		}
	}

	/** §3: the overall grade, how long each level was reached, and the user's assessment */
	void DrawGrade(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		const ImVec4 GradeColor = GetLOSColor(Report.OverallGrade);
		SectionHeading(3);
		const char Letter[2] = { char(Report.OverallGrade), 0 };
		ImGui::BeginGroup();
		BigText(Letter, ImGui::GetFontSize() * 5.f, &GradeColor);
		ImGui::TextColored(GradeColor, "%s", TCHAR_TO_UTF8(CrowdReportStyle::GetLOSRating(Report.OverallGrade)));
		ImGui::EndGroup();
		ImGui::SameLine(0.f, ImGui::GetFontSize() * 2.f);
		ImGui::BeginGroup();
		ImGui::TextDisabled("Time the worst spot was at or above each level (each spot by its kind of area's Fruin table):");
		// A table, not padded text: the font is proportional, so spaces don't line columns up
		if (ImGui::BeginTable("##GradeLevels", 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX)) {
			for (int32 Level = 0; Level < CrowdLOSLevelCount; ++Level) {
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				LevelBadge(GetCrowdLOSLetter(Level));
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(TCHAR_TO_UTF8(*FormatTime(Report.SecondsAtOrAbove[Level])));
			}
			ImGui::EndTable();
		}
		ImGui::EndGroup();
		View.Edit("##Assessment", View.Text.Assessment, "Explain the grade: what it means for this station.");
	}

	/** §4 and §5: density per area (the layout's Density Areas and escalators), as a table and a chart */
	void DrawAreas(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		SectionHeading(4);
		if (!Report.HasAreas()) {
			NoAreas();
		} else if (ImGui::BeginTable("##Areas", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
			ImGui::TableSetupColumn("Area");
			ImGui::TableSetupColumn("Kind of area");
			ImGui::TableSetupColumn("Peak (p/m²)");
			ImGui::TableSetupColumn("At");
			ImGui::TableSetupColumn("Mean (p/m²)");
			ImGui::TableSetupColumn("LOS");
			ImGui::TableHeadersRow();
			for (const FCrowdReportAreaResult& Area : Report.Areas) {
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::TextUnformatted(TCHAR_TO_UTF8(*Area.Name));
				ImGui::TableSetColumnIndex(1);
				ImGui::TextUnformatted(TCHAR_TO_UTF8(GetFruinAreaTypeName(Area.Kind)));
				ImGui::TableSetColumnIndex(2);
				ImGui::Text("%.2f", Area.PeakDensity);
				ImGui::TableSetColumnIndex(3);
				ImGui::TextUnformatted(TCHAR_TO_UTF8(*FormatTime(Area.PeakTime)));
				ImGui::TableSetColumnIndex(4);
				ImGui::Text("%.2f", Area.MeanDensity);
				ImGui::TableSetColumnIndex(5);
				ImGui::TextColored(GetLOSColor(Area.Level), "%c", char(Area.Level));
			}
			ImGui::EndTable();
		}

		SectionHeading(5);
		if (!Report.HasAreas()) {
			NoAreas();
			return;
		}
		TArray<float> Peaks;
		TArray<float> Means;
		TArray<double> Positions;
		FUtf8Labels Labels;
		for (int32 Index = 0; Index < Report.Areas.Num(); ++Index) {
			Peaks.Add(Report.Areas[Index].PeakDensity);
			Means.Add(Report.Areas[Index].MeanDensity);
			Positions.Add(Index);
			Labels.Add(Report.Areas[Index].Name);
		}
		// Horizontal bars with the names down the side (as in the HTML): area names are long, side by side under vertical bars they overlap
		const float FontSize = ImGui::GetFontSize();
		const float Height = FMath::Max(FontSize * 8.f, FontSize * (1.8f * Report.Areas.Num() + 4.f));
		if (ImPlot::BeginPlot("##AreaBars", ImVec2(-1.f, Height), ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect)) {
			ImPlot::SetupLegend(ImPlotLocation_North, ImPlotLegendFlags_Outside | ImPlotLegendFlags_Horizontal);
			ImPlot::SetupAxes("people/m²", nullptr, ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_Invert);
			ImPlot::SetupAxisTicks(ImAxis_Y1, Positions.GetData(), Positions.Num(), Labels.Get());
			ImPlot::SetupAxisLimits(ImAxis_Y1, -0.6, Report.Areas.Num() - 0.4, ImPlotCond_Always);
			ImPlot::PlotBars("Peak", Peaks.GetData(), Peaks.Num(), 0.35, -0.18, {ImPlotProp_Flags, ImPlotBarsFlags_Horizontal});
			ImPlot::PlotBars("Mean", Means.GetData(), Means.Num(), 0.35, 0.18, {ImPlotProp_Flags, ImPlotBarsFlags_Horizontal});
			ImPlot::EndPlot();
		}
	}

	/** §6: each region's highest density per cell over the whole run */
	void DrawBottlenecks(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		SectionHeading(6);
		ImGui::TextDisabled("Each cell in the colour of the highest density measured there during the run (top = +X). Empty: nobody passed.");
		for (int32 GridIndex = 0; GridIndex < Report.Grids.Num(); ++GridIndex) {
			const FCrowdReportDensityGrid& Grid = Report.Grids[GridIndex];
			UTexture2D* Picture = View.Reports.GetGridTexture(GridIndex);
			const FIntPoint Cells = CrowdReportPictures::GetGridPictureSize(Grid);
			if (!Picture || Cells.X <= 0 || Cells.Y <= 0) {
				continue;
			}
			ImGui::Text("%s  (%d x %d cells of %.1f m)", TCHAR_TO_UTF8(*Grid.HeatmapRegionName), Grid.GridX, Grid.GridY, Grid.CellSize / 100.f);
			// Fitted into a box, keeping the cells square, on a dark background (empty cells are see-through)
			const float MaxSide = FMath::Min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 26.f);
			const float Scale = MaxSide / FMath::Max(Cells.X, Cells.Y);
			const ImVec2 Size(Cells.X * Scale, Cells.Y * Scale);
			const ImVec2 Min = ImGui::GetCursorScreenPos();
			ImGui::GetWindowDrawList()->AddRectFilled(Min, ImVec2(Min.x + Size.x, Min.y + Size.y), IM_COL32(30, 32, 38, 255));
			ImGui::Image(Picture, Size);
		}
		for (int32 Level = 0; Level < CrowdLOSLevelCount; ++Level) {
			if (Level > 0) {
				ImGui::SameLine();
			}
			LevelBadge(GetCrowdLOSLetter(Level));
		}
	}

	/** §7: peak count, surge, peak density */
	void DrawPeakAndSurge(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		SectionHeading(7);
		if (BeginKpiRow("##PeakKpis", 3)) {
			KpiTile("Peak pedestrian count", FString::FromInt(Report.PeakAgents), FString::Printf(TEXT("inside the measured areas at %s"), *FormatTime(Report.PeakAgentsTime)));
			KpiTile("Peak surge", FString::Printf(TEXT("+%.0f%%"), Report.PeakSurgePercent),
				FString::Printf(TEXT("%s - %s (within %.0f s)"), *FormatTime(Report.SurgeStart), *FormatTime(Report.SurgeEnd), Report.Params.SurgeWindowSeconds));
			const ImVec4 DensityColor = GetLOSColor(Report.WorstCellLevel);
			KpiTile("Density at worst spot", FString::Printf(TEXT("%.2f p/m²"), Report.WorstCellDensity),
				FString::Printf(TEXT("LOS %c (%s) at %s, at (%.1f, %.1f) m"), Report.WorstCellLevel, *CrowdReportStyle::GetAreaTypeWord(Report.WorstCellAreaType),
					*FormatTime(Report.WorstCellTime), Report.WorstCellLocation.X / 100.0, Report.WorstCellLocation.Y / 100.0), &DensityColor);
			EndKpiRow();
		}
	}

	/** §8: start, end, elapsed */
	void DrawTime(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		SectionHeading(8);
		if (BeginKpiRow("##TimeKpis", 3)) {
			KpiTile("Start", FormatTime(Report.StartTime), TEXT("on the replay's clock"));
			KpiTile("End", FormatTime(Report.EndTime), TEXT("on the replay's clock"));
			KpiTile("Elapsed", FormatTime(Report.GetElapsed()), FString::Printf(TEXT("%d samples measured"), Report.SampleCount));
			EndKpiRow();
		}
	}

	/** §9: the station's peak and mean density per bucket and each area's peak (as the HTML), with the congestion threshold */
	void DrawDensityOverTime(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		SectionHeading(9);
		const int32 Count = Report.StationSeries.Num();
		if (Count == 0) {
			ImGui::TextDisabled("No samples.");
			return;
		}
		TArray<double> Times;
		TArray<double> Peaks;
		TArray<double> Means;
		Times.Reserve(Count);
		Peaks.Reserve(Count);
		Means.Reserve(Count);
		for (int32 Index = 0; Index < Count; ++Index) {
			Times.Add(Report.StationSeries.GetBucketTime(Index));
			Peaks.Add(Report.StationSeries.PeakDensity[Index]);
			Means.Add(Report.StationSeries.MeanDensity.IsValidIndex(Index) ? Report.StationSeries.MeanDensity[Index] : 0.0);
		}
		if (ImPlot::BeginPlot("##DensityOverTime", ImVec2(-1.f, ImGui::GetFontSize() * 16.f), ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect)) {
			ImPlot::SetupAxes("simulation time (m:ss)", "people/m²", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
			ImPlot::SetupAxisFormat(ImAxis_X1, &FormatTimeTick);
			ImPlot::SetupLegend(ImPlotLocation_NorthWest);
			ImPlot::PlotLine("Peak density", Times.GetData(), Peaks.GetData(), Count);
			ImPlot::PlotLine("Mean density", Times.GetData(), Means.GetData(), Count);
			for (const FCrowdReportAreaResult& Area : Report.Areas) {
				const FCrowdReportSeries& Series = Area.Series;
				TArray<double> AreaTimes;
				TArray<double> AreaPeaks;
				for (int32 Index = 0; Index < Series.Num(); ++Index) {
					AreaTimes.Add(Series.GetBucketTime(Index));
					AreaPeaks.Add(Series.PeakDensity[Index]);
				}
				ImPlot::PlotLine(TCHAR_TO_UTF8(*(Area.Name + TEXT(" peak"))), AreaTimes.GetData(), AreaPeaks.GetData(), AreaTimes.Num());
			}
			// Congestion starts at another density on stairs and in queues: the line is the chart's walkway reference
			const double Threshold = Report.GetChartReferenceTable().GetMinDensity(Report.Params.GetEffectiveCongestionLetter());
			ImPlotSpec ThresholdSpec;
			ThresholdSpec.LineColor = ImGuiTheme::FailureColor;
			ThresholdSpec.Flags = ImPlotInfLinesFlags_Horizontal;
			ImPlot::PlotInfLines("Congestion (walkway)", &Threshold, 1, ThresholdSpec);
			ImPlot::EndPlot();
		}
	}

	/** §10: the worst problem area (its picture and figures), or the worst moment; the user's observations */
	void DrawPeakPeriod(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		SectionHeading(10);
		if (Report.ProblemAreas.IsValidIndex(Report.PeakPeriodIndex)) {
			const FCrowdReportProblemArea& Peak = Report.ProblemAreas[Report.PeakPeriodIndex];
			// The same problem area is in the gallery: its own ID scope, or both buttons would share one ID
			ImGui::PushID("PeakPeriod");
			ProblemPicture(View, Report.PeakPeriodIndex, ImVec2(UReplaySnapshotSubsystem::Width, UReplaySnapshotSubsystem::Height));
			ImGui::PopID();
			ImGui::SameLine();
			ImGui::BeginGroup();
			ImGui::Text("%s - %s  (%.0f s)", TCHAR_TO_UTF8(*FormatTime(Peak.Start)), TCHAR_TO_UTF8(*FormatTime(Peak.End)), Peak.GetDuration());
			ImGui::TextColored(GetLOSColor(Peak.PeakLevel), "Peak %.2f p/m², LOS %c (%s) at %s", Peak.PeakDensity, char(Peak.PeakLevel),
				TCHAR_TO_UTF8(*CrowdReportStyle::GetAreaTypeWord(Peak.PeakAreaType)), TCHAR_TO_UTF8(*FormatTime(Peak.PeakTime)));
			ImGui::Text("In %s", TCHAR_TO_UTF8(*Peak.HeatmapRegionName));
			if (Peak.bSustained) {
				ImGui::TextColored(ImGuiTheme::FailureColor, "Sustained (at least %.0f s)", Report.Params.SustainedSeconds);
			} else {
				ImGui::TextColored(ImGuiTheme::WarningColor, "Temporary (under %.0f s)", Report.Params.SustainedSeconds);
			}
			ImGui::EndGroup();
		} else {
			ImGui::TextDisabled("No congestion: the worst moment was %s at %.2f p/m² (LOS %c, %s).", TCHAR_TO_UTF8(*FormatTime(Report.WorstCellTime)),
				Report.WorstCellDensity, char(Report.WorstCellLevel), TCHAR_TO_UTF8(*CrowdReportStyle::GetAreaTypeWord(Report.WorstCellAreaType)));
		}
		View.Edit("##PeakObservations", View.Text.PeakObservations, "What happened during the peak period?");
	}

	/** §11: each level's density range in the heatmap's walkway table, rating and meaning */
	void DrawLegend(const FReportView& View) {
		SectionHeading(11);
		if (!ImGui::BeginTable("##Legend", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
			return;
		}
		const FFruinScale& Walkway = View.Report.GetHeatmapScales().Walkway;
		ImGui::TableSetupColumn("LOS");
		ImGui::TableSetupColumn("Density (p/m²)");
		ImGui::TableSetupColumn("Rating");
		ImGui::TableSetupColumn("Meaning", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableHeadersRow();
		for (int32 Level = 0; Level < CrowdLOSLevelCount; ++Level) {
			const TCHAR LevelLetter = GetCrowdLOSLetter(Level);
			const float Min = Walkway.GetMinDensity(LevelLetter);
			const FString Range = Level + 1 < CrowdLOSLevelCount ? FString::Printf(TEXT("%.2f - %.2f"), Min, Walkway.GetMinDensity(GetCrowdLOSLetter(Level + 1)))
				: FString::Printf(TEXT("%.2f +"), Min);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			LevelBadge(LevelLetter);
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(TCHAR_TO_UTF8(*Range));
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(TCHAR_TO_UTF8(CrowdReportStyle::GetLOSRating(LevelLetter)));
			ImGui::TableNextColumn();
			ImGui::TextWrapped("%s", TCHAR_TO_UTF8(CrowdReportStyle::GetLOSDescription(LevelLetter)));
		}
		ImGui::EndTable();
	}

	/** §12: the lowest density of each level per kind of area, in the heatmap's tables (what the station and the areas are graded by) */
	void DrawThresholds(const FReportView& View) {
		SectionHeading(12);
		ImGui::TextDisabled("Lowest density (people/m²) of each level, per kind of area: the heatmap's tables (Heatmap panel), which grade the station spot by spot and each area by its kind.");
		if (!ImGui::BeginTable("##Thresholds", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
			return;
		}
		ImGui::TableSetupColumn("Kind of area");
		for (int32 Level = 1; Level < CrowdLOSLevelCount; ++Level) {
			char Header[8];
			FCStringAnsi::Snprintf(Header, UE_ARRAY_COUNT(Header), "%c", char(GetCrowdLOSLetter(Level)));
			ImGui::TableSetupColumn(Header);
		}
		ImGui::TableHeadersRow();
		for (int32 Kind = 0; Kind < FruinAreaTypeCount; ++Kind) {
			const FFruinScale& Table = View.Report.GetHeatmapScales().Get(EFruinAreaType(Kind));
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextUnformatted(TCHAR_TO_UTF8(GetFruinAreaTypeName(EFruinAreaType(Kind))));
			for (int32 Level = 1; Level < CrowdLOSLevelCount; ++Level) {
				ImGui::TableSetColumnIndex(Level);
				ImGui::Text("%.2f", Table.GetMinDensity(GetCrowdLOSLetter(Level)));
			}
		}
		ImGui::EndTable();
	}

	/** §13: how the numbers were measured (CrowdReportStyle::GetMethodologyText, as in the HTML), then the user's scenario */
	void DrawMethodology(const FReportView& View) {
		SectionHeading(13);
		ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*CrowdReportStyle::GetMethodologyText(View.Report)));
		View.Edit("##Methodology", View.Text.Methodology, "Describe the scenario: layout, spawners, demand, assumptions.");
	}

	/** §15: every problem area, worst first, each with a Show button */
	void DrawImprovementTable(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		SectionHeading(15);
		if (Report.ProblemAreas.IsEmpty()) {
			ImGui::TextDisabled("None: no spot reached LOS %c (or only briefly).", char(Report.Params.GetEffectiveCongestionLetter()));
			return;
		}
		if (!ImGui::BeginTable("##Problems", 7, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
			return;
		}
		ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableSetupColumn("Area");
		ImGui::TableSetupColumn("When");
		ImGui::TableSetupColumn("Peak (p/m²)");
		ImGui::TableSetupColumn("LOS", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableSetupColumn("Kind");
		ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableHeadersRow();
		for (int32 Index = 0; Index < Report.ProblemAreas.Num(); ++Index) {
			const FCrowdReportProblemArea& Problem = Report.ProblemAreas[Index];
			ImGui::PushID(Index);
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::Text("%d", Index + 1);
			ImGui::TableSetColumnIndex(1);
			ImGui::TextUnformatted(TCHAR_TO_UTF8(*Problem.HeatmapRegionName));
			ImGui::TableSetColumnIndex(2);
			ImGui::Text("%s - %s (%.0f s)", TCHAR_TO_UTF8(*FormatTime(Problem.Start)), TCHAR_TO_UTF8(*FormatTime(Problem.End)), Problem.GetDuration());
			ImGui::TableSetColumnIndex(3);
			ImGui::Text("%.2f", Problem.PeakDensity);
			ImGui::TableSetColumnIndex(4);
			ImGui::TextColored(GetLOSColor(Problem.PeakLevel), "%c", char(Problem.PeakLevel));
			ImGui::TableSetColumnIndex(5);
			ImGui::TextUnformatted(Problem.bSustained ? "Sustained" : "Temporary");
			ImGui::TableSetColumnIndex(6);
			ImGui::BeginDisabled(!View.bCanJump);
			if (ImGui::SmallButton(ICON_FA_LOCATION_CROSSHAIRS "  Show") && View.bCanJump) {
				View.ShowProblem(Problem);
			}
			ImGui::EndDisabled();
			ItemTooltip(View.bCanJump ? JumpTooltip : NoJumpTooltip);
			ImGui::PopID();
		}
		ImGui::EndTable();
	}

	/** The problem areas gallery: the worst ones' pictures */
	void DrawGallery(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		ImGui::Spacing();
		ImGuiTheme::SeparatorHeading(TCHAR_TO_UTF8(CrowdReportStyle::GetGalleryTitle()));
		if (Report.ProblemAreas.IsEmpty()) {
			ImGui::TextDisabled("No problem areas.");
			return;
		}
		const int32 Shown = FMath::Min(Report.ProblemAreas.Num(), int32(UCrowdReportSubsystem::MaxThumbnails));
		const ImGuiStyle& Style = ImGui::GetStyle();
		const float CellWidth = GalleryPictureSize.x + Style.FramePadding.x * 2.f;
		const int32 Columns = FMath::Max(1, int32((ImGui::GetContentRegionAvail().x + Style.ItemSpacing.x) / (CellWidth + Style.ItemSpacing.x)));
		ImGui::PushID("Gallery");
		for (int32 Index = 0; Index < Shown; ++Index) {
			const FCrowdReportProblemArea& Problem = Report.ProblemAreas[Index];
			if (Index % Columns != 0) {
				ImGui::SameLine();
			}
			ImGui::BeginGroup();
			ProblemPicture(View, Index, GalleryPictureSize);
			ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + CellWidth);
			ImGui::TextColored(GetLOSColor(Problem.PeakLevel), "%d.  LOS %c", Index + 1, char(Problem.PeakLevel));
			ImGui::SameLine();
			ImGui::TextDisabled("at %s", TCHAR_TO_UTF8(*FormatTime(Problem.PeakTime)));
			ImGui::TextWrapped("%s", TCHAR_TO_UTF8(*Problem.Label));
			ImGui::PopTextWrapPos();
			ImGui::EndGroup();
		}
		ImGui::PopID();
		if (Report.ProblemAreas.Num() > Shown) {
			ImGui::TextDisabled("%d more listed in section 15, without pictures.", Report.ProblemAreas.Num() - Shown);
		}
	}

	/** §17: the final grade and the user's conclusion */
	void DrawConclusion(const FReportView& View) {
		const ImVec4 GradeColor = GetLOSColor(View.Report.OverallGrade);
		SectionHeading(17);
		const char Letter[2] = { char(View.Report.OverallGrade), 0 };
		ImGui::TextDisabled("Final grade");
		ImGui::SameLine();
		BigText(Letter, ImGui::GetFontSize() * 2.5f, &GradeColor);
		View.Edit("##Conclusion", View.Text.Conclusion, "Conclude the report.");
	}

	/** §18: journey times (spawn to despawn) overall, their spread and per route */
	void DrawJourneyTimes(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		SectionHeading(18);
		const FCrowdReportJourneys& Journeys = Report.Journeys;
		if (Journeys.Completed == 0 && Journeys.StillInside == 0 && Journeys.Partial == 0) {
			ImGui::TextDisabled("No journeys: nobody was recorded.");
			return;
		}
		const FCrowdReportJourneyStats& Overall = Journeys.Overall;
		const bool bTimed = Journeys.Completed > 0;
		const FString None(TEXT("-"));
		if (BeginKpiRow("##JourneyKpis", 4)) {
			KpiTile("Completed journeys", FString::FromInt(Journeys.Completed), TEXT("spawned and left within the recording"));
			KpiTile("Median journey time", bTimed ? FormatTime(Overall.Median) : None,
				bTimed ? FString::Printf(TEXT("mean %s, %s - %s"), *FormatTime(Overall.Mean), *FormatTime(Overall.Min), *FormatTime(Overall.Max)) : FString());
			KpiTile("95th percentile", bTimed ? FormatTime(Overall.P95) : None, TEXT("95% of journeys took at most this"));
			KpiTile("Mean waiting", bTimed ? FormatTime(Overall.MeanWaiting) : None,
				bTimed ? FString::Printf(TEXT("%.0f%% of the journey (under %.2f m/s)"), Overall.MeanWaitingPercent, Report.Params.WaitingSpeed / 100.f) : FString());
			EndKpiRow();
		}
		ImGui::TextDisabled("%d still inside at the end of the recording, %d already inside at its start: counted, not timed.", Journeys.StillInside, Journeys.Partial);

		if (!bTimed) {
			ImGui::TextDisabled("No completed journeys to time: nobody both spawned and left within the recording.");
			return;
		}

		// Histogram of journey times: a bar per bin, at its centre
		if (!Journeys.Histogram.IsEmpty() && Journeys.HistogramBinSeconds > 0.0) {
			const int32 Count = Journeys.Histogram.Num();
			TArray<double> Centres;
			TArray<double> Counts;
			Centres.Reserve(Count);
			Counts.Reserve(Count);
			for (int32 Bin = 0; Bin < Count; ++Bin) {
				Centres.Add((Bin + 0.5) * Journeys.HistogramBinSeconds);
				Counts.Add(Journeys.Histogram[Bin]);
			}
			if (ImPlot::BeginPlot("##JourneyHistogram", ImVec2(-1.f, ImGui::GetFontSize() * 14.f), ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect | ImPlotFlags_NoLegend)) {
				ImPlot::SetupAxes("journey time (m:ss)", "journeys", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
				ImPlot::SetupAxisFormat(ImAxis_X1, &FormatTimeTick);
				ImPlot::PlotBars("Journeys", Centres.GetData(), Counts.GetData(), Count, Journeys.HistogramBinSeconds * 0.9);
				ImPlot::EndPlot();
			}
		}

		// Per route, in the order given (most journeys first)
		if (!Journeys.Routes.IsEmpty() && ImGui::BeginTable("##Routes", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
			ImGui::TableSetupColumn("Route");
			ImGui::TableSetupColumn("Journeys");
			ImGui::TableSetupColumn("Mean");
			ImGui::TableSetupColumn("Median");
			ImGui::TableSetupColumn("95th pct.");
			ImGui::TableSetupColumn("Mean waiting");
			ImGui::TableHeadersRow();
			for (const FCrowdReportRoute& Route : Journeys.Routes) {
				const FCrowdReportJourneyStats& Stats = Route.Stats;
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::Text("%s  " ICON_FA_ARROW_RIGHT "  %s", TCHAR_TO_UTF8(*Route.Origin), TCHAR_TO_UTF8(*Route.Destination));
				ImGui::TableSetColumnIndex(1);
				ImGui::Text("%d", Stats.Count);
				ImGui::TableSetColumnIndex(2);
				ImGui::TextUnformatted(TCHAR_TO_UTF8(*FormatTime(Stats.Mean)));
				ImGui::TableSetColumnIndex(3);
				ImGui::TextUnformatted(TCHAR_TO_UTF8(*FormatTime(Stats.Median)));
				ImGui::TableSetColumnIndex(4);
				ImGui::TextUnformatted(TCHAR_TO_UTF8(*FormatTime(Stats.P95)));
				ImGui::TableSetColumnIndex(5);
				ImGui::Text("%s  (%.0f%%)", TCHAR_TO_UTF8(*FormatTime(Stats.MeanWaiting)), Stats.MeanWaitingPercent);
			}
			ImGui::EndTable();
		}
	}

	/** §19: each throughput gate recounted from the recording, and its flow over time */
	void DrawThroughputGates(const FReportView& View) {
		const FCrowdReport& Report = View.Report;
		SectionHeading(19);
		if (Report.Gates.IsEmpty()) {
			ImGui::TextDisabled("No throughput gates in the layout.");
			return;
		}
		if (ImGui::BeginTable("##Gates", 7, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
			ImGui::TableSetupColumn("Gate");
			ImGui::TableSetupColumn("Count");
			ImGui::TableSetupColumn("Width (m)");
			ImGui::TableSetupColumn("Mean (/min)");
			ImGui::TableSetupColumn("Peak minute");
			ImGui::TableSetupColumn("Peak (p/m/min)");
			ImGui::TableSetupColumn("LOS", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableHeadersRow();
			for (const FCrowdReportGateResult& Gate : Report.Gates) {
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::TextUnformatted(TCHAR_TO_UTF8(*Gate.Name));
				ImGui::TableSetColumnIndex(1);
				ImGui::Text("%d", Gate.Count);
				ImGui::TableSetColumnIndex(2);
				ImGui::Text("%.1f", Gate.WidthMetres);
				ImGui::TableSetColumnIndex(3);
				ImGui::Text("%.1f", Gate.MeanFlowPerMinute);
				ImGui::TableSetColumnIndex(4);
				ImGui::Text("%d at %s", Gate.PeakMinuteCount, TCHAR_TO_UTF8(*FormatTime(Gate.PeakMinuteStart)));
				ImGui::TableSetColumnIndex(5);
				ImGui::Text("%.1f", Gate.PeakFlowPerMetre);
				ImGui::TableSetColumnIndex(6);
				ImGui::TextColored(GetLOSColor(Gate.Level), "%c", char(Gate.Level));
			}
			ImGui::EndTable();
		}

		// Flow per gate over time, in the station's time buckets
		bool bAnyFlow = false;
		for (const FCrowdReportGateResult& Gate : Report.Gates) {
			bAnyFlow |= !Gate.FlowPerMinute.IsEmpty();
		}
		if (bAnyFlow && ImPlot::BeginPlot("##GateFlow", ImVec2(-1.f, ImGui::GetFontSize() * 14.f), ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect)) {
			ImPlot::SetupAxes("simulation time (m:ss)", "people/min", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
			ImPlot::SetupAxisFormat(ImAxis_X1, &FormatTimeTick);
			ImPlot::SetupLegend(ImPlotLocation_NorthWest);
			TArray<double> Times;
			TArray<double> Flows;
			for (int32 GateIndex = 0; GateIndex < Report.Gates.Num(); ++GateIndex) {
				const FCrowdReportGateResult& Gate = Report.Gates[GateIndex];
				const int32 Count = Gate.FlowPerMinute.Num();
				if (Count == 0) {
					continue;
				}
				Times.Reset(Count);
				Flows.Reset(Count);
				for (int32 Bucket = 0; Bucket < Count; ++Bucket) {
					Times.Add(Report.StationSeries.GetBucketTime(Bucket));
					Flows.Add(Gate.FlowPerMinute[Bucket]);
				}
				// Gates may share a name: the index keeps their lines apart
				const FString Label = FString::Printf(TEXT("%s##Gate%d"), *Gate.Name, GateIndex);
				ImPlot::PlotLine(TCHAR_TO_UTF8(*Label), Times.GetData(), Flows.GetData(), Count);
			}
			ImPlot::EndPlot();
		}
		MutedNote("Recounted from the recorded agent paths; gates moved during the run are counted where they are now.");
	}
}

void UImGuiSystem::OpenReportWindow() {
	UCrowdReportSubsystem* Reports = UCrowdReportSubsystem::Get(GetWorld());
	if (!Reports) {
		return;
	}
	bShowReportWindow = true;
	ReportMessage.Reset();
	bReportFailed = false;
	// The report is of the recording as it is: a running simulation would keep it waiting (and stale) forever
	if (PauseForReport(*GetWorld())) {
		ReportMessage = PausedMessage;
	}
	// Loads the written sections, and asks for a build if there's no report or it's stale
	Reports->OpenReport();
	// Folded by a jump to a problem area: open it out again
	ImGui::SetWindowCollapsed(ReportWindowName, false);
	ImGui::SetWindowFocus(ReportWindowName);
}

void UImGuiSystem::DrawReportWindow() {
	UCrowdReportSubsystem* Reports = UCrowdReportSubsystem::Get(GetWorld());
	if (!bShowReportWindow || !Reports) {
		return;
	}
	UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());

	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(920.f, 780.f), ImGuiCond_FirstUseEver);
	// Collapsible: a jump to a problem area folds it to its title bar, so the view it moved to isn't hidden behind it
	const bool bVisible = ImGui::Begin(ReportWindowName, &bShowReportWindow, ImGuiWindowFlags_NoDocking);
	ON_SCOPE_EXIT {
		ImGui::End();
		if (!bShowReportWindow) {
			Reports->CloseReport();	// Cancels a build, saves the written sections
		}
	};
	if (!bVisible) {
		return;
	}

	DrawToolbar(*Reports, *GetWorld(), ReportMessage, bReportFailed);

	if (!Reports->HasReport()) {
		ImGui::Spacing();
		if (!Reports->CanBuild()) {
			ImGui::TextDisabled("Nothing recorded yet: run the simulation first.");
		} else if (Reports->IsBuilding()) {
			ImGui::TextDisabled("The report is being built from the recording...");
		} else if (Reports->IsWaitingToBuild()) {
			ImGui::TextDisabled("The report is built from the recording as it is: it begins once the simulation is paused.");
		} else {
			ImGui::TextDisabled("No report yet: Rebuild to build it from the recording.");
		}
		return;
	}
	const FCrowdReport& Report = Reports->GetReport();
	if (!Report.bValid) {
		ImGui::Spacing();
		ImGui::TextDisabled("Nothing recorded yet when this report was built: run the simulation, then Rebuild.");
		return;
	}

	ImGui::Separator();
	// The body scrolls on its own under the toolbar; the window itself never needs to
	if (!ImGui::BeginChild("##ReportBody", ImVec2(0.f, 0.f), ImGuiChildFlags_None)) {
		ImGui::EndChild();
		return;
	}

	// Shows a problem area like clicking its congestion band: from a moment before it, looking at its worst spot. The
	// window covers most of the view, so it folds to its title bar (its arrow, or the Report button, opens it again).
	auto ShowProblem = [this, Replay](const FCrowdReportProblemArea& Problem) {
		if (!Replay) {
			return;
		}
		const double Time = FMath::Max(Problem.Start - MarkerLeadSeconds, Replay->GetStartTime());
		const TOptional<FVector> Focus(Problem.PeakLocation);
		JumpToMarker(*Replay, Time, Focus);
		ImGui::SetWindowCollapsed(ReportWindowName, true);
	};
	FCrowdReportUserText& Text = Reports->EditUserText();
	const FReportView View{ *Reports, Report, Text, ShowProblem, Replay && Reports->IsFromCurrentRecording() };

	DrawHeader(View);
	DrawWrittenSection(View, 1, "##Summary", Text.ExecutiveSummary, "Write a short summary of the run and its outcome.");
	DrawKpis(View);
	DrawGrade(View);
	DrawAreas(View);
	DrawBottlenecks(View);
	DrawPeakAndSurge(View);
	DrawTime(View);
	DrawDensityOverTime(View);
	DrawPeakPeriod(View);
	DrawLegend(View);
	DrawThresholds(View);
	DrawMethodology(View);
	DrawWrittenSection(View, 14, "##Findings", Text.KeyFindings, "The main findings of this run.");
	DrawImprovementTable(View);
	DrawGallery(View);
	DrawWrittenSection(View, 16, "##Recommendations", Text.Recommendations, "What should change in the layout or operations?");
	DrawConclusion(View);
	DrawJourneyTimes(View);
	DrawThroughputGates(View);

	ImGui::EndChild();
}
