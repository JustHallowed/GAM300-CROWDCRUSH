// Tests of the report's HTML export (CrowdReportHtml) on hand-filled reports: no world, no builder.

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdReportHtml.h"
#include "CrowdReportStyle.h"
#include "Misc/Base64.h"

namespace CrowdReportHtmlTests {
	FCrowdReportProblemArea MakeProblem(int32 Id, double Start, double End, float Peak, TCHAR Level, bool bSustained) {
		FCrowdReportProblemArea Problem;
		Problem.Id = Id;
		Problem.Start = Start;
		Problem.End = End;
		Problem.PeakDensity = Peak;
		Problem.PeakTime = (Start + End) * 0.5;
		Problem.PeakLocation = FVector(1250.0, -340.0, 0.0);
		Problem.PeakLevel = Level;
		Problem.bSustained = bSustained;
		Problem.HeatmapRegionName = TEXT("Concourse");
		Problem.Label = FString::Printf(TEXT("LOS %s problem %d"), *FString::Chr(Level), Id);
		return Problem;
	}

	/** A run of 2 minutes from t = 10 s with two problem areas, a density series and one bottleneck grid */
	FCrowdReport MakeReport() {
		FCrowdReport Report;
		Report.bValid = true;
		Report.StationName = TEXT("Punggol MRT");
		Report.SimulationDate = FDateTime(2026, 11, 22, 14, 30);
		Report.StartTime = 10.0;
		Report.EndTime = 130.0;
		Report.SampleCount = 1201;
		Report.SampleRate = 10.f;
		Report.PeakAgents = 87;
		Report.PeakAgentsTime = 70.0;
		Report.PeakSurgePercent = 140.f;
		Report.SurgeStart = 20.0;
		Report.SurgeEnd = 80.0;
		Report.WorstCellDensity = 2.34f;
		Report.WorstCellTime = 75.0;
		Report.WorstCellLevel = 'F';
		Report.OverallGrade = 'E';

		Report.StationSeries.StartTime = Report.StartTime;
		Report.StationSeries.BucketSeconds = 5.0;
		for (int32 Index = 0; Index < 24; ++Index) {
			Report.StationSeries.PeakDensity.Add(0.2f + 0.08f * Index);
			Report.StationSeries.MeanDensity.Add(0.1f + 0.03f * Index);
			Report.StationSeries.AgentCounts.Add(10 + Index * 3);
		}

		Report.ProblemAreas.Add(MakeProblem(3, 60.0, 100.0, 2.34f, 'F', true));
		Report.ProblemAreas.Add(MakeProblem(7, 30.0, 34.0, 1.2f, 'E', false));
		Report.PeakPeriodIndex = 0;

		FCrowdReportDensityGrid Grid;
		Grid.HeatmapRegionName = TEXT("Concourse");
		Grid.GridX = 2;
		Grid.GridY = 1;
		Grid.MaxDensity = { 0.5f, 2.34f };
		Grid.MeanDensity = { 0.1f, 0.6f };
		Report.Grids.Add(Grid);
		return Report;
	}

	FCrowdReportAreaResult MakeArea(const TCHAR* Name, EFruinAreaType Kind, float Peak, TCHAR Level) {
		FCrowdReportAreaResult Area;
		Area.Name = Name;
		Area.Kind = Kind;
		Area.PeakDensity = Peak;
		Area.MeanDensity = Peak * 0.4f;
		Area.Level = Level;
		Area.PeakTime = 50.0;
		Area.Series.StartTime = 10.0;
		Area.Series.BucketSeconds = 5.0;
		Area.Series.PeakDensity = { 0.1f, Peak, 0.3f };
		Area.Series.MeanDensity = { 0.05f, Peak * 0.4f, 0.1f };
		Area.Series.AgentCounts = { 1, 5, 2 };
		return Area;
	}

	int32 CountOf(const FString& Html, const TCHAR* Text) {
		int32 Count = 0;
		for (int32 From = Html.Find(Text, ESearchCase::CaseSensitive); From != INDEX_NONE; From = Html.Find(Text, ESearchCase::CaseSensitive, ESearchDir::FromStart, From + 1)) {
			++Count;
		}
		return Count;
	}

	/** Twelve completed journeys on two routes and two gates, on top of MakeReport */
	void AddJourneysAndGates(FCrowdReport& Report) {
		FCrowdReportJourneys& Journeys = Report.Journeys;
		Journeys.Completed = 12;
		Journeys.StillInside = 4;
		Journeys.Partial = 2;
		Journeys.Overall.Count = 12;
		Journeys.Overall.Mean = 70.0;
		Journeys.Overall.Median = 65.0;
		Journeys.Overall.P95 = 125.0;
		Journeys.Overall.Min = 40.0;
		Journeys.Overall.Max = 130.0;
		Journeys.Overall.MeanWaiting = 14.0;
		Journeys.Overall.MeanWaitingPercent = 20.0;
		Journeys.HistogramBinSeconds = 30.0;
		Journeys.Histogram = { 0, 5, 4, 2, 1 };

		FCrowdReportRoute Route;
		Route.Origin = TEXT("North <entrance>");
		Route.Destination = TEXT("Platform A");
		Route.Stats = Journeys.Overall;
		Route.Stats.Count = 8;
		Journeys.Routes.Add(Route);
		Route.Origin = TEXT("South entrance");
		Route.Destination = TEXT("(none)");
		Route.Stats.Count = 4;
		Journeys.Routes.Add(Route);

		FCrowdReportGateResult Gate;
		Gate.Name = TEXT("Fare gates & exit");
		Gate.Count = 30;
		Gate.WidthMetres = 2.5f;
		Gate.MeanFlowPerMinute = 15.f;
		Gate.PeakMinuteCount = 21;
		Gate.PeakMinuteStart = 40.0;	// 0:40 on the replay clock
		Gate.PeakFlowPerMetre = 8.4f;
		Gate.Level = 'A';
		for (int32 Index = 0; Index < Report.StationSeries.Num(); ++Index) {
			Gate.FlowPerMinute.Add(float(Index % 5) * 6.f);
		}
		Report.Gates.Add(Gate);
		Gate.Name = TEXT("Exit B");
		Gate.Count = 0;
		Gate.PeakMinuteCount = 0;
		Gate.Level = 'A';
		Gate.FlowPerMinute.Init(0.f, Report.StationSeries.Num());
		Report.Gates.Add(Gate);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportHtmlSections, "CrowdCrush.Report.Html.AllSections", CC_TEST_FLAGS)
bool FCrowdCrushReportHtmlSections::RunTest(const FString& Parameters) {
	const FCrowdReport Report = CrowdReportHtmlTests::MakeReport();
	const FString Html = CrowdReportHtml::Write(Report, {}, {});

	TestTrue(TEXT("A whole document"), Html.StartsWith(TEXT("<!DOCTYPE html>")) && Html.Contains(TEXT("</html>")));
	TestTrue(TEXT("Title"), Html.Contains(TEXT("PEDESTRIAN FLOW ANALYSIS REPORT")));
	TestTrue(TEXT("Station name"), Html.Contains(TEXT("Punggol MRT")));
	TestTrue(TEXT("Simulation date"), Html.Contains(TEXT("2026-11-22 14:30")));
	TestTrue(TEXT("A4 print page"), Html.Contains(TEXT("size:A4")));

	// Every heading is the shared title (CrowdReportStyle), numbered 01..19, and the gallery's
	for (int32 Number = 1; Number <= 19; ++Number) {
		const FString Heading = FString::Printf(TEXT("<span class=\"num\">%02d</span>%s</h2>"), Number, CrowdReportStyle::GetSectionTitle(Number));
		TestTrue(FString::Printf(TEXT("Heading %d"), Number), Html.Contains(Heading, ESearchCase::CaseSensitive));
	}
	TestTrue(TEXT("Gallery heading"), Html.Contains(FString::Printf(TEXT("</span>%s</h2>"), CrowdReportStyle::GetGalleryTitle()), ESearchCase::CaseSensitive));
	TestTrue(TEXT("Mockup titles"), Html.Contains(TEXT("</span>Peak and surge statistics</h2>")) && Html.Contains(TEXT("</span>Problem areas</h2>")));

	// The grade's colour is the heatmap's E (FruinLOS::GetColor: 230, 30, 20)
	TestTrue(TEXT("The grade's big letter"), Html.Contains(TEXT("class=\"grade-letter\" style=\"color:#e61e14\">E</div>"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("Badges in the shared colours"), Html.Contains(TEXT("background:#e61e14;")) && Html.Contains(TEXT("background:#00aa3c;")));
	TestTrue(TEXT("Legend ratings"), Html.Contains(TEXT("<b>Very poor</b>")) && Html.Contains(TEXT("<b>Failing</b>")));
	TestTrue(TEXT("Legend descriptions"), Html.Contains(CrowdReportStyle::GetLOSDescription('F')));

	// Section 2: the window's four tiles
	TestTrue(TEXT("Tiles: peak pedestrians"), Html.Contains(TEXT(">Peak pedestrians<")) && Html.Contains(TEXT(">87<")));
	TestTrue(TEXT("Tiles: overall grade"), Html.Contains(TEXT(">Overall grade<")) && Html.Contains(TEXT(">LOS E<")));
	TestTrue(TEXT("Tiles: simulated time"), Html.Contains(TEXT(">Simulated time<")) && Html.Contains(TEXT(">2:00<")));
	TestTrue(TEXT("KPI: peak density, 2 decimals"), Html.Contains(TEXT("2.34")));
	// Times are on the replay's clock, as the timeline shows them: the peak count at t = 70 s is 1:10
	TestTrue(TEXT("Absolute time"), Html.Contains(TEXT("at 1:10")));
	TestFalse(TEXT("No relative time"), Html.Contains(TEXT("at 01:00")) || Html.Contains(TEXT("at 1:00<")));

	// Section 13: the generated paragraph with the report's own sample rate
	TestTrue(TEXT("Methodology paragraph"), Html.Contains(TEXT("<p class=\"generated\">")) && Html.Contains(TEXT("about 10 times a second")));
	// Locations in metres, 1 decimal
	TestTrue(TEXT("Location in metres"), Html.Contains(TEXT("(12.5, -3.4) m")));
	TestTrue(TEXT("Problem areas table"), Html.Contains(TEXT("LOS F problem 3")) && Html.Contains(TEXT("LOS E problem 7")));
	TestTrue(TEXT("Sustained and temporary"), Html.Contains(TEXT("sustained")) && Html.Contains(TEXT("temporary")));
	// Section 12: the heatmap's tables (standard without heatmaps): walkway, queuing, stairway F
	TestTrue(TEXT("Fruin table values"), Html.Contains(TEXT("&ge; 2.17")) && Html.Contains(TEXT("&ge; 5.38")) && Html.Contains(TEXT("&ge; 2.70")));
	TestTrue(TEXT("Empty user text shows a placeholder"), Html.Contains(TEXT("user-text empty")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportHtmlNoAreas, "CrowdCrush.Report.Html.NoteWithoutAreas", CC_TEST_FLAGS)
bool FCrowdCrushReportHtmlNoAreas::RunTest(const FString& Parameters) {
	const TCHAR* NoAreasNote = CrowdReportStyle::GetNoAreasNote();
	FCrowdReport Report = CrowdReportHtmlTests::MakeReport();
	const FString Without = CrowdReportHtml::Write(Report, {}, {});
	TestTrue(TEXT("Note without areas"), Without.Contains(NoAreasNote));

	Report.Areas.Add(CrowdReportHtmlTests::MakeArea(TEXT("Platform queue"), EFruinAreaType::Queuing, 1.9f, 'D'));
	Report.Areas.Add(CrowdReportHtmlTests::MakeArea(TEXT("Escalator_1"), EFruinAreaType::Stairway, 0.8f, 'C'));
	const FString With = CrowdReportHtml::Write(Report, {}, {});
	TestFalse(TEXT("No note with areas"), With.Contains(NoAreasNote));
	TestTrue(TEXT("Areas listed"), With.Contains(TEXT("Platform queue")) && With.Contains(TEXT("Escalator_1")));
	TestTrue(TEXT("A card per kind of area"), With.Contains(TEXT("<h3>Walkway</h3>")) && With.Contains(TEXT("<h3>Queuing</h3>")) && With.Contains(TEXT("<h3>Stairway</h3>")));
	TestTrue(TEXT("Section 12 lists the heatmap's tables"), With.Contains(TEXT("<caption>Stairway</caption>")));
	// The bar chart joins the line chart: two charts with areas
	int32 Charts = 0;
	for (int32 From = With.Find(TEXT("<svg")); From != INDEX_NONE; From = With.Find(TEXT("<svg"), ESearchCase::CaseSensitive, ESearchDir::FromStart, From + 4)) {
		++Charts;
	}
	TestEqual(TEXT("Line chart and bar chart"), Charts, 2);
	TestTrue(TEXT("Area series in the line chart's legend"), With.Contains(TEXT("Platform queue peak")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportHtmlImages, "CrowdCrush.Report.Html.Images", CC_TEST_FLAGS)
bool FCrowdCrushReportHtmlImages::RunTest(const FString& Parameters) {
	const FCrowdReport Report = CrowdReportHtmlTests::MakeReport();
	TestEqual(TEXT("Problem key"), CrowdReportHtml::ProblemImageKey(3), FString(TEXT("problem_3")));
	TestEqual(TEXT("Bottleneck key"), CrowdReportHtml::BottleneckImageKey(0), FString(TEXT("bottleneck_0")));

	// Not a real PNG: the page only embeds the bytes
	const TArray<uint8> Png = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 1, 2, 3, 4 };
	const TArray<uint8> Grid = { 0x89, 'P', 'N', 'G', 9, 9, 9 };
	TMap<FString, TArray<uint8>> Images;
	Images.Add(CrowdReportHtml::ProblemImageKey(3), Png);
	Images.Add(CrowdReportHtml::BottleneckImageKey(0), Grid);
	const FString Html = CrowdReportHtml::Write(Report, {}, Images);

	TestTrue(TEXT("Problem picture embedded"), Html.Contains(TEXT("data:image/png;base64,") + FBase64::Encode(Png)));
	TestTrue(TEXT("Bottleneck picture embedded"), Html.Contains(TEXT("data:image/png;base64,") + FBase64::Encode(Grid)));
	TestFalse(TEXT("No placeholder for a given picture"), Html.Contains(TEXT("data-missing=\"problem_3\"")));
	TestTrue(TEXT("Placeholder for a missing picture"), Html.Contains(TEXT("data-missing=\"problem_7\"")));

	const FString Bare = CrowdReportHtml::Write(Report, {}, {});
	TestTrue(TEXT("Every picture missing without images"), Bare.Contains(TEXT("data-missing=\"problem_3\"")) && Bare.Contains(TEXT("data-missing=\"bottleneck_0\"")));
	TestFalse(TEXT("Nothing embedded without images"), Bare.Contains(TEXT("data:image/png")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportHtmlEscaping, "CrowdCrush.Report.Html.EscapesUserText", CC_TEST_FLAGS)
bool FCrowdCrushReportHtmlEscaping::RunTest(const FString& Parameters) {
	FCrowdReport Report = CrowdReportHtmlTests::MakeReport();
	Report.StationName = TEXT("Tom & Jerry's <Station>");
	FCrowdReportUserText Text;
	Text.ExecutiveSummary = TEXT("<script>alert(\"x\")</script>\nSecond line");
	Report.ProblemAreas[0].Label = TEXT("<b>bold</b>");
	const FString Html = CrowdReportHtml::Write(Report, Text, {});

	TestFalse(TEXT("No raw script tag"), Html.Contains(TEXT("<script>")));
	TestTrue(TEXT("Script escaped"), Html.Contains(TEXT("&lt;script&gt;alert(&quot;x&quot;)&lt;/script&gt;")));
	TestTrue(TEXT("Newline kept for pre-wrap"), Html.Contains(TEXT("&lt;/script&gt;\nSecond line")));
	TestTrue(TEXT("Station name escaped"), Html.Contains(TEXT("Tom &amp; Jerry&#39;s &lt;Station&gt;")));
	TestFalse(TEXT("Label escaped"), Html.Contains(TEXT("<b>bold</b>")));
	TestTrue(TEXT("Label escaped, entity form"), Html.Contains(TEXT("&lt;b&gt;bold&lt;/b&gt;")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportHtmlChart, "CrowdCrush.Report.Html.StationSeriesChart", CC_TEST_FLAGS)
bool FCrowdCrushReportHtmlChart::RunTest(const FString& Parameters) {
	FCrowdReport Report = CrowdReportHtmlTests::MakeReport();
	const FString Html = CrowdReportHtml::Write(Report, {}, {});
	TestTrue(TEXT("An SVG chart"), Html.Contains(TEXT("<svg")));
	TestTrue(TEXT("Lines for peak and mean"), Html.Contains(TEXT("<polyline")));
	TestTrue(TEXT("Legend"), Html.Contains(TEXT("Station peak")) && Html.Contains(TEXT("Station mean")));

	// No samples, no chart (and no division by zero)
	Report.StationSeries = FCrowdReportSeries();
	const FString Empty = CrowdReportHtml::Write(Report, {}, {});
	TestFalse(TEXT("No chart without samples"), Empty.Contains(TEXT("<svg")));

	// A default report (invalid) still writes a page
	const FString Invalid = CrowdReportHtml::Write(FCrowdReport(), {}, {});
	TestTrue(TEXT("Invalid report warned"), Invalid.Contains(TEXT("Nothing was measured")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportHtmlJourneysGates, "CrowdCrush.Report.Html.JourneysAndGates", CC_TEST_FLAGS)
bool FCrowdCrushReportHtmlJourneysGates::RunTest(const FString& Parameters) {
	FCrowdReport Report = CrowdReportHtmlTests::MakeReport();
	CrowdReportHtmlTests::AddJourneysAndGates(Report);
	const FString Html = CrowdReportHtml::Write(Report, {}, {});

	TestTrue(TEXT("Section 18"), Html.Contains(TEXT("<span class=\"num\">18</span>Journey times</h2>"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("Section 19"), Html.Contains(TEXT("<span class=\"num\">19</span>Throughput gates</h2>"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("Histogram chart"), Html.Contains(TEXT("aria-label=\"Journey time distribution\"")));
	TestTrue(TEXT("Gate flow chart"), Html.Contains(TEXT("aria-label=\"Gate flow over time\"")));
	// Station line chart, histogram, gate flow chart
	TestEqual(TEXT("Three charts"), CrowdReportHtmlTests::CountOf(Html, TEXT("<svg")), 3);
	TestTrue(TEXT("Completed tile"), Html.Contains(TEXT("Completed journeys")) && Html.Contains(TEXT(">12<")));
	TestTrue(TEXT("Median and p95 as m:ss"), Html.Contains(TEXT(">1:05<")) && Html.Contains(TEXT(">2:05<")));
	TestTrue(TEXT("Waiting share"), Html.Contains(TEXT("20% of journey time")));
	TestTrue(TEXT("Still inside and partial"), Html.Contains(TEXT("4 still inside")) && Html.Contains(TEXT("2 already inside")));
	TestFalse(TEXT("No empty-journeys note"), Html.Contains(TEXT("No completed journeys in the recording")));
	TestFalse(TEXT("No empty-gates note"), Html.Contains(TEXT("No throughput gates in the layout")));

	TestTrue(TEXT("Route row, origin escaped"), Html.Contains(TEXT("North &lt;entrance&gt; &rarr; Platform A")));
	TestTrue(TEXT("Second route"), Html.Contains(TEXT("South entrance &rarr; (none)")));
	TestEqual(TEXT("One row per gate"), CrowdReportHtmlTests::CountOf(Html, TEXT("<tr class=\"gate\">")), 2);
	TestTrue(TEXT("Gate name escaped"), Html.Contains(TEXT("Fare gates &amp; exit")));
	TestFalse(TEXT("No raw gate name"), Html.Contains(TEXT("Fare gates & exit")));
	TestTrue(TEXT("Peak minute on the replay clock"), Html.Contains(TEXT("21 <span class=\"muted\">at 0:40</span>")));
	TestTrue(TEXT("Width and peak flow"), Html.Contains(TEXT("<td>2.5</td>")) && Html.Contains(TEXT("<td>8.4</td>")));
	TestTrue(TEXT("Gate legend"), Html.Contains(TEXT("</i>Exit B</span>")));
	TestTrue(TEXT("Footnote"), Html.Contains(TEXT("Recounted from the recorded agent paths")));
	TestTrue(TEXT("Flow thresholds"), Html.Contains(TEXT("B &ge; 23")) && Html.Contains(TEXT("F &ge; 82")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportHtmlJourneysGatesEmpty, "CrowdCrush.Report.Html.JourneysAndGatesEmpty", CC_TEST_FLAGS)
bool FCrowdCrushReportHtmlJourneysGatesEmpty::RunTest(const FString& Parameters) {
	FCrowdReport Report = CrowdReportHtmlTests::MakeReport();
	Report.Journeys.StillInside = 3;
	const FString Html = CrowdReportHtml::Write(Report, {}, {});

	TestTrue(TEXT("Empty journeys note"), Html.Contains(TEXT("No completed journeys in the recording")));
	TestTrue(TEXT("Uncounted agents still mentioned"), Html.Contains(TEXT("3 still inside")));
	TestTrue(TEXT("Empty gates note"), Html.Contains(TEXT("No throughput gates in the layout")));
	TestFalse(TEXT("No histogram"), Html.Contains(TEXT("Journey time distribution")));
	TestFalse(TEXT("No gate chart"), Html.Contains(TEXT("Gate flow over time")));
	TestFalse(TEXT("No gate rows"), Html.Contains(TEXT("<tr class=\"gate\">")));
	TestEqual(TEXT("Only the station chart"), CrowdReportHtmlTests::CountOf(Html, TEXT("<svg")), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushReportHtmlUserText, "CrowdCrush.Report.Html.UserTextFromParameter", CC_TEST_FLAGS)
bool FCrowdCrushReportHtmlUserText::RunTest(const FString& Parameters) {
	const FCrowdReport Report = CrowdReportHtmlTests::MakeReport();
	FCrowdReportUserText Text;
	Text.ExecutiveSummary = TEXT("Summary text");
	Text.Assessment = TEXT("Assessment text");
	Text.PeakObservations = TEXT("Peak text");
	Text.Methodology = TEXT("Scenario text");
	Text.KeyFindings = TEXT("Findings text");
	Text.Recommendations = TEXT("Recommendations text");
	Text.Conclusion = TEXT("Conclusion text");
	const FString Html = CrowdReportHtml::Write(Report, Text, {});
	for (const TCHAR* Written : { TEXT("Summary text"), TEXT("Assessment text"), TEXT("Peak text"), TEXT("Scenario text"), TEXT("Findings text"),
		TEXT("Recommendations text"), TEXT("Conclusion text") }) {
		TestTrue(FString::Printf(TEXT("Written: %s"), Written), Html.Contains(FString::Printf(TEXT("<p class=\"user-text\">%s</p>"), Written)));
	}
	TestFalse(TEXT("No placeholders when everything is written"), Html.Contains(TEXT("user-text empty")));
	// The generated methodology stays, before the user's own text
	const int32 Generated = Html.Find(TEXT("<p class=\"generated\">"));
	TestTrue(TEXT("Generated paragraph before the scenario text"), Generated != INDEX_NONE && Generated < Html.Find(TEXT("Scenario text")));
	return true;
}

#endif
