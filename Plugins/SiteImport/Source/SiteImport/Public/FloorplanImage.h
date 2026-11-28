#pragma once

#include "CoreMinimal.h"
#include "ImportArea.h"
#include "OccupancyGrid.h"
#include "FloorplanImage.generated.h"

/** A greyscale picture, row by row from the top-left; 0 is black, 255 white. */
struct SITEIMPORT_API FGrayImage {
	int32 Width = 0;
	int32 Height = 0;
	TArray<uint8> Pixels;

	bool IsEmpty() const { return Width == 0 || Height == 0; }
	uint8 Get(int32 X, int32 Y) const { return Pixels[Y * Width + X]; }
};

/**
 * How a floorplan image is turned into walls. Lengths are in metres. Reflected so a layout file can store it as it is
 * (FLayoutSaveFloorplan); BuildWallsFromImage uses a Sanitize()d copy, so values read from a file or typed in the UI are safe.
 */
USTRUCT()
struct SITEIMPORT_API FFloorplanSettings {
	GENERATED_BODY()

	/** Size of one image pixel in the real station. The plan's scale: e.g. a 138 m platform drawn 2760 px long is 0.05 */
	UPROPERTY()
	double MetresPerPixel = 0.05;

	/** Pixels this dark or darker are walls (0-255). Negative: chosen from the image (Otsu's method) */
	UPROPERTY()
	int32 Threshold = -1;

	/** Walls are drawn light on a dark background */
	UPROPERTY()
	bool bInvert = false;

	/** Dark marks smaller than this on both sides are dropped: text, door numbers, symbols, specks */
	UPROPERTY()
	double MinMarkSize = 0.5;

	/**
	 * Gaps in walls up to this wide are filled (e.g. walls drawn as two lines). Keep it below the narrowest doorway.
	 * Rounded down to a whole number of grid cells, two at a time: FFloorplanResult::GapWidthFilled is what was used
	 */
	UPROPERTY()
	double MaxGapWidth = 0.2;

	/** Grid the walls are built on: cells are at least this big, and a whole number of pixels. Coarser: fewer, blockier walls */
	UPROPERTY()
	double CellSize = 0.1;

	/**
	 * Direction the walls run in, in degrees (a yaw: X towards Y), within ±45. The walls are built on a grid turned by this
	 * much, so a plan drawn at an angle gives straight walls instead of staircases. FindWallAngle measures it
	 */
	UPROPERTY()
	double WallAngle = 0.0;

	/** Height of the walls made */
	UPROPERTY()
	double WallHeight = 3.0;

	/**
	 * Dark lines thinner than this are dropped, also where they touch a wall: door swings, table rules, dimension lines,
	 * frames. 0 = off (a plan drawn with thin single-line walls needs it off). SiteImport::RemoveThin. Lines along the
	 * plan's direction (WallAngle) are judged by their real thickness; lines at another angle count as up to 1.41x thinner
	 */
	UPROPERTY()
	double MinLineThickness = 0.0;

	/**
	 * Only walls inside this part of the picture are made (a title block, tables, a legend beside the plan cut away), as
	 * fractions of the picture: X right, Y down, 0 - 1. Not valid: the whole picture
	 */
	UPROPERTY()
	FBox2D KeepArea = FBox2D(ForceInit);

	/**
	 * Areas the user marked on the picture (fractions, like KeepArea): top views (each a floor) and side views. With areas,
	 * KeepArea is the import area's box (SiteImport::SanitizeImportAreas)
	 */
	UPROPERTY()
	TArray<FImportArea> Areas;

	/**
	 * Index into Areas of the main floor (a top view), as FDxfSettings::ImportArea; BuildWalls sets it on a copy to build
	 * each floor in turn. INDEX_NONE if there's no top view
	 */
	UPROPERTY()
	int32 ImportArea = INDEX_NONE;

	/**
	 * Clamps every field into a range the conversion can't overflow on or misread: scale 0.1 mm - 100 m per pixel, threshold
	 * -1 (automatic) - 255, lengths 0 - 100 m (walls at least 5 cm tall), angle ±45 degrees, keep area and areas within
	 * the picture, the keep area following the import area.
	 */
	void Sanitize();

	bool operator==(const FFloorplanSettings& Other) const = default;
};

/** One wall to place: a box standing on the ground. All in metres, world axes (X, Y; Z up). */
struct SITEIMPORT_API FWallBox {
	/** Middle of the bottom face */
	FVector BottomCentre = FVector::ZeroVector;

	/** Length along its own X, width along its own Y, height */
	FVector Size = FVector::ZeroVector;

	/** Turn about Z, in degrees (FFloorplanSettings::WallAngle): its own X is the world X turned by this */
	double Yaw = 0.0;

	/** Its own X on world axes (unit length) */
	FVector2D GetDirection() const;

	/**
	 * Its footprint's four corners (metres, world X and Y), counter-clockwise: 0 and 3 its back edge (along its own -X), 1
	 * and 2 its front, so a gantry's or escalator's way runs from the middle of 0-3 to the middle of 1-2
	 */
	TArray<FVector2D> GetFootprintCorners() const;

	/** Whether a point (metres, world X and Y) lies on its footprint grown by Margin on every side */
	bool IsOnFootprint(const FVector2D& Point, double Margin = 0.0) const;

	/** How far (metres) a point (world X and Y) is from its footprint: 0 on it */
	double GetDistanceToFootprint(const FVector2D& Point) const;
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

	/**
	 * Lines thinner than this were dropped, in metres: FFloorplanSettings::MinLineThickness rounded down to an odd number of
	 * pixels (on a turned plan, measured across walls at WallAngle). 0: off, or too fine for the picture's pixels
	 */
	double ThinLineWidth = 0.0;

	/** Size of the whole image in the station, in metres: X along the world X axis (image height), Y along Y (image width) */
	FVector2D PlanSizeMetres = FVector2D::ZeroVector;
};

namespace SiteImport {
	/** Largest image accepted, in pixels: 100 megapixels (about 10000 x 10000). */
	constexpr int64 MaxImagePixels = 100000000;	// no digit separators: UnrealHeaderTool can't read them

	/** MetresPerPixel as BuildWallsFromImage uses it (FFloorplanSettings::Sanitize): clamped to 0.1 mm .. 100 m. */
	SITEIMPORT_API double ClampMetresPerPixel(double MetresPerPixel);

	/** Size of the whole picture in the station at that scale, in metres: X along the world X axis (image height), Y along Y (width). */
	SITEIMPORT_API FVector2D GetPlanSizeMetres(const FGrayImage& Image, double MetresPerPixel);

	/** True if Path has an image extension the floorplan importer reads (.png, .jpg, .jpeg, .bmp). */
	SITEIMPORT_API bool IsFloorplanImageFile(const FString& Path);

	/**
	 * Whether the file at Path is a kind of floorplan the importer reads (a picture, or a DXF drawing: DxfSource.h),
	 * judged by its extension. If not, OutError says what to do instead (export a PDF as PNG, convert a DWG to DXF, ...).
	 * Every reader added later (scans) is decided here.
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

	/** True if Box is a keep area that can be used: valid, finite, and wider than nothing on both axes (not inverted). */
	SITEIMPORT_API bool IsUsableArea(const FBox2D& Box);

	/** The pixels a keep area (FFloorplanSettings::KeepArea, fractions of the picture) covers; the whole picture if it isn't valid. */
	SITEIMPORT_API FGridRect GetKeepAreaPixels(const FGrayImage& Image, const FBox2D& KeepArea);

	/** A grid the size of the image: solid where the pixel is at or below Threshold (above it if bInvert). */
	SITEIMPORT_API FOccupancyGrid ThresholdImage(const FGrayImage& Image, uint8 Threshold, bool bInvert);

	/**
	 * Turns a floorplan picture into walls: threshold, drop small marks, coarsen to the cell size, close small gaps, then
	 * cover the walls with boxes. The plan is centred on the world origin with the top of the image towards +X and its
	 * right towards +Y, which is the picture as seen from above (not mirrored). With a WallAngle the grid is turned by it
	 * (the walls are grown by half a cell first, then a turned cell is solid when more than half of it is wall: straight
	 * edges on a picture drawn at an angle, thin lines kept, walls about a cell thicker)
	 * about the plan's centre and the walls come back turned (FWallBox::Yaw). Stops once there are more than MaxWalls
	 * (see FFloorplanResult::bTooManyWalls), so a noisy picture doesn't build millions first.
	 */
	SITEIMPORT_API FFloorplanResult BuildWallsFromImage(const FGrayImage& Image, const FFloorplanSettings& Settings, int32 MaxWalls = MAX_int32 - 1);

	/**
	 * The direction most walls run in, as a yaw in degrees within [-45, 45): the angle at which the walls (pixels that
	 * ThresholdImage makes solid) line up best with a turned grid. Walls at right angles to each other count the same.
	 * 0 when nothing is clearly better, e.g. on a blank picture. Only inside KeepArea (fractions of the picture) if it's
	 * valid. Fills FFloorplanSettings::WallAngle
	 */
	SITEIMPORT_API double FindWallAngle(const FGrayImage& Image, uint8 Threshold, bool bInvert, const FBox2D& KeepArea = FBox2D(ForceInit));

	/**
	 * A copy no bigger than MaxSize on its longer side, each pixel the average of the block it replaces (the picture as
	 * shown under the walls: a texture that size is enough to see by and stays in GPU limits). Smaller images are copied
	 */
	SITEIMPORT_API FGrayImage ShrinkImage(const FGrayImage& Image, int32 MaxSize);

	/** The part of the picture in Fractions (a box in its fractions, as an area's), whole pixels; empty if that's none of it. */
	SITEIMPORT_API FGrayImage CropGrayImage(const FGrayImage& Image, const FBox2D& Fractions);

	/**
	 * One slab over the box round Walls (world axes, metres), turned with the plan: the box is measured in the frame of the
	 * longest wall's yaw. SlabThicknessMetres thick, standing on Z = 0. For a floor without Floors-layer shapes (and a
	 * picture's floors).
	 */
	SITEIMPORT_API FWallBox MakeSlabUnderWalls(TConstArrayView<FWallBox> Walls);

	/** Writes the picture as a greyscale PNG at Path (its folder is created). The floorplan saved with a layout, when there's no file to copy */
	SITEIMPORT_API bool SaveGrayImageAsPng(const FGrayImage& Image, const FString& Path, FString& OutError);
}
