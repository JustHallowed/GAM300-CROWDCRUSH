#pragma once

#include "CoreMinimal.h"
#include "DxfSource.h"

/** Where a settled stair's tilted slab goes (SiteImport::GetStairPlacement): a Box turned about its width, as the team builds stairs. */
struct SITEIMPORT_API FStairPlacement {
	/** The slab's middle (metres, world): its top face runs from the stair's foot to its top */
	FVector CentreMetres = FVector::ZeroVector;

	/** Its length along its slope, its width, its thickness (metres) */
	FVector SizeMetres = FVector::ZeroVector;

	/** How steep it is (degrees, up towards its own X: the stair's Box.Yaw) */
	double PitchDegrees = 0.0;
};

/** What SiteImport::ResolveStairs left out, laid flat or wasn't sure of, for the user to hear about. */
struct SITEIMPORT_API FStairResolveCounts {
	/** Stairs whose ends meet no floor or landing higher than the other's: laid flat at their floor's height (FDxfObject::bDirectionUnknown) */
	int32 LeftFlat = 0;

	/**
	 * Stairs settled though a floor higher than their top covers their foot end and run (an upper floor drawn without the
	 * stair's opening): they may run the other way (FDxfObject::bDirectionUnknown, still sloped)
	 */
	int32 DirectionUncertain = 0;

	/** The same flight drawn on two floors' plans: the higher floor's left out */
	int32 CopiesLeftOut = 0;

	/** Outlines lying mostly inside another stair's on the same floor (treads, a landing drawn inside the flight): left out */
	int32 InnerOutlinesLeftOut = 0;
};

namespace SiteImport {
	/** How thick a stair's slab is (metres): the team's stairs are 10 cm Boxes. */
	constexpr double StairSlabThicknessMetres = 0.1;

	/** How far (metres) round a slab's footprint a stair's end may lie and still meet it (its top lies on the landing's edge). */
	constexpr double StairSlabReachMetres = 0.25;

	/** How far (metres) from each end, along the stair, its run is looked at: a floor the stair arrives at meets its end, not its run. */
	constexpr double StairRunSampleMetres = 0.5;

	/** How far (metres) a surface must be above the other end's to be the top of a stair (less: a step, not a flight). */
	constexpr double MinStairRiseMetres = 0.5;

	/**
	 * The steepest a stair may be (degrees). A floor's edge that would make it steeper isn't its top (the void's edge of
	 * the floor above over a flight to a landing): agents can't walk the navmesh up a slope much steeper (Recast's 44).
	 */
	constexpr double MaxStairPitchDegrees = 40.0;

	/** A stair's outline must be at least this long (metres) along its longer side, and this wide along its shorter (a tread is narrower). */
	constexpr double MinStairRunMetres = 1.0;
	constexpr double MinStairWidthMetres = 0.6;

	/** How much of the smaller of two stairs' outlines (a fraction) must overlap the other's for them to be the same stair. */
	constexpr double StairCopyOverlap = 0.5;

	/**
	 * Settles every stair among Objects (Role Stairs; the rest are left alone) once all floors are built, on world axes
	 * (metres; FDxfObject::Box as BuildObjectsFromDxf makes it: its X along its longer side, BottomCentre.Z its floor's
	 * height F). ObjectAreaIndices: each object's floor (its area index), kept in step with Objects.
	 * - Left out first (from Objects and ObjectAreaIndices alike): of two stairs on one floor (or floors at the same height,
	 *   within MinStairRiseMetres) whose outlines overlap by
	 *   more than StairCopyOverlap of the smaller, the smaller (treads drawn inside a flight's outline).
	 * - The surfaces at an end are F and the level's floor at 0 m (not for a floor below it), which a stair stands on, and
	 *   every slab of Slabs (any floor's) whose footprint, grown by StairSlabReachMetres, holds the end (its top).
	 * - Its top is an end where a slab meets it but not its run StairRunSampleMetres in from that end (the floor or landing
	 *   it arrives at: one it stands on, or one passing over it, meets its run too), at most MaxStairPitchDegrees above its
	 *   foot: the highest surface at the other end at least MinStairRiseMetres below the top. The highest such top of
	 *   both ends wins. Neither settles it along its X: the same along its Y (a flight wider than its run).
	 * - Settled, but a surface higher than its top covers its foot end and run: bDirectionUnknown, still sloped.
	 * - Nothing settles it: laid flat at F (Size.Z 0), bDirectionUnknown.
	 * - Then left out: of two stairs of different floors whose outlines overlap so, the higher floor's when it's the same
	 *   flight (the same foot and top within MinStairRiseMetres, or it was laid flat); a flight going on up stays.
	 * Each stair's Box then: X from its foot to its top (Yaw; Size X its run, Y its width), BottomCentre.Z its foot, Size.Z
	 * its rise.
	 */
	SITEIMPORT_API FStairResolveCounts ResolveStairs(TArray<FDxfObject>& Objects, TArray<int32>& ObjectAreaIndices, TConstArrayView<FWallBox> Slabs);

	/**
	 * A settled stair's slab (Box from ResolveStairs): its top face from (its foot, BottomCentre.Z) to (its top, + Size.Z)
	 * along its X, StairSlabThicknessMetres thick under it, as wide as its outline. A flat one lies with its top at its floor's height.
	 */
	SITEIMPORT_API FStairPlacement GetStairPlacement(const FWallBox& Box);
}
