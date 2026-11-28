// How the report presents its numbers, shared by the in-game window (LayoutEditor) and the HTML export, so both show the
// same colours, words, times and section titles.

#pragma once

#include "CoreMinimal.h"
#include "FruinScale.h"

struct FCrowdReport;

namespace CrowdReportStyle {
	/** A level of service's colour ('A'..'F'), opaque: the heatmap's Fruin colours (FruinLOS::GetColor), so a report
	 * picture and the heatmap in the world agree. Grey for anything else. */
	CROWDREPORT_API FColor GetLOSColor(TCHAR Level);

	/** "Excellent", "Good", "Fair", "Poor", "Very poor", "Failing" (the mockup's legend) */
	CROWDREPORT_API const TCHAR* GetLOSRating(TCHAR Level);

	/** One sentence on what the level means for walkers (Fruin) */
	CROWDREPORT_API const TCHAR* GetLOSDescription(TCHAR Level);

	/** "walkway", "stairway", "queuing": the kind of area a cell was graded as, in running text (as the timeline markers write it) */
	CROWDREPORT_API FString GetAreaTypeWord(EFruinAreaType Type);

	/**
	 * A moment or duration in seconds as m:ss, h:mm:ss from an hour, rounded down to the second like the replay
	 * timeline's readout. Times in the report are on the replay's clock (absolute), so they match the timeline.
	 */
	CROWDREPORT_API FString FormatTime(double Seconds);

	/** The report's section titles by number (1..19), shared by the window and the HTML; empty for others */
	CROWDREPORT_API const TCHAR* GetSectionTitle(int32 Number);

	/** Title of the problem areas gallery (unnumbered, after section 15) */
	CROWDREPORT_API const TCHAR* GetGalleryTitle();

	/** What the per-area sections say when the report has no areas (FCrowdReport::HasAreas false), and how to add some: a full sentence */
	CROWDREPORT_API const TCHAR* GetNoAreasNote();

	/**
	 * §13's generated paragraph (plain text that may hold non-ASCII such as the squared sign; not HTML-escaped): how the numbers were measured, with the
	 * report's own sample rate (FCrowdReport::SampleRate), cell size, congestion level, minimum and merge gap.
	 */
	CROWDREPORT_API FString GetMethodologyText(const FCrowdReport& Report);
}
