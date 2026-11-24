#include "CrowdReportHtml.h"
#include "CrowdReportMath.h"
#include "CrowdReportStyle.h"
#include "Misc/Base64.h"

// The page is written as one string with small helpers per section. Non-ASCII glyphs are written as HTML entities
// (&sup2;, &middot;, &ndash;) so the source stays ASCII; names and user text are escaped, as they come from the user.
// Section titles, level colours and words, times and the methodology paragraph come from CrowdReportStyle, shared with
// the in-game window.

namespace {
	using CrowdReportStyle::FormatTime;

	const TCHAR* WipNote = TEXT("Work in progress: area types are not available yet");

	/** Escapes the five characters that matter in text and attribute values */
	FString Escape(const FString& Text) {
		FString Out;
		Out.Reserve(Text.Len() + 16);
		for (const TCHAR Ch : Text) {
			switch (Ch) {
			case '&':  Out += TEXT("&amp;"); break;
			case '<':  Out += TEXT("&lt;"); break;
			case '>':  Out += TEXT("&gt;"); break;
			case '"':  Out += TEXT("&quot;"); break;
			case '\'': Out += TEXT("&#39;"); break;
			default:   Out.AppendChar(Ch); break;
			}
		}
		return Out;
	}

	FString FormatDensity(float Density) {
		return FString::Printf(TEXT("%.2f p/m&sup2;"), Density);
	}

	/** Recorded positions are in cm; the report speaks metres */
	FString FormatLocation(const FVector& Location) {
		return FString::Printf(TEXT("(%.1f, %.1f) m"), Location.X / 100.0, Location.Y / 100.0);
	}

	/** 'A'..'F' (anything else as 'A') */
	TCHAR ValidLevel(TCHAR Level) {
		return GetCrowdLOSLetter(FMath::Max(0, GetCrowdLOSIndex(Level)));
	}

	FString Letter(TCHAR Level) {
		return FString::Chr(ValidLevel(Level));
	}

	/** A level's colour (CrowdReportStyle::GetLOSColor) as #rrggbb */
	FString LevelColor(TCHAR Level) {
		const FColor Color = CrowdReportStyle::GetLOSColor(ValidLevel(Level));
		return FString::Printf(TEXT("#%02x%02x%02x"), Color.R, Color.G, Color.B);
	}

	/** Text on a level's colour: dark on the light ones, white on the rest */
	const TCHAR* LevelInk(TCHAR Level) {
		const FColor Color = CrowdReportStyle::GetLOSColor(ValidLevel(Level));
		return 0.299f * Color.R + 0.587f * Color.G + 0.114f * Color.B > 150.f ? TEXT("#1d2430") : TEXT("#fff");
	}

	FString Badge(TCHAR Level) {
		return FString::Printf(TEXT("<span class=\"badge\" style=\"background:%s;color:%s\">%s</span>"), *LevelColor(Level), LevelInk(Level), *Letter(Level));
	}

	/** User text, newlines kept by the CSS; an empty one shows a muted placeholder instead */
	FString UserParagraph(const FString& Text, const TCHAR* Placeholder) {
		if (Text.TrimStartAndEnd().IsEmpty()) {
			return FString::Printf(TEXT("<p class=\"user-text empty\">%s</p>\n"), Placeholder);
		}
		return FString::Printf(TEXT("<p class=\"user-text\">%s</p>\n"), *Escape(Text));
	}

	/** An embedded PNG, or a placeholder naming its key so a missing picture is visible (and testable) */
	FString Image(const TMap<FString, TArray<uint8>>& Images, const FString& Key, const FString& Alt) {
		const TArray<uint8>* Png = Images.Find(Key);
		if (Png && Png->Num() > 0) {
			return FString::Printf(TEXT("<img class=\"shot\" alt=\"%s\" src=\"data:image/png;base64,%s\">"), *Escape(Alt), *FBase64::Encode(*Png));
		}
		return FString::Printf(TEXT("<div class=\"shot img-missing\" data-missing=\"%s\">Picture not available</div>"), *Escape(Key));
	}

	FString WipBlock() {
		return FString::Printf(TEXT("<div class=\"wip\">%s</div>\n"), WipNote);
	}

	/** A numbered section, titled by CrowdReportStyle::GetSectionTitle */
	void BeginSection(FString& Out, int32 Number) {
		Out.Appendf(TEXT("<section>\n<h2><span class=\"num\">%02d</span>%s</h2>\n"), Number, *Escape(CrowdReportStyle::GetSectionTitle(Number)));
	}

	/** The unnumbered problem areas gallery */
	void BeginGallerySection(FString& Out) {
		Out.Appendf(TEXT("<section>\n<h2><span class=\"num\"></span>%s</h2>\n"), *Escape(CrowdReportStyle::GetGalleryTitle()));
	}

	void EndSection(FString& Out) {
		Out += TEXT("</section>\n");
	}

	// ---- Charts ----

	/** The line colours, in order: the station first, then areas or gates */
	const TCHAR* const SeriesPalette[] = {
		TEXT("#1f3a5f"), TEXT("#2a9d8f"), TEXT("#d9822b"), TEXT("#8e5bd8"), TEXT("#c43c5a"), TEXT("#3b82c4"), TEXT("#6d8c2f")
	};

	const TCHAR* GetSeriesColor(int32 Index) {
		return SeriesPalette[Index % UE_ARRAY_COUNT(SeriesPalette)];
	}

	/** Chart frame shared by every chart (SVG user units); X runs from XMin to XMax, Y from 0 to YMax */
	struct FChartFrame {
		double Width = 720.0;
		double Height = 280.0;
		double Left = 56.0;
		double Right = 16.0;
		double Top = 12.0;
		double Bottom = 40.0;
		double XMin = 0.0;
		double XMax = 1.0;
		double YMax = 1.0;

		double PlotW() const { return Width - Left - Right; }
		double PlotH() const { return Height - Top - Bottom; }
		double X(double Value) const { return Left + FMath::Clamp((Value - XMin) / FMath::Max(XMax - XMin, UE_DOUBLE_SMALL_NUMBER), 0.0, 1.0) * PlotW(); }
		double Y(double Value) const { return Top + PlotH() - FMath::Clamp(Value / YMax, 0.0, 1.0) * PlotH(); }
	};

	/** Y from 0 up to Top rounded up to a whole nice step (about Count of them, at least MinStep); returns the step */
	double SetValueAxis(FChartFrame& Frame, double Top, int32 Count, double MinStep = 0.0) {
		const double Step = CrowdReportMath::GetNiceStep(Top, Count, MinStep);
		Frame.YMax = FMath::Max(FMath::CeilToDouble(Top / Step) * Step, Step);
		return Step;
	}

	/**
	 * X over the simulation clock from Start to End (absolute, as the replay timeline and the in-game window), widened
	 * to whole nice steps of at least a second; returns the step
	 */
	double SetTimeAxis(FChartFrame& Frame, double Start, double End) {
		const double Step = CrowdReportMath::GetNiceStep(FMath::Max(End - Start, 1.0), 6, 1.0);
		Frame.XMin = FMath::FloorToDouble(Start / Step) * Step;
		Frame.XMax = Frame.XMin + FMath::Max(FMath::CeilToDouble((End - Frame.XMin) / Step - 1e-9), 1.0) * Step;
		return Step;
	}

	/** Y grid and labels (Decimals after the point), both axis lines and their labels; the X ticks are the caller's */
	void ChartYAxis(FString& Svg, const FChartFrame& Frame, double YStep, int32 Decimals, const TCHAR* XLabel, const TCHAR* YLabel) {
		for (int32 Index = 0; Index * YStep <= Frame.YMax + YStep * 0.01; ++Index) {
			const double Value = Index * YStep;
			const double Y = Frame.Y(Value);
			const FString Label = Decimals <= 0 ? FString::Printf(TEXT("%.0f"), Value) : Decimals == 1 ? FString::Printf(TEXT("%.1f"), Value) : FString::Printf(TEXT("%.2f"), Value);
			Svg.Appendf(TEXT("<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" class=\"grid\"/>"), Frame.Left, Y, Frame.Left + Frame.PlotW(), Y);
			Svg.Appendf(TEXT("<text x=\"%.1f\" y=\"%.1f\" class=\"tick\" text-anchor=\"end\">%s</text>\n"), Frame.Left - 6.0, Y + 4.0, *Label);
		}
		Svg.Appendf(TEXT("<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" class=\"axis\"/>"), Frame.Left, Frame.Top, Frame.Left, Frame.Top + Frame.PlotH());
		Svg.Appendf(TEXT("<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" class=\"axis\"/>\n"), Frame.Left, Frame.Top + Frame.PlotH(), Frame.Left + Frame.PlotW(), Frame.Top + Frame.PlotH());
		Svg.Appendf(TEXT("<text x=\"%.1f\" y=\"%.1f\" class=\"axis-label\" text-anchor=\"middle\">%s</text>"), Frame.Left + Frame.PlotW() / 2.0, Frame.Height - 4.0, XLabel);
		Svg.Appendf(TEXT("<text x=\"14\" y=\"%.1f\" class=\"axis-label\" text-anchor=\"middle\" transform=\"rotate(-90 14 %.1f)\">%s</text>\n"), Frame.Top + Frame.PlotH() / 2.0, Frame.Top + Frame.PlotH() / 2.0, YLabel);
	}

	/** One X tick at Seconds, labelled with FormatTime (rounded to the nearest second first: ticks sit on whole steps) */
	void ChartClockTick(FString& Svg, const FChartFrame& Frame, double Seconds) {
		const double X = Frame.X(Seconds);
		Svg.Appendf(TEXT("<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" class=\"axis\"/>"), X, Frame.Top + Frame.PlotH(), X, Frame.Top + Frame.PlotH() + 4.0);
		Svg.Appendf(TEXT("<text x=\"%.1f\" y=\"%.1f\" class=\"tick\" text-anchor=\"middle\">%s</text>\n"), X, Frame.Top + Frame.PlotH() + 17.0, *FormatTime(FMath::RoundToDouble(Seconds)));
	}

	/** Ticks every Step from XMin to XMax */
	void ChartTimeTicks(FString& Svg, const FChartFrame& Frame, double Step) {
		for (int32 Index = 0; Frame.XMin + Index * Step <= Frame.XMax + Step * 0.01; ++Index) {
			ChartClockTick(Svg, Frame, Frame.XMin + Index * Step);
		}
	}

	/** One line (or a dot for a single value) through (Times[i], Values[i]) */
	void ChartLine(FString& Svg, const FChartFrame& Frame, TConstArrayView<double> Times, TConstArrayView<float> Values, const TCHAR* Color, bool bDashed) {
		if (Values.Num() == 1) {
			Svg.Appendf(TEXT("<circle cx=\"%.1f\" cy=\"%.1f\" r=\"3\" fill=\"%s\"/>\n"), Frame.X(Times[0]), Frame.Y(Values[0]), Color);
		} else if (Values.Num() > 1) {
			FString Points;
			for (int32 Index = 0; Index < Values.Num(); ++Index) {
				Points.Appendf(TEXT("%.1f,%.1f "), Frame.X(Times[Index]), Frame.Y(Values[Index]));
			}
			Svg.Appendf(TEXT("<polyline fill=\"none\" stroke=\"%s\" stroke-width=\"2\" stroke-linejoin=\"round\"%s points=\"%s\"/>\n"),
				Color, bDashed ? TEXT(" stroke-dasharray=\"5 4\"") : TEXT(""), *Points.TrimEnd());
		}
	}

	/** Each bucket's middle on the simulation clock */
	TArray<double> GetBucketMiddles(double BucketStart, double BucketSeconds, int32 Count) {
		TArray<double> Times;
		Times.Reserve(Count);
		for (int32 Index = 0; Index < Count; ++Index) {
			Times.Add(BucketStart + (Index + 0.5) * BucketSeconds);
		}
		return Times;
	}

	struct FLineSeries {
		const FCrowdReportSeries* Series = nullptr;
		bool bMean = false;	// Otherwise the peak
		FString Name;
		const TCHAR* Color = TEXT("#333");
		bool bDashed = false;
	};

	const TArray<float>& GetValues(const FLineSeries& Line) {
		return Line.bMean ? Line.Series->MeanDensity : Line.Series->PeakDensity;
	}

	/** Line chart of density over the simulation clock, Table's levels shaded faintly behind it (FCrowdReport::GetChartReferenceTable) */
	FString DensityLineChart(const TArray<FLineSeries>& Lines, double StartTime, double EndTime, const FFruinScale& Table) {
		FChartFrame Frame;
		float MaxValue = 0.f;
		double End = EndTime;
		for (const FLineSeries& Line : Lines) {
			for (const float Value : GetValues(Line)) {
				MaxValue = FMath::Max(MaxValue, Value);
			}
			End = FMath::Max(End, Line.Series->GetBucketTime(Line.Series->Num()));
		}
		// Up to at least the start of D, so a quiet run still shows where trouble begins
		const double YStep = SetValueAxis(Frame, FMath::Max<double>(MaxValue * 1.15, Table.D), 5);
		const double XStep = SetTimeAxis(Frame, StartTime, End);

		FString Svg = FString::Printf(TEXT("<svg class=\"chart\" viewBox=\"0 0 %.0f %.0f\" role=\"img\" aria-label=\"Pedestrian density over time\">\n"), Frame.Width, Frame.Height);

		// Level bands
		for (int32 Index = 0; Index < CrowdLOSLevelCount; ++Index) {
			const TCHAR Level = GetCrowdLOSLetter(Index);
			const double Low = Table.GetMinDensity(Level);
			const double High = Index + 1 < CrowdLOSLevelCount ? Table.GetMinDensity(GetCrowdLOSLetter(Index + 1)) : Frame.YMax;
			if (Low >= Frame.YMax || High <= Low) continue;
			const double Y0 = Frame.Y(FMath::Min(High, Frame.YMax));
			const double Y1 = Frame.Y(Low);
			Svg.Appendf(TEXT("<rect x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" fill=\"%s\" fill-opacity=\"0.09\"/>"), Frame.Left, Y0, Frame.PlotW(), Y1 - Y0, *LevelColor(Level));
			Svg.Appendf(TEXT("<text x=\"%.1f\" y=\"%.1f\" class=\"band\" text-anchor=\"end\">%s</text>\n"), Frame.Left + Frame.PlotW() - 4.0, Y0 + 11.0, *FString::Chr(Level));
		}

		ChartYAxis(Svg, Frame, YStep, YStep < 0.1 ? 2 : 1, TEXT("Simulation time"), TEXT("Density (p/m&sup2;)"));
		ChartTimeTicks(Svg, Frame, XStep);

		// Series, one point per bucket at its middle
		for (const FLineSeries& Line : Lines) {
			const TArray<float>& Values = GetValues(Line);
			const TArray<double> Times = GetBucketMiddles(Line.Series->StartTime, Line.Series->BucketSeconds, Values.Num());
			ChartLine(Svg, Frame, Times, Values, Line.Color, Line.bDashed);
		}
		Svg += TEXT("</svg>\n");

		Svg += TEXT("<div class=\"legend\">");
		for (const FLineSeries& Line : Lines) {
			Svg.Appendf(TEXT("<span><i style=\"border-top:2px %s %s\"></i>%s</span>"), Line.bDashed ? TEXT("dashed") : TEXT("solid"), Line.Color, *Escape(Line.Name));
		}
		Svg += TEXT("<span class=\"muted\">Shading: walkway LOS bands, for reference</span></div>\n");
		return Svg;
	}

	/** Horizontal bars, one row per area: the peak coloured by its level, the mean as a thin grey bar under it */
	FString AreaBarChart(const TArray<FCrowdReportAreaResult>& Areas) {
		FChartFrame Frame;
		Frame.Left = 170.0;
		Frame.Right = 70.0;
		Frame.Top = 8.0;
		Frame.Bottom = 32.0;
		const double RowH = 30.0;
		Frame.Height = Frame.Top + Frame.Bottom + RowH * Areas.Num();
		float MaxValue = 0.f;
		for (const FCrowdReportAreaResult& Area : Areas) {
			MaxValue = FMath::Max(MaxValue, Area.PeakDensity);
		}
		const double Step = CrowdReportMath::GetNiceStep(FMath::Max<double>(MaxValue, 0.5), 5);
		Frame.XMax = FMath::CeilToDouble(FMath::Max<double>(MaxValue, 0.5) / Step) * Step;

		FString Svg = FString::Printf(TEXT("<svg class=\"chart\" viewBox=\"0 0 %.0f %.0f\" role=\"img\" aria-label=\"Density by location\">\n"), Frame.Width, Frame.Height);
		const double Base = Frame.Top + RowH * Areas.Num();
		for (int32 Index = 0; Index * Step <= Frame.XMax + Step * 0.01; ++Index) {
			const double Value = Index * Step;
			const double X = Frame.X(Value);
			Svg.Appendf(TEXT("<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" class=\"grid\"/>"), X, Frame.Top, X, Base);
			Svg.Appendf(TEXT("<text x=\"%.1f\" y=\"%.1f\" class=\"tick\" text-anchor=\"middle\">%.1f</text>\n"), X, Base + 15.0, Value);
		}
		Svg.Appendf(TEXT("<text x=\"%.1f\" y=\"%.1f\" class=\"axis-label\" text-anchor=\"middle\">Density (p/m&sup2;)</text>\n"), Frame.Left + Frame.PlotW() / 2.0, Frame.Height - 3.0);
		for (int32 Index = 0; Index < Areas.Num(); ++Index) {
			const FCrowdReportAreaResult& Area = Areas[Index];
			const double Y = Frame.Top + RowH * Index;
			Svg.Appendf(TEXT("<text x=\"%.1f\" y=\"%.1f\" class=\"bar-label\" text-anchor=\"end\">%s</text>"), Frame.Left - 8.0, Y + 16.0, *Escape(Area.Name));
			Svg.Appendf(TEXT("<rect x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"14\" rx=\"2\" fill=\"%s\"/>"), Frame.Left, Y + 4.0, Frame.X(Area.PeakDensity) - Frame.Left, *LevelColor(Area.Level));
			Svg.Appendf(TEXT("<rect x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"5\" fill=\"#9aa3ad\"/>"), Frame.Left, Y + 20.0, Frame.X(Area.MeanDensity) - Frame.Left);
			Svg.Appendf(TEXT("<text x=\"%.1f\" y=\"%.1f\" class=\"tick\">%.2f (%s)</text>\n"), Frame.X(Area.PeakDensity) + 6.0, Y + 15.0, Area.PeakDensity, *Letter(Area.Level));
		}
		Svg.Appendf(TEXT("</svg>\n<div class=\"legend\"><span><i style=\"border-top:6px solid %s\"></i>Peak (coloured by LOS)</span><span><i style=\"border-top:4px solid #9aa3ad\"></i>Mean of occupied cells</span></div>\n"),
			*LevelColor('D'));
		return Svg;
	}

	/** Bars of completed journeys per journey-time bin, from 0 */
	FString JourneyHistogram(const FCrowdReportJourneys& Journeys) {
		FChartFrame Frame;
		Frame.Height = 240.0;
		const int32 Bins = Journeys.Histogram.Num();
		int32 MaxCount = 0;
		for (const int32 Count : Journeys.Histogram) {
			MaxCount = FMath::Max(MaxCount, Count);
		}
		const double YStep = SetValueAxis(Frame, FMath::Max(MaxCount, 1), 5, 1.0);
		Frame.XMax = Bins * Journeys.HistogramBinSeconds;

		FString Svg = FString::Printf(TEXT("<svg class=\"chart\" viewBox=\"0 0 %.0f %.0f\" role=\"img\" aria-label=\"Journey time distribution\">\n"), Frame.Width, Frame.Height);
		ChartYAxis(Svg, Frame, YStep, 0, TEXT("Journey time"), TEXT("Journeys"));
		const double BarW = Frame.PlotW() / Bins;
		for (int32 Index = 0; Index < Bins; ++Index) {
			const int32 Count = Journeys.Histogram[Index];
			if (Count <= 0) continue;
			const double Y = Frame.Y(Count);
			Svg.Appendf(TEXT("<rect x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" fill=\"%s\" fill-opacity=\"0.85\"><title>%s &ndash; %s: %d</title></rect>\n"),
				Frame.Left + BarW * Index + 1.0, Y, FMath::Max(BarW - 2.0, 1.0), Frame.Top + Frame.PlotH() - Y, GetSeriesColor(0),
				*FormatTime(Index * Journeys.HistogramBinSeconds), *FormatTime((Index + 1) * Journeys.HistogramBinSeconds), Count);
		}
		// Labels on bin edges, at most about 8 of them
		const int32 Every = FMath::Max(1, FMath::DivideAndRoundUp(Bins, 8));
		for (int32 Edge = 0; Edge <= Bins; Edge += Every) {
			ChartClockTick(Svg, Frame, Edge * Journeys.HistogramBinSeconds);
		}
		Svg += TEXT("</svg>\n");
		return Svg;
	}

	/** Each gate's crossings per minute over the simulation clock, one line per gate */
	FString GateFlowChart(const FCrowdReport& Report) {
		// Gate buckets are the station series' buckets
		const double BucketStart = Report.StationSeries.Num() > 0 ? Report.StationSeries.StartTime : Report.StartTime;
		const double BucketSeconds = Report.StationSeries.BucketSeconds > 0.0 ? Report.StationSeries.BucketSeconds : FMath::Max<double>(Report.Params.BucketSeconds, 1.0);

		FChartFrame Frame;
		float MaxValue = 0.f;
		double End = Report.EndTime;
		for (const FCrowdReportGateResult& Gate : Report.Gates) {
			for (const float Value : Gate.FlowPerMinute) {
				MaxValue = FMath::Max(MaxValue, Value);
			}
			End = FMath::Max(End, BucketStart + Gate.FlowPerMinute.Num() * BucketSeconds);
		}
		const double YStep = SetValueAxis(Frame, FMath::Max<double>(MaxValue * 1.15, 1.0), 5);
		const double XStep = SetTimeAxis(Frame, Report.StartTime, End);

		FString Svg = FString::Printf(TEXT("<svg class=\"chart\" viewBox=\"0 0 %.0f %.0f\" role=\"img\" aria-label=\"Gate flow over time\">\n"), Frame.Width, Frame.Height);
		ChartYAxis(Svg, Frame, YStep, YStep >= 1.0 ? 0 : 1, TEXT("Simulation time"), TEXT("Flow (people/min)"));
		ChartTimeTicks(Svg, Frame, XStep);
		for (int32 GateIndex = 0; GateIndex < Report.Gates.Num(); ++GateIndex) {
			const TArray<float>& Values = Report.Gates[GateIndex].FlowPerMinute;
			const TArray<double> Times = GetBucketMiddles(BucketStart, BucketSeconds, Values.Num());
			ChartLine(Svg, Frame, Times, Values, GetSeriesColor(GateIndex), false);
		}
		Svg += TEXT("</svg>\n<div class=\"legend\">");
		for (int32 GateIndex = 0; GateIndex < Report.Gates.Num(); ++GateIndex) {
			Svg.Appendf(TEXT("<span><i style=\"border-top:2px solid %s\"></i>%s</span>"), GetSeriesColor(GateIndex), *Escape(Report.Gates[GateIndex].Name));
		}
		Svg += TEXT("</div>\n");
		return Svg;
	}

	// ---- Sections ----

	/** A KPI tile; ValueColor (#rrggbb) colours the value, empty for the default ink */
	FString KpiTile(const FString& Label, const FString& Value, const FString& Unit, const FString& Sub, const FString& ValueColor = FString()) {
		const FString ValueStyle = ValueColor.IsEmpty() ? FString() : FString::Printf(TEXT(" style=\"color:%s\""), *ValueColor);
		return FString::Printf(TEXT("<div class=\"kpi\"><div class=\"kpi-label\">%s</div><div class=\"kpi-value\"%s>%s<span class=\"unit\">%s</span></div><div class=\"kpi-sub\">%s</div></div>\n"),
			*Label, *ValueStyle, *Value, *Unit, *Sub);
	}

	/** Section 2: the same four tiles as the in-game window */
	FString KeyTiles(const FCrowdReport& Report) {
		FString Out = TEXT("<div class=\"kpis\">\n");
		Out += KpiTile(TEXT("Peak pedestrians"), FString::FromInt(Report.PeakAgents), TEXT(" people"),
			FString::Printf(TEXT("at %s"), *FormatTime(Report.PeakAgentsTime)));
		Out += KpiTile(TEXT("Density at worst spot"), FString::Printf(TEXT("%.2f"), Report.WorstCellDensity), TEXT(" p/m&sup2;"),
			FString::Printf(TEXT("LOS %s (%s) at %s"), *Letter(Report.WorstCellLevel), *CrowdReportStyle::GetAreaTypeWord(Report.WorstCellAreaType),
				*FormatTime(Report.WorstCellTime)), LevelColor(Report.WorstCellLevel));
		Out += KpiTile(TEXT("Overall grade"), FString::Printf(TEXT("LOS %s"), *Letter(Report.OverallGrade)), TEXT(""),
			FString::Printf(TEXT("held at least %.0f s"), Report.Params.MinCongestionSeconds), LevelColor(Report.OverallGrade));
		Out += KpiTile(TEXT("Simulated time"), FormatTime(Report.GetElapsed()), TEXT(""),
			FString::Printf(TEXT("%d problem area(s)"), Report.ProblemAreas.Num()));
		Out += TEXT("</div>\n");
		return Out;
	}

	/** Section 7: the same three tiles as the in-game window */
	FString PeakTiles(const FCrowdReport& Report) {
		FString Out = TEXT("<div class=\"kpis three\">\n");
		Out += KpiTile(TEXT("Peak pedestrian count"), FString::FromInt(Report.PeakAgents), TEXT(" people"),
			FString::Printf(TEXT("inside the measured areas at %s"), *FormatTime(Report.PeakAgentsTime)));
		Out += KpiTile(TEXT("Peak surge"), FString::Printf(TEXT("+%.0f"), Report.PeakSurgePercent), TEXT("%"),
			FString::Printf(TEXT("%s &ndash; %s (within %.0f s)"), *FormatTime(Report.SurgeStart), *FormatTime(Report.SurgeEnd), Report.Params.SurgeWindowSeconds));
		Out += KpiTile(TEXT("Density at worst spot"), FString::Printf(TEXT("%.2f"), Report.WorstCellDensity), TEXT(" p/m&sup2;"),
			FString::Printf(TEXT("LOS %s (%s) at %s, at %s"), *Letter(Report.WorstCellLevel), *CrowdReportStyle::GetAreaTypeWord(Report.WorstCellAreaType),
				*FormatTime(Report.WorstCellTime), *FormatLocation(Report.WorstCellLocation)),
			LevelColor(Report.WorstCellLevel));
		Out += TEXT("</div>\n");
		return Out;
	}

	void WriteHeader(FString& Out, const FCrowdReport& Report) {
		const FString Station = Report.StationName.IsEmpty() ? FString(TEXT("Unnamed station")) : Escape(Report.StationName);
		const FString Date = Report.SimulationDate.GetTicks() > 0 ? Report.SimulationDate.ToString(TEXT("%Y-%m-%d %H:%M")) : FString(TEXT("&ndash;"));
		Out += TEXT("<header>\n<h1>PEDESTRIAN FLOW ANALYSIS REPORT</h1>\n<div class=\"meta\">\n");
		Out.Appendf(TEXT("<div><span class=\"meta-label\">Project summary</span>%s</div>\n"), *Station);
		Out.Appendf(TEXT("<div><span class=\"meta-label\">Simulation date</span>%s</div>\n"), *Date);
		Out.Appendf(TEXT("<div><span class=\"meta-label\">Report version</span>%d</div>\n"), FCrowdReport::Version);
		Out += TEXT("</div>\n</header>\n");
		if (!Report.bValid) {
			Out += TEXT("<div class=\"warning\">Nothing was measured: there is no recording. The figures below are empty.</div>\n");
		}
	}

	void WriteLegendRows(FString& Out, bool bDescriptions) {
		Out += TEXT("<div class=\"los-legend\">\n");
		for (int32 Index = 0; Index < CrowdLOSLevelCount; ++Index) {
			const TCHAR Level = GetCrowdLOSLetter(Index);
			Out.Appendf(TEXT("<div class=\"los-row\">%s<b>%s</b>"), *Badge(Level), CrowdReportStyle::GetLOSRating(Level));
			if (bDescriptions) {
				Out.Appendf(TEXT("<span class=\"muted\">%s</span>"), CrowdReportStyle::GetLOSDescription(Level));
			}
			Out += TEXT("</div>\n");
		}
		Out += TEXT("</div>\n");
	}

	FString GradeBlock(const FCrowdReport& Report) {
		const FString Color = LevelColor(Report.OverallGrade);
		return FString::Printf(TEXT("<div class=\"grade\" style=\"border-color:%s\"><div class=\"grade-letter\" style=\"color:%s\">%s</div><div class=\"grade-text\">Overall LOS<br><b>%s</b></div></div>\n"),
			*Color, *Color, *Letter(Report.OverallGrade), CrowdReportStyle::GetLOSRating(ValidLevel(Report.OverallGrade)));
	}

	void WriteAssessment(FString& Out, const FCrowdReport& Report, const FCrowdReportUserText& Text) {
		BeginSection(Out, 3);
		Out += TEXT("<div class=\"row\">\n");
		Out += GradeBlock(Report);
		WriteLegendRows(Out, false);
		Out += TEXT("</div>\n");
		Out.Appendf(TEXT("<p class=\"muted\">The worst level the station's worst spot held for at least %.0f s, each spot graded by its kind of area in its heatmap's tables. Time at or above each level:</p>\n"),
			Report.Params.MinCongestionSeconds);
		Out += TEXT("<table class=\"compact\"><tr>");
		for (int32 Index = 0; Index < CrowdLOSLevelCount; ++Index) {
			Out.Appendf(TEXT("<th>%s</th>"), *Badge(GetCrowdLOSLetter(Index)));
		}
		Out += TEXT("</tr><tr>");
		for (int32 Index = 0; Index < CrowdLOSLevelCount; ++Index) {
			Out.Appendf(TEXT("<td>%s</td>"), *FormatTime(Report.SecondsAtOrAbove[Index]));
		}
		Out += TEXT("</tr></table>\n");
		Out += UserParagraph(Text.Assessment, TEXT("No assessment written yet."));
		EndSection(Out);
	}

	void WriteAreaTypes(FString& Out, const FCrowdReport& Report) {
		BeginSection(Out, 4);
		if (!Report.bAreasAvailable) {
			Out += WipBlock();
			EndSection(Out);
			return;
		}
		Out += TEXT("<div class=\"cards\">\n");
		for (int32 Type = 0; Type < CrowdAreaTypeCount; ++Type) {
			const ECrowdAreaType AreaType = ECrowdAreaType(Type);
			Out.Appendf(TEXT("<div class=\"card\"><h3>%s</h3>\n"), *Escape(GetCrowdAreaTypeName(AreaType)));
			bool bAny = false;
			for (const FCrowdReportAreaResult& Area : Report.Areas) {
				if (Area.Type != AreaType) continue;
				bAny = true;
				Out.Appendf(TEXT("<div class=\"area\"><div class=\"area-head\">%s <b>%s</b> %s</div>"), *Badge(Area.Level), *Escape(Area.Name), *FormatDensity(Area.PeakDensity));
				// No picture per area yet (no image key in the contract): a placeholder keeps the mockup's layout
				Out += TEXT("<div class=\"shot img-missing small\">Picture not available</div>");
				Out.Appendf(TEXT("<div class=\"muted\">Peak %s at %s, %s; mean of occupied cells %s.</div></div>\n"),
					*FormatDensity(Area.PeakDensity), *FormatTime(Area.PeakTime), *FormatLocation(Area.PeakLocation), *FormatDensity(Area.MeanDensity));
			}
			if (!bAny) {
				Out += TEXT("<div class=\"muted\">No area of this type.</div>\n");
			}
			Out += TEXT("</div>\n");
		}
		Out += TEXT("</div>\n");
		EndSection(Out);
	}

	void WriteComparison(FString& Out, const FCrowdReport& Report) {
		BeginSection(Out, 5);
		if (!Report.bAreasAvailable) {
			Out += WipBlock();
		} else if (Report.Areas.IsEmpty()) {
			Out += TEXT("<p class=\"muted\">No areas measured.</p>\n");
		} else {
			Out += AreaBarChart(Report.Areas);
		}
		EndSection(Out);
	}

	void WriteBottlenecks(FString& Out, const FCrowdReport& Report, const TMap<FString, TArray<uint8>>& Images) {
		BeginSection(Out, 6);
		Out += TEXT("<p class=\"muted\">Each cell's highest density over the whole run, per measured region.</p>\n");
		if (Report.Grids.IsEmpty()) {
			Out += TEXT("<p class=\"muted\">No measured regions.</p>\n");
		}
		Out += TEXT("<div class=\"gallery\">\n");
		for (int32 Index = 0; Index < Report.Grids.Num(); ++Index) {
			const FCrowdReportDensityGrid& Grid = Report.Grids[Index];
			float Max = 0.f;
			for (const float Value : Grid.MaxDensity) {
				Max = FMath::Max(Max, Value);
			}
			Out.Appendf(TEXT("<figure>%s<figcaption><b>%s</b> &middot; highest %s</figcaption></figure>\n"),
				*Image(Images, CrowdReportHtml::BottleneckImageKey(Index), Grid.HeatmapRegionName), *Escape(Grid.HeatmapRegionName), *FormatDensity(Max));
		}
		Out += TEXT("</div>\n");
		Out.Appendf(TEXT("<p>%d stretch%s at %s or worse (see the areas requiring improvement).</p>\n"), Report.ProblemAreas.Num(),
			Report.ProblemAreas.Num() == 1 ? TEXT("") : TEXT("es"), *Badge(Report.Params.GetEffectiveCongestionLetter()));
		EndSection(Out);
	}

	void WriteTime(FString& Out, const FCrowdReport& Report) {
		BeginSection(Out, 8);
		Out += TEXT("<table class=\"kv\">\n");
		Out.Appendf(TEXT("<tr><th>Start (simulation clock)</th><td>%s</td></tr>\n"), *FormatTime(Report.StartTime));
		Out.Appendf(TEXT("<tr><th>End (simulation clock)</th><td>%s</td></tr>\n"), *FormatTime(Report.EndTime));
		Out.Appendf(TEXT("<tr><th>Total elapsed</th><td>%s</td></tr>\n"), *FormatTime(Report.GetElapsed()));
		Out.Appendf(TEXT("<tr><th>Samples</th><td>%d (%.1f per second)</td></tr>\n"), Report.SampleCount, Report.SampleRate);
		Out += TEXT("</table>\n");
		EndSection(Out);
	}

	void WriteDensityOverTime(FString& Out, const FCrowdReport& Report) {
		BeginSection(Out, 9);
		if (Report.StationSeries.Num() == 0) {
			Out += TEXT("<p class=\"muted\">No samples to chart.</p>\n");
		} else {
			TArray<FLineSeries> Lines;
			Lines.Add({ &Report.StationSeries, false, TEXT("Station peak"), GetSeriesColor(0), false });
			Lines.Add({ &Report.StationSeries, true, TEXT("Station mean"), GetSeriesColor(0), true });
			if (Report.bAreasAvailable) {
				for (int32 Index = 0; Index < Report.Areas.Num(); ++Index) {
					if (Report.Areas[Index].Series.Num() == 0) continue;
					Lines.Add({ &Report.Areas[Index].Series, false, Report.Areas[Index].Name + TEXT(" peak"), GetSeriesColor(Index + 1), false });
				}
			}
			Out += DensityLineChart(Lines, Report.StartTime, Report.EndTime, Report.GetChartReferenceTable());
		}
		if (!Report.bAreasAvailable) {
			Out += WipBlock();
		}
		EndSection(Out);
	}

	void WritePeakPeriod(FString& Out, const FCrowdReport& Report, const FCrowdReportUserText& Text, const TMap<FString, TArray<uint8>>& Images) {
		BeginSection(Out, 10);
		if (Report.ProblemAreas.IsValidIndex(Report.PeakPeriodIndex)) {
			const FCrowdReportProblemArea& Peak = Report.ProblemAreas[Report.PeakPeriodIndex];
			Out += TEXT("<div class=\"row\">\n");
			Out += Image(Images, CrowdReportHtml::ProblemImageKey(Peak.Id), Peak.Label);
			Out += TEXT("<table class=\"kv\">\n");
			Out.Appendf(TEXT("<tr><th>Window</th><td>%s &ndash; %s (%s)</td></tr>\n"), *FormatTime(Peak.Start), *FormatTime(Peak.End), *FormatTime(Peak.GetDuration()));
			Out.Appendf(TEXT("<tr><th>Kind</th><td>%s</td></tr>\n"), Peak.bSustained ? TEXT("Sustained") : TEXT("Temporary"));
			Out.Appendf(TEXT("<tr><th>Peak density</th><td>%s %s (%s) at %s</td></tr>\n"), *Badge(Peak.PeakLevel), *FormatDensity(Peak.PeakDensity),
				*CrowdReportStyle::GetAreaTypeWord(Peak.PeakAreaType), *FormatTime(Peak.PeakTime));
			Out.Appendf(TEXT("<tr><th>Where</th><td>%s %s</td></tr>\n"), *Escape(Peak.HeatmapRegionName), *FormatLocation(Peak.PeakLocation));
			Out += TEXT("</table>\n</div>\n");
		} else {
			Out.Appendf(TEXT("<p>No stretch reached the congestion level (%s). The worst moment was at %s: %s %s at %s.</p>\n"),
				*Badge(Report.Params.GetEffectiveCongestionLetter()), *FormatTime(Report.WorstCellTime), *Badge(Report.WorstCellLevel),
				*FormatDensity(Report.WorstCellDensity), *FormatLocation(Report.WorstCellLocation));
		}
		Out += TEXT("<h3>Peak period observations</h3>\n");
		Out += UserParagraph(Text.PeakObservations, TEXT("No observations written yet."));
		EndSection(Out);
	}

	void WriteThresholds(FString& Out, const FCrowdReport& Report) {
		BeginSection(Out, 12);
		Out += TEXT("<div class=\"tables\">\n");
		for (int32 Type = 0; Type < CrowdAreaTypeCount; ++Type) {
			const FCrowdLOSTable& Table = Report.Params.Tables[Type];
			Out.Appendf(TEXT("<table class=\"compact\"><caption>%s</caption><tr><th>LOS</th><th>Density (p/m&sup2;)</th></tr>\n"), *Escape(GetCrowdAreaTypeName(ECrowdAreaType(Type))));
			for (int32 Index = 0; Index < CrowdLOSLevelCount; ++Index) {
				const TCHAR Level = GetCrowdLOSLetter(Index);
				const float Low = Table.GetMinDensity(Level);
				FString Range;
				if (Index == 0) {
					Range = FString::Printf(TEXT("&lt; %.2f"), Table.GetMinDensity('B'));
				} else if (Index == CrowdLOSLevelCount - 1) {
					Range = FString::Printf(TEXT("&ge; %.2f"), Low);
				} else {
					Range = FString::Printf(TEXT("%.2f &ndash; %.2f"), Low, Table.GetMinDensity(GetCrowdLOSLetter(Index + 1)));
				}
				Out.Appendf(TEXT("<tr><td>%s</td><td>%s</td></tr>\n"), *Badge(Level), *Range);
			}
			Out += TEXT("</table>\n");
		}
		Out += TEXT("</div>\n");
		if (!Report.bAreasAvailable) {
			Out += TEXT("<p class=\"muted\">These tables grade areas once there are any; the station as a whole is graded spot by spot with its heatmaps' own tables (walkway, stairway, queuing; the layout editor's Heatmap panel).</p>\n");
		}
		EndSection(Out);
	}

	void WriteMethodology(FString& Out, const FCrowdReport& Report, const FCrowdReportUserText& Text) {
		BeginSection(Out, 13);
		Out.Appendf(TEXT("<p class=\"generated\">%s</p>\n"), *Escape(CrowdReportStyle::GetMethodologyText(Report)));
		Out += UserParagraph(Text.Methodology, TEXT("No scenario description written yet."));
		EndSection(Out);
	}

	void WriteImprovements(FString& Out, const FCrowdReport& Report) {
		BeginSection(Out, 15);
		if (Report.ProblemAreas.IsEmpty()) {
			Out.Appendf(TEXT("<p class=\"muted\">No area reached the congestion level (%s).</p>\n"), *Badge(Report.Params.GetEffectiveCongestionLetter()));
		} else {
			Out += TEXT("<table class=\"list\"><tr><th>Zone</th><th>Issue</th><th>Severity</th></tr>\n");
			for (const FCrowdReportProblemArea& Problem : Report.ProblemAreas) {
				Out.Appendf(TEXT("<tr><td>%s <span class=\"muted\">%s</span></td><td>%s</td><td>%s</td></tr>\n"),
					*Escape(Problem.HeatmapRegionName), *FormatLocation(Problem.PeakLocation), *Escape(Problem.Label), *Badge(Problem.PeakLevel));
			}
			Out += TEXT("</table>\n");
		}
		EndSection(Out);
	}

	void WriteGallery(FString& Out, const FCrowdReport& Report, const TMap<FString, TArray<uint8>>& Images) {
		BeginGallerySection(Out);
		if (Report.ProblemAreas.IsEmpty()) {
			Out += TEXT("<p class=\"muted\">No problem areas.</p>\n");
		} else {
			Out += TEXT("<div class=\"gallery\">\n");
			for (const FCrowdReportProblemArea& Problem : Report.ProblemAreas) {
				Out.Appendf(TEXT("<figure>%s<figcaption>%s <b>%s</b><br><span class=\"muted\">%s &ndash; %s &middot; %s</span></figcaption></figure>\n"),
					*Image(Images, CrowdReportHtml::ProblemImageKey(Problem.Id), Problem.Label), *Badge(Problem.PeakLevel), *Escape(Problem.Label),
					*FormatTime(Problem.Start), *FormatTime(Problem.End), Problem.bSustained ? TEXT("sustained") : TEXT("temporary"));
			}
			Out += TEXT("</div>\n");
		}
		EndSection(Out);
	}

	void WriteFinal(FString& Out, const FCrowdReport& Report, const FCrowdReportUserText& Text) {
		BeginSection(Out, 17);
		Out += TEXT("<div class=\"row\">\n");
		Out += GradeBlock(Report);
		Out += TEXT("<div class=\"grow\">");
		Out += UserParagraph(Text.Conclusion, TEXT("No conclusion written yet."));
		Out += TEXT("</div>\n</div>\n");
		EndSection(Out);
	}

	void WriteJourneys(FString& Out, const FCrowdReport& Report) {
		const FCrowdReportJourneys& Journeys = Report.Journeys;
		const FCrowdReportJourneyStats& Overall = Journeys.Overall;
		BeginSection(Out, 18);
		if (Journeys.Completed <= 0) {
			Out += TEXT("<p class=\"muted\">No completed journeys in the recording.</p>\n");
		} else {
			Out += TEXT("<div class=\"kpis\">\n");
			Out += KpiTile(TEXT("Completed journeys"), FString::FromInt(Journeys.Completed), TEXT(" people"), TEXT("spawn to despawn"));
			Out += KpiTile(TEXT("Median journey time"), FormatTime(Overall.Median), TEXT(""),
				FString::Printf(TEXT("min %s &middot; max %s"), *FormatTime(Overall.Min), *FormatTime(Overall.Max)));
			Out += KpiTile(TEXT("95th percentile"), FormatTime(Overall.P95), TEXT(""),
				FString::Printf(TEXT("mean %s"), *FormatTime(Overall.Mean)));
			Out += KpiTile(TEXT("Mean time waiting"), FormatTime(Overall.MeanWaiting), TEXT(""),
				FString::Printf(TEXT("%.0f%% of journey time"), Overall.MeanWaitingPercent));
			Out += TEXT("</div>\n");
		}
		if (Journeys.StillInside > 0 || Journeys.Partial > 0) {
			Out.Appendf(TEXT("<p class=\"muted\">Counted but not timed: %d still inside at the end of the recording, %d already inside at its start.</p>\n"),
				Journeys.StillInside, Journeys.Partial);
		}
		if (Journeys.Completed > 0) {
			if (Journeys.Histogram.Num() > 0 && Journeys.HistogramBinSeconds > 0.0) {
				Out += JourneyHistogram(Journeys);
			}
			if (!Journeys.Routes.IsEmpty()) {
				Out += TEXT("<table class=\"list\"><tr><th>Route</th><th>Journeys</th><th>Mean</th><th>Median</th><th>95th pct.</th><th>Mean waiting</th></tr>\n");
				for (const FCrowdReportRoute& Route : Journeys.Routes) {
					Out.Appendf(TEXT("<tr><td>%s &rarr; %s</td><td>%d</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td></tr>\n"),
						*Escape(Route.Origin), *Escape(Route.Destination), Route.Stats.Count, *FormatTime(Route.Stats.Mean), *FormatTime(Route.Stats.Median),
						*FormatTime(Route.Stats.P95), *FormatTime(Route.Stats.MeanWaiting));
				}
				Out += TEXT("</table>\n");
			}
			Out.Appendf(TEXT("<p class=\"muted\">Waiting: moving slower than %.2f m/s between two samples.</p>\n"), Report.Params.WaitingSpeed / 100.0);
		}
		EndSection(Out);
	}

	void WriteGates(FString& Out, const FCrowdReport& Report) {
		BeginSection(Out, 19);
		if (Report.Gates.IsEmpty()) {
			Out += TEXT("<p class=\"muted\">No throughput gates in the layout.</p>\n");
			EndSection(Out);
			return;
		}
		Out += TEXT("<table class=\"list\"><tr><th>Gate</th><th>Count</th><th>Width (m)</th><th>Mean flow (/min)</th><th>Peak minute</th><th>Peak flow (p/m/min)</th><th>LOS</th></tr>\n");
		for (const FCrowdReportGateResult& Gate : Report.Gates) {
			const FString PeakMinute = Gate.PeakMinuteCount > 0
				? FString::Printf(TEXT("%d <span class=\"muted\">at %s</span>"), Gate.PeakMinuteCount, *FormatTime(Gate.PeakMinuteStart))
				: FString(TEXT("0"));
			Out.Appendf(TEXT("<tr class=\"gate\"><td>%s</td><td>%d</td><td>%.1f</td><td>%.1f</td><td>%s</td><td>%.1f</td><td>%s</td></tr>\n"),
				*Escape(Gate.Name), Gate.Count, Gate.WidthMetres, Gate.MeanFlowPerMinute, *PeakMinute, Gate.PeakFlowPerMetre, *Badge(Gate.Level));
		}
		Out += TEXT("</table>\n");
		bool bAnyFlow = false;
		for (const FCrowdReportGateResult& Gate : Report.Gates) {
			bAnyFlow |= Gate.FlowPerMinute.Num() > 0;
		}
		if (bAnyFlow) {
			Out += GateFlowChart(Report);
		}
		const FCrowdLOSTable& Table = Report.Params.GateFlowTable;
		FString Thresholds;
		for (int32 Index = 1; Index < CrowdLOSLevelCount; ++Index) {
			const TCHAR Level = GetCrowdLOSLetter(Index);
			Thresholds.Appendf(TEXT("%s%s &ge; %.0f"), Index > 1 ? TEXT(" &middot; ") : TEXT(""), *FString::Chr(Level), Table.GetMinDensity(Level));
		}
		Out.Appendf(TEXT("<p class=\"muted\">Recounted from the recorded agent paths; gates moved during the run are counted where they are now. Flow LOS: Fruin walkway flow (people per metre per minute): %s.</p>\n"),
			*Thresholds);
		EndSection(Out);
	}

	void WriteTextSection(FString& Out, int32 Number, const FString& Text, const TCHAR* Placeholder) {
		BeginSection(Out, Number);
		Out += UserParagraph(Text, Placeholder);
		EndSection(Out);
	}

	const TCHAR* Style = TEXT(R"CSS(
:root { --ink:#1d2430; --muted:#8a93a0; --line:#dfe3e8; --soft:#f5f7f9; --accent:#1f3a5f; }
* { box-sizing:border-box; }
body { margin:0 auto; max-width:900px; padding:24px 16px; background:#fff; color:var(--ink); font:14px/1.45 "Segoe UI", Roboto, Helvetica, Arial, sans-serif; }
header { border-bottom:3px solid var(--accent); padding-bottom:12px; margin-bottom:20px; }
h1 { font-size:22px; letter-spacing:.06em; margin:0 0 10px; color:var(--accent); }
h2 { font-size:16px; margin:0 0 10px; color:var(--accent); border-bottom:1px solid var(--line); padding-bottom:4px; }
h2 .num { display:inline-block; min-width:34px; color:var(--muted); font-weight:600; }
h3 { font-size:14px; margin:10px 0 6px; }
section { margin:0 0 22px; page-break-inside:avoid; break-inside:avoid; }
.meta { display:flex; flex-wrap:wrap; gap:8px 32px; }
.meta-label { display:block; font-size:11px; text-transform:uppercase; letter-spacing:.05em; color:var(--muted); }
.muted { color:var(--muted); }
.warning { background:#fff4e5; border:1px solid #f0c27a; padding:8px 12px; border-radius:6px; margin-bottom:16px; }
.wip { background:var(--soft); border:1px dashed var(--muted); color:var(--muted); padding:12px; border-radius:6px; text-align:center; font-style:italic; margin:8px 0; }
.user-text { white-space:pre-wrap; margin:8px 0; }
.user-text.empty { color:var(--muted); font-style:italic; }
.generated { margin:8px 0; }
.kpis { display:grid; grid-template-columns:repeat(4, 1fr); gap:10px; }
.kpis.three { grid-template-columns:repeat(3, 1fr); }
.kpi { background:var(--soft); border:1px solid var(--line); border-radius:8px; padding:10px 12px; }
.kpi-label { font-size:11px; text-transform:uppercase; letter-spacing:.04em; color:var(--muted); }
.kpi-value { font-size:24px; font-weight:700; margin:4px 0 2px; }
.kpi-value .unit { font-size:12px; font-weight:400; color:var(--muted); margin-left:2px; }
.kpi-sub { font-size:12px; color:var(--muted); }
.row { display:flex; flex-wrap:wrap; gap:16px; align-items:flex-start; }
.grow { flex:1; min-width:240px; }
.grade { display:flex; align-items:center; gap:12px; border:2px solid; border-radius:10px; padding:10px 18px; }
.grade-letter { font-size:64px; font-weight:800; line-height:1; }
.badge { display:inline-block; min-width:20px; padding:1px 6px; border-radius:4px; font-weight:700; text-align:center; margin-right:6px; }
.los-legend { display:flex; flex-direction:column; gap:4px; }
.los-row { display:flex; align-items:baseline; gap:6px; }
.los-row .muted { margin-left:6px; }
table { border-collapse:collapse; margin:8px 0; }
th, td { border:1px solid var(--line); padding:4px 8px; text-align:left; vertical-align:top; }
th { background:var(--soft); font-weight:600; }
table.list { width:100%; }
table.kv th { width:200px; }
caption { text-align:left; font-weight:600; padding-bottom:4px; }
.tables { display:grid; grid-template-columns:repeat(auto-fill, minmax(200px, 1fr)); gap:12px; }
.cards { display:grid; grid-template-columns:repeat(auto-fill, minmax(260px, 1fr)); gap:12px; }
.card { border:1px solid var(--line); border-radius:8px; padding:10px; }
.card h3 { margin-top:0; }
.area { margin-bottom:10px; }
.gallery { display:grid; grid-template-columns:repeat(auto-fill, minmax(260px, 1fr)); gap:12px; }
figure { margin:0; page-break-inside:avoid; break-inside:avoid; }
figcaption { font-size:12px; margin-top:4px; }
.shot { display:block; width:100%; max-width:420px; border-radius:6px; border:1px solid var(--line); }
.img-missing { aspect-ratio:16/9; display:flex; align-items:center; justify-content:center; background:var(--soft); color:var(--muted); font-style:italic; }
.img-missing.small { max-width:260px; margin:4px 0; }
.chart { width:100%; height:auto; display:block; }
.chart .grid { stroke:#e6e9ed; stroke-width:1; }
.chart .axis { stroke:#9aa3ad; stroke-width:1; }
.chart .tick { font-size:11px; fill:#6b7480; }
.chart .band { font-size:10px; fill:#6b7480; font-weight:700; }
.chart .axis-label { font-size:11px; fill:#6b7480; }
.chart .bar-label { font-size:12px; fill:#1d2430; }
.legend { display:flex; flex-wrap:wrap; gap:6px 18px; font-size:12px; margin-top:4px; }
.legend i { display:inline-block; width:22px; vertical-align:middle; margin-right:6px; }
@page { size:A4; margin:14mm; }
@media print { body { max-width:none; padding:0; } .kpis { grid-template-columns:repeat(4, 1fr); } .kpis.three { grid-template-columns:repeat(3, 1fr); } }
@media (max-width:640px) { .kpis, .kpis.three { grid-template-columns:repeat(2, 1fr); } }
)CSS");
}

namespace CrowdReportHtml {
	FString ProblemImageKey(int32 ProblemId) {
		return FString::Printf(TEXT("problem_%d"), ProblemId);
	}

	FString BottleneckImageKey(int32 GridIndex) {
		return FString::Printf(TEXT("bottleneck_%d"), GridIndex);
	}

	FString Write(const FCrowdReport& Report, const FCrowdReportUserText& UserText, const TMap<FString, TArray<uint8>>& PngImages) {
		FString Out;
		Out.Reserve(64 * 1024);
		const FString Title = Report.StationName.IsEmpty() ? FString(TEXT("Pedestrian flow analysis report"))
			: FString::Printf(TEXT("%s &middot; Pedestrian flow analysis report"), *Escape(Report.StationName));
		Out.Appendf(TEXT("<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<title>%s</title>\n<style>%s</style>\n</head>\n<body>\n"),
			*Title, Style);

		WriteHeader(Out, Report);
		WriteTextSection(Out, 1, UserText.ExecutiveSummary, TEXT("No executive summary written yet."));

		BeginSection(Out, 2);
		Out += KeyTiles(Report);
		EndSection(Out);

		WriteAssessment(Out, Report, UserText);
		WriteAreaTypes(Out, Report);
		WriteComparison(Out, Report);
		WriteBottlenecks(Out, Report, PngImages);

		BeginSection(Out, 7);
		Out += PeakTiles(Report);
		EndSection(Out);

		WriteTime(Out, Report);
		WriteDensityOverTime(Out, Report);
		WritePeakPeriod(Out, Report, UserText, PngImages);

		BeginSection(Out, 11);
		WriteLegendRows(Out, true);
		EndSection(Out);

		WriteThresholds(Out, Report);
		WriteMethodology(Out, Report, UserText);
		WriteTextSection(Out, 14, UserText.KeyFindings, TEXT("No key findings written yet."));
		WriteImprovements(Out, Report);
		WriteGallery(Out, Report, PngImages);
		WriteTextSection(Out, 16, UserText.Recommendations, TEXT("No recommendations written yet."));
		WriteFinal(Out, Report, UserText);
		WriteJourneys(Out, Report);
		WriteGates(Out, Report);

		Out += TEXT("</body>\n</html>\n");
		return Out;
	}
}
