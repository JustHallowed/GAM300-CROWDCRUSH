#pragma once

#include "CoreMinimal.h"
#include "CrowdReportTypes.h"

/**
 * The report as one self-contained HTML page (inline CSS and SVG charts, images embedded as base64 PNG, print CSS for
 * A4 pages): open it in a browser and print to PDF. It shows what the in-game window shows, through CrowdReportStyle:
 * the same section titles (GetSectionTitle, GetGalleryTitle), the same KPI tiles (section 2: peak pedestrians, peak
 * density, overall grade, simulated time; section 7: peak count, surge, peak density), the same level colours, ratings
 * and descriptions, every time on the replay's clock with FormatTime, and section 13's generated paragraph
 * (GetMethodologyText) above the user's own text. Charts run over the simulation clock (absolute), like the window's.
 *
 * Images, by key (any missing one is left out, with a placeholder):
 * - "problem_<Id>": a problem area's picture (FCrowdReportProblemArea::Id), the replay snapshot of its worst moment
 * - "bottleneck_<Index>": the cumulative density picture of Grids[Index]
 * Sections needing areas, when there are none (bAreasAvailable false), say so: "No areas in this layout: ..." (NoAreasNote).
 */
namespace CrowdReportHtml {
	/** UserText: the written sections, the user's, not part of the computed report */
	CROWDREPORT_API FString Write(const FCrowdReport& Report, const FCrowdReportUserText& UserText, const TMap<FString, TArray<uint8>>& PngImages);

	/** The image keys the page looks for */
	CROWDREPORT_API FString ProblemImageKey(int32 ProblemId);
	CROWDREPORT_API FString BottleneckImageKey(int32 GridIndex);
}
