#pragma once

#include "CoreMinimal.h"
#include "OccupancyGrid.h"

/** A greyscale picture, row by row from the top-left; 0 is black, 255 white. */
struct SITEIMPORT_API FGrayImage {
	int32 Width = 0;
	int32 Height = 0;
	TArray<uint8> Pixels;

	bool IsEmpty() const { return Width == 0 || Height == 0; }
	uint8 Get(int32 X, int32 Y) const { return Pixels[Y * Width + X]; }
};

/** How a floorplan image is turned into walls. Lengths are in metres. */
struct SITEIMPORT_API FFloorplanSettings {
	/** Size of one image pixel in the real station. The plan's scale: e.g. a 138 m platform drawn 2760 px long is 0.05 */
	double MetresPerPixel = 0.05;

	/** Pixels this dark or darker are walls (0-255). Negative: chosen from the image (Otsu's method) */
	int32 Threshold = -1;

	/** Walls are drawn light on a dark background */
	bool bInvert = false;

	/** Dark marks smaller than this on both sides are dropped: text, door numbers, symbols, specks */
	double MinMarkSize = 0.5;

	/**
	 * Gaps in walls up to this wide are filled (e.g. walls drawn as two lines). Keep it below the narrowest doorway.
	 * Rounded down to a whole number of grid cells, two at a time: FFloorplanResult::GapWidthFilled is what was used
	 */
	double MaxGapWidth = 0.2;

	/** Grid the walls are built on: cells are at least this big, and a whole number of pixels. Coarser: fewer, blockier walls */
	double CellSize = 0.1;

	/** Height of the walls made */
	double WallHeight = 3.0;
};

/** One wall to place: a box standing on the ground. All in metres, world axes (X, Y; Z up). */
struct SITEIMPORT_API FWallBox {
	/** Middle of the bottom face */
	FVector BottomCentre = FVector::ZeroVector;

	/** Length along X, width along Y, height */
	FVector Size = FVector::ZeroVector;
};

/** What BuildWallsFromImage made, and figures for the UI. */
struct SITEIMPORT_API FFloorplanResult {
	TArray<FWallBox> Walls;

	/** More than MaxWalls walls: building stopped there, and Walls is incomplete (MaxWalls + 1 of them) */
	bool bTooManyWalls = false;

	/** Threshold actually used (the automatic one if FFloorplanSettings::Threshold was negative) */
	int32 Threshold = 0;

	/** Marks dropped as text or specks */
	int32 MarksRemoved = 0;

	/** Grid cell size and the widest gap filled, in metres: the settings as rounded to whole pixels and cells */
	double CellSize = 0.0;
	double GapWidthFilled = 0.0;

	/** Size of the whole image in the station, in metres: X along the world X axis (image height), Y along Y (image width) */
	FVector2D PlanSizeMetres = FVector2D::ZeroVector;
};

namespace SiteImport {
	/** Largest image accepted, in pixels: 100 megapixels (about 10000 x 10000). */
	constexpr int64 MaxImagePixels = 100'000'000;

	/** MetresPerPixel as BuildWallsFromImage uses it: clamped to 0.1 mm .. 100 m. */
	SITEIMPORT_API double ClampMetresPerPixel(double MetresPerPixel);

	/** Size of the whole picture in the station at that scale, in metres: X along the world X axis (image height), Y along Y (width). */
	SITEIMPORT_API FVector2D GetPlanSizeMetres(const FGrayImage& Image, double MetresPerPixel);

	/** True if Path has an image extension the floorplan importer reads (.png, .jpg, .jpeg, .bmp). */
	SITEIMPORT_API bool IsFloorplanImageFile(const FString& Path);

	/**
	 * Whether the file at Path is a kind of floorplan the importer reads, judged by its extension. If not, OutError says
	 * what to do instead (export a PDF as PNG, ...). Every reader added later (DXF, scans) is decided here.
	 */
	SITEIMPORT_API bool CheckFloorplanFile(const FString& Path, FString& OutError);

	/** Checks the file (CheckFloorplanFile), then reads and decodes it. Transparent pixels count as white paper. */
	SITEIMPORT_API bool LoadGrayImage(const FString& Path, FGrayImage& OutImage, FString& OutError);

	/**
	 * Decodes an image file's bytes (PNG, JPG, BMP, ...: whatever ImageWrapper reads). Its size is read from the header
	 * first, so a picture over MaxImagePixels is refused before it's decoded.
	 */
	SITEIMPORT_API bool DecodeGrayImage(const TArray64<uint8>& FileBytes, FGrayImage& OutImage, FString& OutError);

	/**
	 * Grey level that best splits the image into dark and light pixels (Otsu's method: largest variance between the two
	 * groups). Pixels at or below it are the dark group.
	 */
	SITEIMPORT_API uint8 FindThreshold(const FGrayImage& Image);

	/** A grid the size of the image: solid where the pixel is at or below Threshold (above it if bInvert). */
	SITEIMPORT_API FOccupancyGrid ThresholdImage(const FGrayImage& Image, uint8 Threshold, bool bInvert);

	/**
	 * Turns a floorplan picture into walls: threshold, drop small marks, coarsen to the cell size, close small gaps, then
	 * cover the walls with boxes. The plan is centred on the world origin with the top of the image towards +X and its
	 * right towards +Y, which is the picture as seen from above (not mirrored). Stops once there are more than MaxWalls
	 * (see FFloorplanResult::bTooManyWalls), so a noisy picture doesn't build millions first.
	 */
	SITEIMPORT_API FFloorplanResult BuildWallsFromImage(const FGrayImage& Image, const FFloorplanSettings& Settings, int32 MaxWalls = MAX_int32 - 1);
}
