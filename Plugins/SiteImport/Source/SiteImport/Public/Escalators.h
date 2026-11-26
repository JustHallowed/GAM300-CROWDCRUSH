#pragma once

#include "CoreMinimal.h"
#include "DxfSource.h"

/** What SiteImport::ResolveEscalators left out or guessed, for the user to hear about. */
struct SITEIMPORT_API FEscalatorResolveCounts {
	/** Escalators drawn on two floors' plans (the same flight): the higher floor's left out */
	int32 CopiesLeftOut = 0;

	/** Outlines lying mostly inside another escalator's on the same floor (a step band drawn inside it): left out */
	int32 InnerOutlinesLeftOut = 0;

	/** Escalators whose ends didn't tell which is the top: placed going up from their first end (FDxfObject::bDirectionUnknown) */
	int32 DirectionGuesses = 0;
};

/** Where a settled escalator's actor stands (ACrowdEscalator: its pivot at its foot, the bottom of its ramp). */
struct SITEIMPORT_API FEscalatorPlacement {
	/** The end of its foot landing inside its outline (metres, world) */
	FVector FootMetres = FVector::ZeroVector;

	/** Its length less both landings (metres): the actor's X scale */
	double RunMetres = 0.0;
};

namespace SiteImport {
	/**
	 * How long each landing at an escalator's ends is (metres), in its outline: the escalator's own
	 * (ACrowdEscalator::LandingLength; CrowdCrush.SiteImport.Contracts checks they agree).
	 */
	constexpr double EscalatorLandingMetres = 1.0;

	/** The shortest run (metres) an escalator's outline must leave between its landings: shorter isn't one. */
	constexpr double MinEscalatorRunMetres = 0.5;

	/** How far (metres) from an escalator's outline a text saying UP or DN may be to tell which way it runs. */
	constexpr double EscalatorTextReachMetres = 2.0;

	/** How far (metres) a surface must be above or below an escalator's floor to be another floor at one of its ends. */
	constexpr double MinEscalatorRiseMetres = 0.5;

	/** How far (metres) round a slab's footprint an escalator's end may lie and still meet it (the top landing lies over its edge). */
	constexpr double EscalatorSlabReachMetres = 0.25;

	/**
	 * How far (metres) past each landing, on the run, an escalator's surfaces are looked at too: the upper floor's edge is
	 * where its landing meets that floor and the run beside it doesn't (its opening).
	 */
	constexpr double EscalatorRunSampleMetres = 0.5;

	/** How much of the smaller of two escalators' outlines (a fraction) must overlap the other's for them to be one escalator. */
	constexpr double EscalatorCopyOverlap = 0.5;

	/**
	 * Settles every escalator among Objects (the rest are left alone) once all floors are built, on world axes (metres;
	 * FDxfObject::Box as BuildObjectsFromDxf makes it, at its floor: BottomCentre.Z its floor's height F). The surfaces at
	 * a point are every slab of Slabs (any floor's) whose footprint, grown by EscalatorSlabReachMetres, holds it (its top),
	 * and the level's floor at 0 m everywhere (not for a floor below it). At each end: the middle of its landing, and the
	 * run EscalatorRunSampleMetres past the landing.
	 * - Up: one end's landing meets a surface more than MinEscalatorRiseMetres above F (or both do, and only one of them
	 *   is the edge of that floor: the run beside it doesn't meet it): that's its top, up to the lowest such surface.
	 * - Down, drawn on the upper plan: on a raised floor, no end meets a higher surface, one end meets a surface at F (its
	 *   own floor's slab) and the other doesn't (its well): it goes down from F to the highest surface below F there.
	 * - Left out (from Objects and ObjectAreaIndices alike): of two escalators of different floors (ObjectAreaIndices)
	 *   whose outlines overlap by more than EscalatorCopyOverlap, the higher floor's when it's the same flight (it was
	 *   guessed, goes down to the other's floor, or has the same foot and top within MinEscalatorRiseMetres; a flight
	 *   going on up from that floor stays); of two on the same floor, the smaller. A copy's UP / DN label is kept on the
	 *   escalator kept, if that had none.
	 * - The rest (nothing settles it): bDirectionUnknown, up from its first end (both ends higher: to the end with the
	 *   lower surface), to the next floor above F (FloorHeights) or by TopFloorRise on the top floor.
	 * Then each escalator's Box: its X from its foot to its top, BottomCentre.Z its foot's height, Size.Z its rise.
	 */
	SITEIMPORT_API FEscalatorResolveCounts ResolveEscalators(TArray<FDxfObject>& Objects, TArray<int32>& ObjectAreaIndices, TConstArrayView<FWallBox> Slabs,
		TConstArrayView<double> FloorHeights, double TopFloorRise);

	/** Where a settled escalator (Outline: its Box after ResolveEscalators) is placed as the layout editor's escalator. */
	SITEIMPORT_API FEscalatorPlacement GetEscalatorPlacement(const FWallBox& Outline);
}
