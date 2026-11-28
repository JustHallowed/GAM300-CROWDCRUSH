#pragma once

#include "CoreMinimal.h"

struct FDxfDrawing;
struct FWallBox;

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

/** A structural-grid label on a plan (UI-3b): "A", "12", "B'": its text and the point it marks (drawing units). */
struct SITEIMPORT_API FGridLabel {
	/** Trimmed, upper case */
	FString Text;

	/** Its bubble's middle, or the text's position when it has no bubble (a grid layer's text) */
	FVector2D Point = FVector2D::ZeroVector;
};

/**
 * One pairing's say in where a floor sits over another (SiteImport::VoteFloorShift): a label or outline on the floor's plan
 * paired with one alike on the other's, and the offset that puts them on each other.
 */
struct SITEIMPORT_API FFloorShiftVote {
	/** The floor's own item (its label's or outline's index): each counts once in a cluster */
	int32 FloorItemIndex = INDEX_NONE;

	/** What it is (a label's text's id; an outline: its index again): FFloorShiftResult::NumAgreeingGroups counts these */
	int32 GroupId = INDEX_NONE;

	/** Metres, the plan's right and up (as FImportArea::Shift) */
	FVector2D OffsetMetres = FVector2D::ZeroVector;
};

/** Where the votes put a floor (SiteImport::VoteFloorShift). */
struct SITEIMPORT_API FFloorShiftResult {
	/** Metres, the plan's right and up, relative to the other floor: the mean of the votes that agree */
	FVector2D OffsetMetres = FVector2D::ZeroVector;

	/** How many groups (labels, outlines) agree on it; 0: no votes */
	int32 NumAgreeingGroups = 0;

	/** No other offset has as many of the floor's items behind it */
	bool bUnique = false;

	bool IsFound() const { return NumAgreeingGroups > 0 && bUnique; }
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

	// --- Floors lined up by themselves (UI-3b): grid labels on both plans, or the same escalator drawn on both
	/** A round shape at most this across (metres) can be a grid bubble. */
	constexpr double MaxGridBubbleMetres = 3.0;

	/**
	 * How far from a bubble's middle (in its radii, plus the text's height) a text's position may be for the text to be in
	 * it: a centred text's position (its first alignment point) isn't its middle.
	 */
	constexpr double GridBubbleReachRadii = 1.5;

	/** Most grid labels one plan gives (FindGridLabels): more aren't looked at. */
	constexpr int32 MaxGridLabelsPerPlan = 500;

	/** Most votes VoteFloorShift weighs (each against every other): more are dropped. */
	constexpr int32 MaxFloorShiftVotes = 4000;

	/** How far apart (metres) two votes may be and still agree on where a floor sits. */
	constexpr double FloorShiftToleranceMetres = 0.05;

	/** How much (metres, each way) and how far turned (degrees) two escalators' outlines may differ to be the same one drawn on two plans. */
	constexpr double OutlineCopySizeMetres = 0.05;
	constexpr double OutlineCopyDegrees = 1.0;

	/**
	 * Whether a text is a grid label: 1 to 4 letters or digits, the last of them may be followed by ' or . (A, 12, A1, B').
	 * OutLabel: trimmed and upper case.
	 */
	SITEIMPORT_API bool IsGridLabelText(const FString& Text, FString& OutLabel);

	/**
	 * The grid labels on a plan (Box, drawing units; MetresPerUnit the drawing's): its texts and its inserts' attributes
	 * (FDxfDrawing::Attributes) inside Box that IsGridLabelText, each either in a bubble, the nearest round shape
	 * (IsRoundShape) at most MaxGridBubbleMetres across whose middle is within GridBubbleReachRadii of its radius plus the
	 * text's height of the text's position, marking that middle, or on a layer whose name has GRID in it, marking its
	 * position. At most MaxGridLabelsPerPlan, in the drawing's order.
	 */
	SITEIMPORT_API TArray<FGridLabel> FindGridLabels(const FDxfDrawing& Drawing, const FBox2D& Box, double MetresPerUnit);

	/**
	 * The offset most of the floor's items agree on (each item once; votes within ToleranceMetres of a vote agree with it),
	 * the mean of those votes, with how many groups agree; not unique when another offset (further than twice the
	 * tolerance) has as many items. At most MaxFloorShiftVotes are weighed.
	 */
	SITEIMPORT_API FFloorShiftResult VoteFloorShift(TConstArrayView<FFloorShiftVote> Votes, double ToleranceMetres = FloorShiftToleranceMetres);

	/**
	 * Where a floor sits over the reference by their grid labels (FindGridLabels of each plan): every label of the floor's
	 * paired with each of the same text on the reference's votes GetAlignedShift's offset (the reference at 0), weighed by
	 * VoteFloorShift. A grid line labelled at both ends pairs each end with the other's too: those votes don't agree.
	 */
	SITEIMPORT_API FFloorShiftResult FindShiftFromGridLabels(TConstArrayView<FGridLabel> FloorLabels, TConstArrayView<FGridLabel> ReferenceLabels,
		const FVector2D& MetresPerSourceUnit);

	/**
	 * Where a floor sits over the reference by outlines drawn on both (escalators: the same flight on the lower and the
	 * upper plan), each FWallBox as built from its plan before its floor is moved (world axes, metres): every pair of the
	 * same size (within OutlineCopySizeMetres) and way (within OutlineCopyDegrees, either end first) votes the shift that
	 * puts the floor's on the reference's (GetShiftForWorldOffset), weighed by VoteFloorShift.
	 */
	SITEIMPORT_API FFloorShiftResult FindShiftFromOutlineCopies(TConstArrayView<FWallBox> FloorOutlines, TConstArrayView<FWallBox> ReferenceOutlines);

	/**
	 * Whether two plans (their boxes, floorplan units) overlap once moved by their shifts (metres, the plan's right and up;
	 * MetresPerSourceUnit as GetAlignedShift's): floors stacked over each other do, so a line-up that puts one beside the
	 * other is a coincidence of labels or escalators. False if either box isn't valid or MetresPerSourceUnit has a zero.
	 */
	SITEIMPORT_API bool DoShiftedPlansOverlap(const FBox2D& FloorBox, const FVector2D& FloorShift, const FBox2D& ReferenceBox, const FVector2D& ReferenceShift,
		const FVector2D& MetresPerSourceUnit);
}
