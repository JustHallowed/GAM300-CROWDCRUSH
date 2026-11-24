// Pictures made from report data, without a world: the bottleneck grid and PNG encoding (for the HTML export).

#pragma once

#include "CoreMinimal.h"
#include "CrowdReportTypes.h"

namespace CrowdReportPictures {
	/** The size MakeGridPixels' picture is: (width, height) in cells */
	CROWDREPORT_API FIntPoint GetGridPictureSize(const FCrowdReportDensityGrid& Grid);

	/**
	 * A grid's cells as a picture, one pixel per cell, each in the colour (CrowdReportStyle::GetLOSColor) of the level of
	 * its highest density (MaxDensity) in its kind of area's table (Grid.Scales), as the heatmap colours it; Empty where
	 * nobody ever was. Seen from above like the floorplan import: the top is the box's +X, the right its +Y. Rows top to bottom.
	 */
	CROWDREPORT_API void MakeGridPixels(const FCrowdReportDensityGrid& Grid, FColor Empty, TArray<FColor>& OutPixels, FIntPoint& OutSize);

	/** Pixels (Size.X * Size.Y, rows top to bottom) as a PNG, each pixel Scale x Scale; empty if it couldn't be encoded */
	CROWDREPORT_API TArray<uint8> EncodePng(const TArray<FColor>& Pixels, FIntPoint Size, int32 Scale = 1);
}
