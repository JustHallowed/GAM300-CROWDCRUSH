#pragma once

#include "CoreMinimal.h"
#include "DxfSource.h"

/** What SiteImport::ResolveEscalators left out, guessed or settled across a gap, for the user to hear about. */
struct SITEIMPORT_API FEscalatorResolveCounts {
	/** Escalators drawn on two floors' plans (the same flight): the higher floor's left out */
	int32 CopiesLeftOut = 0;

	/** Outlines lying mostly inside another escalator's on the same floor (a step band drawn inside it): left out */
	int32 InnerOutlinesLeftOut = 0;

	/** Escalators whose ends didn't tell which is the top: placed going up from their first end (FDxfObject::bDirectionUnknown) */
	int32 DirectionGuesses = 0;

	/**
	 * Per escalator settled across a gap (a floor its landing only comes near, looked for along it up to
	 * EscalatorLandingProbeMetres: the floors' shifts don't quite line up; FDxfObject::SettledGapMetres), the slab that
	 * settled it: an index into ResolveEscalators' Slabs, as they were then (before any well is cut out of them)
	 */
	TArray<int32> GapSlabIndices;

	/** The largest of those gaps (metres, from the landing's middle) */
	double MaxGapMetres = 0.0;
};

/** Slabs with escalator wells cut out of them (SiteImport::CutEscalatorWells). */
struct SITEIMPORT_API FEscalatorWellsResult {
	/** The slabs: those no well crosses as they were, the others as the pieces left round their wells (in the slabs' order) */
	TArray<FWallBox> Slabs;

	/** Per slab of Slabs: the index into the given slabs of the one it is, or was cut from */
	TArray<int32> SourceSlabIndices;

	/** Escalators whose well cut at least one slab, and slabs cut */
	int32 WellsCut = 0;
	int32 SlabsCut = 0;

	/** The pieces would have been more than MaxSlabs: Slabs is incomplete */
	bool bTooMany = false;
};

/** Where a settled escalator's actor stands (ACrowdEscalator: its pivot at its foot, the bottom of its ramp). */
struct SITEIMPORT_API FEscalatorPlacement {
	/** The end of its foot landing inside its outline (metres, world) */
	FVector FootMetres = FVector::ZeroVector;

	/** Its length less both landings (metres): the actor's X scale */
	double RunMetres = 0.0;
};

namespace SiteImport {
	/** The area (square metres) of a box's footprint, and of the part two boxes' footprints share (stairs and escalators drawn twice) */
	SITEIMPORT_API double GetFootprintArea(const FWallBox& Box);
	SITEIMPORT_API double GetFootprintOverlapArea(const FWallBox& A, const FWallBox& B);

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

	/**
	 * How far (metres) past each landing's middle, along the escalator outwards, the floor its landing should meet is
	 * looked for when its ends meet nothing that settles it within EscalatorSlabReachMetres (a floor shifted a little off
	 * its escalators). With the reach, a floor up to 1.75 m from the landing's middle is found: 1.25 m past its end.
	 */
	constexpr double EscalatorLandingProbeMetres = 1.5;

	/** How much wider (metres, each side) an escalator's well is than its walkway: its side walls stand just outside it. */
	constexpr double EscalatorWellSideMetres = 0.1;

	/** How far (metres) above an escalator's top a slab over its run still cuts its well: it would leave no headroom. */
	constexpr double EscalatorHeadroomMetres = 2.5;

	/**
	 * How much wider (metres, each side) a well's bounds on a slab's axes may be than the well for it to be cut as those
	 * bounds, a rectangle on the slab's axes (turned up to about 2 degrees for an 8 m run). Drawings' escalators are often a degree off.
	 */
	constexpr double MaxWellOvercutMetres = 0.15;

	/** Cells (metres) of the grid a well turned further from its slab is cut on, round the well only: its edge comes out stepped by this. */
	constexpr double TurnedWellCellMetres = 0.2;

	/**
	 * Pieces of a cut slab narrower than this (metres) are dropped: slivers beside a well or where it ends, no room to
	 * stand. Less than TurnedWellCellMetres, so a turned well's cells stay.
	 */
	constexpr double MinWellPieceMetres = 0.15;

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
	 * - Kept but not settled so: the same again with each end's landing looked at along the escalator outwards, up to
	 *   EscalatorLandingProbeMetres past its middle (not round it, so a floor beside the run doesn't count). One settled so
	 *   gets SettledGapMetres (how far its landing's middle is from the floor that settled it) when that's over
	 *   EscalatorSlabReachMetres, and is counted (GapSlabIndices). Never moved. Copies are left out before this look.
	 * - The rest (nothing settles it): bDirectionUnknown, up from its first end (both ends higher: to the end with the
	 *   lower surface), to the next floor above F (FloorHeights) or by TopFloorRise on the top floor.
	 * Then each escalator's Box: its X from its foot to its top, BottomCentre.Z its foot's height, Size.Z its rise.
	 */
	SITEIMPORT_API FEscalatorResolveCounts ResolveEscalators(TArray<FDxfObject>& Objects, TArray<int32>& ObjectAreaIndices, TConstArrayView<FWallBox> Slabs,
		TConstArrayView<double> FloorHeights, double TopFloorRise);

	/**
	 * Cuts each escalator's well (of Objects, after ResolveEscalators; the rest are left alone) out of the slabs over it.
	 * The well is its run (its outline less both landings and EscalatorSlabReachMetres more at each end: a landing's slab
	 * drawn a few cm over the run isn't cut; at least MinEscalatorRunMetres) EscalatorWellSideMetres wider each side, so
	 * it's the same whichever end is the top; the top landing stays laid over its floor's edge. It cuts each slab whose top
	 * is more than MinEscalatorRiseMetres above the escalator's foot and at most EscalatorHeadroomMetres above its top, and
	 * whose footprint it crosses. A slab is cut in its own frame: a well turned so little from it that its bounds there are
	 * at most MaxWellOvercutMetres wider each side as those bounds, in bands round them; one turned further as the cells
	 * (TurnedWellCellMetres) round it that aren't in it (none in it: not cut). Pieces of a cut slab under MinWellPieceMetres
	 * across are dropped. At most MaxSlabs slabs in all (bTooMany).
	 */
	SITEIMPORT_API FEscalatorWellsResult CutEscalatorWells(TConstArrayView<FWallBox> Slabs, TConstArrayView<FDxfObject> Objects, int32 MaxSlabs);

	/** Where a settled escalator (Outline: its Box after ResolveEscalators) is placed as the layout editor's escalator. */
	SITEIMPORT_API FEscalatorPlacement GetEscalatorPlacement(const FWallBox& Outline);
}
