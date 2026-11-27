#pragma once

#include "CoreMinimal.h"

struct FDxfDrawing;

/**
 * What a floor's plan (a top area's box) offers to align it by clicks (Phase 5c): its lines, to snap to their crossings and
 * to draw where it will land, and its snap points (line ends, small shapes' middles), drawing units.
 */
struct SITEIMPORT_API FFloorAlignmentGeometry {
	/** The box they were found in (not valid: none found) */
	FBox2D Box = FBox2D(ForceInit);

	/** Indices into FDxfDrawing::Segments of the lines inside or across the box */
	TArray<int32> SegmentIndices;

	/** Ends of those lines inside the box, and the middles of the closed shapes inside it at most SiteImport::MaxSnapShapeMetres across (columns) */
	TArray<FVector2D> SnapPoints;
};

namespace SiteImport {
	/** A closed shape at most this across (metres) is a column or a post: its middle is a point to align by. */
	constexpr double MaxSnapShapeMetres = 2.0;

	/** Most lines near a click whose crossings are looked at (a grid line's crossing): the nearest are kept (more near one point is a hatch). */
	constexpr int32 MaxSnapCrossingSegments = 64;

	/** A drawing's metres per unit along its right (X) and up (Y): its units both ways. */
	SITEIMPORT_API FVector2D GetDrawingMetresPerSourceUnit(double MetresPerUnit);

	/**
	 * A picture's metres per fraction along its right (X) and up, signed: its fractions' Y runs down. PictureSizeMetres is
	 * its height along world X and its width along world Y (SiteImport::GetPlanSizeMetres).
	 */
	SITEIMPORT_API FVector2D GetPictureMetresPerSourceUnit(const FVector2D& PictureSizeMetres);

	/**
	 * The shift (metres, the plan's right and up: FImportArea::Shift) that puts PointOnFloor (floorplan units) of a floor
	 * where PointOnReference of the reference floor lands, the reference at ReferenceShift. MetresPerSourceUnit:
	 * GetDrawingMetresPerSourceUnit or GetPictureMetresPerSourceUnit.
	 */
	SITEIMPORT_API FVector2D GetAlignedShift(const FVector2D& ReferenceShift, const FVector2D& PointOnFloor, const FVector2D& PointOnReference,
		const FVector2D& MetresPerSourceUnit);

	/**
	 * How far (floorplan units) a floor at FloorShift is drawn from where it lands on the reference floor's plan (at
	 * ReferenceShift): its points moved by this lie over the reference's where they meet. Zero along an axis whose
	 * MetresPerSourceUnit is zero.
	 */
	SITEIMPORT_API FVector2D GetShiftOffsetInSourceUnits(const FVector2D& FloorShift, const FVector2D& ReferenceShift, const FVector2D& MetresPerSourceUnit);

	/** A floor's lines and snap points in Box (drawing units), every layer (as the overview picture), MetresPerUnit the drawing's. */
	SITEIMPORT_API FFloorAlignmentGeometry FindAlignmentGeometry(const FDxfDrawing& Drawing, const FBox2D& Box, double MetresPerUnit);

	/**
	 * The point a click at Point aligns by: the nearest of the snap points and the crossings (inside the geometry's box) of
	 * the lines passing within ToleranceUnits of it (the MaxSnapCrossingSegments nearest). False, OutPoint unchanged, if
	 * none is within ToleranceUnits.
	 */
	SITEIMPORT_API bool SnapToAlignmentPoint(const FDxfDrawing& Drawing, const FFloorAlignmentGeometry& Geometry, const FVector2D& Point, double ToleranceUnits,
		FVector2D& OutPoint);
}
