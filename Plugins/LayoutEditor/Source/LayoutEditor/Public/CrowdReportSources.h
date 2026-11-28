// What UCrowdReportSubsystem takes from the world to build a report, where tests can reach it.

#pragma once

#include "CoreMinimal.h"
#include "CrowdReportTypes.h"

class UWorld;

namespace CrowdReportSources {
	/**
	 * The report's areas, from the boxes the heatmaps take their kinds of area from (UHeatmapLayoutSubsystem::
	 * CollectAreaBoxSources, in its order): each escalator's walkway (a stairway) and each Density Area (its own kind of
	 * area), measured as the heatmap measures them: the box's footprint, taken
	 * as level, over the height band of each level of each heatmap it reaches into (an escalator spanning two levels gives
	 * two areas), graded by that heatmap's table for its kind, named "<layout name> · <level name>" (no level name without
	 * levels). Boxes whose centre is outside every heatmap give none.
	 */
	LAYOUTEDITOR_API TArray<FCrowdReportArea> MakeAreas(const UWorld* World);
}
