#pragma once

#include "CoreMinimal.h"
#include "DxfSource.h"
#include "ImportArea.h"

/** A part of a drawing that looks like one view (a plan, a section), suggested for the user to accept as an area. */
struct SITEIMPORT_API FDxfViewGuess {
	/** Round its lines, drawing units */
	FBox2D Box = FBox2D(ForceInit);

	/** Its title ("SECTION A-A'"): see FindDxfViews; empty if none was found */
	FString Title;

	/** From the title's words: a section or elevation is a side view, anything else (or no title) a top view */
	EImportAreaKind Kind = EImportAreaKind::Top;

	int32 NumLines = 0;
};

namespace SiteImport {
	/**
	 * The kind a view's title says it is: SECTION, ELEVATION, SIDE, CROSS or SEC as a whole word is a side view, the rest
	 * a top view. False for a title that isn't a view (LEGEND, KEY, NOTES, NOTE, TITLE): not suggested. Case ignored.
	 */
	SITEIMPORT_API bool GuessAreaKind(const FString& Title, EImportAreaKind& OutKind);

	/**
	 * Groups the drawing's lines (every layer, GetDxfOverviewBounds) into views: lines closer than GapMetres to each other
	 * are one view, overlapping views are merged, and views with under 2 % of the largest's lines (or under 20) dropped.
	 * Each gets a title from the texts under it (within a quarter of its height or 5 m below, whichever is more; texts
	 * inside another view are that one's) and the texts inside it with a view word (PLAN, SECTION, LEGEND, ...): first a
	 * text with a view word, then one under the view, then the taller. Its kind comes from the title (GuessAreaKind; views
	 * whose title says they aren't one are left out). Largest first. Only suggestions: plans that touch come out as one
	 * view, and the user draws the areas.
	 */
	SITEIMPORT_API TArray<FDxfViewGuess> FindDxfViews(const FDxfDrawing& Drawing, double MetresPerUnit, double GapMetres = 3.0);
}
