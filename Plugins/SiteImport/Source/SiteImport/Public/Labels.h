#pragma once

#include "CoreMinimal.h"
#include "FloorplanImage.h"

struct FDxfDrawing;
struct FDxfSettings;

/**
 * A spawner or waypoint a drawing's Labels layers mark (SiteImport::BuildLabelPointsFromDxf): a text, "SPAWN <name>" for a
 * spawner and any other for a waypoint, standing on its mark beside it (a small cross or circle), a spawner on the
 * rectangle beside it (its spawn area). Not the preview's captions (FSiteImportPreviewLabel): those are only text.
 */
struct SITEIMPORT_API FDxfLabelPoint {
	/** The name steps find it by; empty ("SPAWN" alone): it gets the first free automatic one */
	FString Name;

	bool bSpawner = false;

	/** Where it stands: metres about the drawing's origin on world axes, as a wall's BottomCentre (Z 0: the caller lifts it to its floor) */
	FVector Location = FVector::ZeroVector;

	/** Which way it faces (degrees, world): a spawner's spawn area's, else 0 */
	double Yaw = 0.0;

	/**
	 * A spawner standing on its rectangle: its spawn area's length (along Yaw) and width, metres, at most
	 * SiteImport::MaxSpawnAreaMetres. Zero otherwise (the spawner type's own)
	 */
	FVector2D SpawnArea = FVector2D::ZeroVector;

	/** Its rectangle was longer than SiteImport::MaxSpawnAreaMetres: its spawn area was cut to it (the preview and Generate say so) */
	bool bSpawnAreaCut = false;

	/** For the tests and the log: it stands on a mark (cross, circle) beside its text, not on the text itself */
	bool bOnMark = false;

	/** For the tests and the log: its text, an index into FDxfDrawing::Texts */
	int32 TextIndex = INDEX_NONE;

	bool HasSpawnArea() const { return SpawnArea.X > 0.0 && SpawnArea.Y > 0.0; }
};

/** What BuildLabelPointsFromDxf found. */
struct SITEIMPORT_API FDxfLabelPointsResult {
	TArray<FDxfLabelPoint> Points;

	/** Texts left out as a view's title (the name of the area round them, with no mark beside them) */
	int32 TitlesLeftOut = 0;

	/** More than MaxPoints: building stopped there, and Points is incomplete */
	bool bTooMany = false;
};

namespace SiteImport {
	/** How far (metres) a label's mark or a spawner's rectangle may lie from its text. */
	constexpr double LabelReachMetres = 2.0;

	/** A cross (its lines) or closed shape this small (metres, its longer side) on a Labels layer is a mark; a larger rectangle a spawn area. */
	constexpr double MaxLabelMarkMetres = 1.0;

	/**
	 * A spawn area's longest side (metres): the layout editor's (ASpawnerWaypoint::MaxSpawnAreaSize;
	 * CrowdCrush.SiteImport.Contracts checks they agree).
	 */
	constexpr double MaxSpawnAreaMetres = 50.0;

	/** Most spawners and waypoints one floor may make (BuildLabelPointsFromDxf): more refuses the Generate (a layer of notes has the Labels role). */
	constexpr int32 MaxLabelPointsPerFloor = 2000;

	/** How far past a slab's edge (metres) a label point still stands on it (GetStandingHeight): one drawn on the edge line. */
	constexpr double LabelSlabMarginMetres = 0.05;

	/**
	 * A label's text as a name: words separated by single spaces (line breaks too), "SPAWN <name>" (SPAWN, or SPAWN:, as
	 * its first word, case ignored) a spawner named by the rest. False for a text with no words.
	 */
	SITEIMPORT_API bool ParseLabelText(const FString& Text, FString& OutName, bool& bOutSpawner);

	/**
	 * The spawners and waypoints the texts on Labels layers (GetLayerRole) mark: each text on this floor (IsOnFloor of its
	 * insertion point, drawing units; without it, in Settings.KeepArea), but not one of SkippedTextIndices (escalators' UP /
	 * DN texts: FDxfObjectsResult::DirectionTextIndices).
	 * - A spawner stands on a rectangle on a Labels layer, larger than MaxLabelMarkMetres, within LabelReachMetres of its
	 *   text: its spawn area, its yaw and length along the rectangle's longer side.
	 * - Any label without one stands on a mark within that reach: a cross (two lines on a Labels layer, each at most
	 *   MaxLabelMarkMetres long, crossing in the middle half of both) or a closed shape at most that big (a circle).
	 * - Each mark and rectangle is one label's, paired at the least distance in all (MatchByLeastCostInGroups): a label is
	 *   often nearer its neighbour's mark than its own. Distances are from the text's box: its height high, about 0.6 of it
	 *   a letter, up and along its way from its insertion point, as a TEXT's lower-left corner (an MTEXT's insertion point
	 *   follows its attachment, top-left by default, and a justified TEXT's its alignment: neither is read, so their boxes
	 *   are a little off).
	 * - Without one: at the text's insertion point.
	 * - A waypoint with no mark whose text is the name of an area whose box holds it (a view's title) is left out
	 *   (TitlesLeftOut).
	 * Placed as walls are (origin, units, world axes), at Z 0. Stops over MaxPoints (bTooMany).
	 */
	SITEIMPORT_API FDxfLabelPointsResult BuildLabelPointsFromDxf(const FDxfDrawing& Drawing, const FDxfSettings& Settings,
		TFunction<bool(const FVector2D& Position)> IsOnFloor = nullptr, TConstArrayView<int32> SkippedTextIndices = TConstArrayView<int32>(),
		int32 MaxPoints = MaxLabelPointsPerFloor);

	/**
	 * The names two or more label points of one kind share ("Door" for two waypoints; a spawner and a waypoint may share
	 * one: they're found apart), case ignored, each once, in the order first met. Unnamed ones aren't counted.
	 */
	SITEIMPORT_API TArray<FString> FindDuplicateLabelNames(TConstArrayView<FDxfLabelPoint> Points);

	/**
	 * What a point on a floor (world metres) stands on: the top of that floor's slab under it (Slabs with SlabAreaIndices
	 * AreaIndex, LabelSlabMarginMetres round their edges counting) nearest the floor's height (a landing at its own level
	 * when only it is there), or FloorHeight without one.
	 */
	SITEIMPORT_API double GetStandingHeight(TConstArrayView<FWallBox> Slabs, TConstArrayView<int32> SlabAreaIndices, const FVector2D& Point,
		int32 AreaIndex, double FloorHeight);
}
