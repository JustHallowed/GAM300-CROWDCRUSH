#pragma once

#include "CoreMinimal.h"
#include "ImportArea.generated.h"

struct FWallBox;

/** What an area the user marked on a floorplan shows. */
UENUM()
enum class EImportAreaKind : uint8 {
	/** A plan seen from above: its walls can be made */
	Top,
	/** A section or elevation: never made into walls (its floor lines give heights) */
	Side,
};

/**
 * Which way of a plan a side area (a section) runs along, left to right in the section: the plan's right (drawing +X),
 * left, up (+Y) or down. Auto: found from the Floors shapes and the section's levels (SiteImport::FitSectionDirection).
 * Saved by name: add new values at the end, and to SiteImport::AllSectionDirections.
 */
UENUM()
enum class ESectionDirection : uint8 {
	Auto,
	Right,
	Left,
	Up,
	Down,
};

namespace SiteImport {
	/** The directions a section can run along (Auto isn't one), in the order a tie is settled (SiteImport::FitSectionDirection) and the panel lists them. */
	inline constexpr ESectionDirection AllSectionDirections[] = { ESectionDirection::Right, ESectionDirection::Left, ESectionDirection::Up, ESectionDirection::Down };
}

/**
 * A floor's height picked on a side area (a section): one of its horizontal lines, by where it's drawn (the drawing's Y, in
 * its units, up). Its height comes from how far it's drawn from the side area's datum (SiteImport::GetSectionLevelHeight).
 */
USTRUCT()
struct SITEIMPORT_API FSectionLevel {
	GENERATED_BODY()

	UPROPERTY()
	double Y = 0.0;

	bool operator==(const FSectionLevel& Other) const = default;
};

/** Which section level a top area takes its height from: a side area (index into the areas) and its level (into its SectionLevels). */
USTRUCT()
struct SITEIMPORT_API FSectionLevelLink {
	GENERATED_BODY()

	UPROPERTY()
	int32 SideAreaIndex = INDEX_NONE;

	UPROPERTY()
	int32 LevelIndex = INDEX_NONE;

	bool IsSet() const { return SideAreaIndex != INDEX_NONE; }

	bool operator==(const FSectionLevelLink& Other) const = default;
};

/**
 * An area of a floorplan marked by the user (or accepted from SiteImport::FindDxfViews), in the floorplan's own
 * coordinates: a picture's fractions (X right, Y down), a drawing's units. A drawing often holds several plans and
 * sections side by side. Every top area is a floor (SiteImport::GetFloorAreaIndices): its walls are made at its FloorHeight,
 * moved by its Shift; the import area (FDxfSettings::ImportArea) is the main floor, which places the drawing on the floor.
 * A side area's section levels can give the floors their heights (HeightFrom, SiteImport::ApplySectionLevelHeights).
 */
USTRUCT()
struct SITEIMPORT_API FImportArea {
	GENERATED_BODY()

	UPROPERTY()
	FString Name;

	UPROPERTY()
	FBox2D Box = FBox2D(ForceInit);

	UPROPERTY()
	EImportAreaKind Kind = EImportAreaKind::Top;

	/** A top area's floor: the height of its walking surface above 0 m (the world's floor), in metres */
	UPROPERTY()
	double FloorHeight = 0.0;

	/**
	 * Where a top area's plan really is from where it's drawn, in metres along the floorplan's own right (X) and up (Y):
	 * plans drawn side by side are moved onto each other (a plan drawn 40 m right of its place: (-40, 0))
	 */
	UPROPERTY()
	FVector2D Shift = FVector2D::ZeroVector;

	/** A side area's section levels, picked on its lines (SiteImport::SnapToSectionLine), at most SiteImport::MaxSectionLevels */
	UPROPERTY()
	TArray<FSectionLevel> SectionLevels;

	/** A side area's section level that is DatumHeight (metres) above 0 m: the others are as far from it as drawn */
	UPROPERTY()
	int32 DatumLevelIndex = 0;

	UPROPERTY()
	double DatumHeight = 0.0;

	/** Which way of the plans a side area runs along (Auto: found by itself), to match Floors shapes to its levels */
	UPROPERTY()
	ESectionDirection SectionDirection = ESectionDirection::Auto;

	/**
	 * A top area's height from a section level. Not set: typed, FloorHeight as it is. Set, FloorHeight is worked out again
	 * whenever the settings change (SiteImport::ApplySectionLevelHeights)
	 */
	UPROPERTY()
	FSectionLevelLink HeightFrom;

	bool IsHeightFromLevel() const { return HeightFrom.IsSet(); }

	/** Typed from now on, at the height it has */
	void UnlinkFromLevel() { HeightFrom = FSectionLevelLink(); }

	bool operator==(const FImportArea& Other) const;
};

namespace SiteImport {
	/** The same box, or both not valid (FBox2D's == ignores bIsValid). */
	SITEIMPORT_API bool IsSameBox(const FBox2D& A, const FBox2D& B);

	/** Most areas one floorplan may have: more is a mistake (or a damaged file), not a station. */
	constexpr int32 MaxImportAreas = 64;

	/** Most a floor's height (up or down) and shift may be, in metres: more is a typing mistake. */
	constexpr double MaxFloorHeightMetres = 500.0;
	constexpr double MaxFloorShiftMetres = 2000.0;

	/** A floor lower or higher than this (metres) stands on a slab of its own; nearer 0 it's on the world's floor. */
	constexpr double MinSlabFloorHeightMetres = 0.05;

	/** Thickness of a slab made under a floor (metres): the layout editor's Floor's own. */
	constexpr double SlabThicknessMetres = 0.2;

	/** Most section levels one side area may have: a station has a handful of storeys. */
	constexpr int32 MaxSectionLevels = 32;

	/** Two section levels of a side area closer than this (metres) are one. */
	constexpr double SameSectionLevelMetres = 0.01;

	/** Two heights closer than this (metres) are the same: a slab at its floor's height, a level at another floor's. */
	constexpr double SameHeightMetres = 0.01;

	/**
	 * Makes a floorplan's areas safe to use, and its keep area follow them: areas that aren't areas (SiteImport::IsUsableArea)
	 * are dropped, boxes cut to Bounds if it's valid (a picture's (0, 0) - (1, 1)), at most MaxImportAreas; ImportArea
	 * becomes a top area (the first one if it wasn't one, INDEX_NONE if there's none). With areas, KeepArea is the
	 * import area's box (not valid without one). Without areas, KeepArea is left as it is (a keep area from an older
	 * build, or none). Floor heights, datum heights and shifts that aren't numbers become 0, others are clamped to
	 * MaxFloorHeightMetres and MaxFloorShiftMetres, an unknown section direction Auto. Section levels that aren't numbers are dropped, at most MaxSectionLevels
	 * kept, the datum made one of them; floors' links to section levels follow the areas and levels kept, and a link to
	 * anything else (an area dropped or not a side view, a level not there, from an area that isn't a top view) is undone,
	 * leaving its height.
	 */
	SITEIMPORT_API void SanitizeImportAreas(TArray<FImportArea>& Areas, int32& ImportArea, FBox2D& KeepArea, const FBox2D& Bounds = FBox2D(ForceInit));

	/**
	 * Removes an area, keeping ImportArea and the floors' links to section levels on the areas that stay (a floor whose
	 * height came from this area keeps its height, typed from then on).
	 */
	SITEIMPORT_API void RemoveImportArea(TArray<FImportArea>& Areas, int32 Index, int32& ImportArea);

	/**
	 * Adds a section level drawn at Y (drawing units) to a side area. Its first is its datum, at 0 m. Returns its index, or
	 * INDEX_NONE, changing nothing: not a side area, Y not a number, one within SameSectionLevelMetres there already
	 * (MetresPerUnit: the drawing's), or MaxSectionLevels of them.
	 */
	SITEIMPORT_API int32 AddSectionLevel(FImportArea& Side, double Y, double MetresPerUnit);

	/**
	 * Removes a side area's section level, keeping its datum and the floors linked to its other levels (a floor linked to
	 * this one keeps its height, typed from then on). The datum removed: the first level left is the datum, at the height
	 * it had (MetresPerUnit: the drawing's), so no other level moves.
	 */
	SITEIMPORT_API void RemoveSectionLevel(TArray<FImportArea>& Areas, int32 SideAreaIndex, int32 LevelIndex, double MetresPerUnit);

	/**
	 * How high (metres above 0 m) a line of a side area drawn at Y (drawing units) is: its datum level's height
	 * (DatumHeight) plus how far above that level it's drawn (times MetresPerUnit); 0 m without levels (the first picked is
	 * the datum at 0 m).
	 */
	SITEIMPORT_API double GetSectionHeightAtY(const FImportArea& Side, double Y, double MetresPerUnit);

	/** A side area's section level's height above 0 m, in metres (GetSectionHeightAtY); 0 for a level that isn't there. */
	SITEIMPORT_API double GetSectionLevelHeight(const FImportArea& Side, int32 LevelIndex, double MetresPerUnit);

	/**
	 * Gives every top area whose height is from a section level (sanitised: SanitizeImportAreas) that level's height,
	 * clamped to MaxFloorHeightMetres. Called whenever a drawing's settings change, so the units or the datum moving moves them.
	 */
	SITEIMPORT_API void ApplySectionLevelHeights(TArray<FImportArea>& Areas, double MetresPerUnit);

	/** True if areas are marked but none of them is a top view: there's nothing to make walls from. */
	SITEIMPORT_API bool HasAreasButNoTop(const TArray<FImportArea>& Areas, int32 ImportArea);

	/** "Auto", "Right", "Left", "Up", "Down" */
	SITEIMPORT_API const TCHAR* GetSectionDirectionName(ESectionDirection Direction);

	/** "Top view" / "Side view" */
	SITEIMPORT_API const TCHAR* GetAreaKindName(EImportAreaKind Kind);

	/** What messages call the keep area: "import area" when areas are marked (it's the import area), else "keep area". */
	SITEIMPORT_API const TCHAR* GetKeepAreaName(const TArray<FImportArea>& Areas);

	/**
	 * The floors of a floorplan: the indices into Areas of its top areas, in order. Empty when it has no areas (the whole
	 * floorplan is one floor at 0 m) or only side views.
	 */
	SITEIMPORT_API TArray<int32> GetFloorAreaIndices(const TArray<FImportArea>& Areas);

	/** Index is one of the floorplan's floors: a top area (GetFloorAreaIndices). */
	SITEIMPORT_API bool IsFloorArea(const TArray<FImportArea>& Areas, int32 Index);

	/**
	 * The floor a point (the floorplan's own coordinates) is on: the first top area whose box holds it, or INDEX_NONE. A
	 * shape's or object's floor (FindShapeFloor, the objects of BuildObjectsFromDxf), so overlapping areas don't both take it.
	 */
	SITEIMPORT_API int32 FindFloorAt(const FVector2D& Point, const TArray<FImportArea>& Areas);

	/**
	 * Where a floor is from where its plan is drawn, in metres on world axes: its Shift (the floorplan's right is the world
	 * +Y, its up the world +X, as walls are made) and its FloorHeight. Zero for a side view.
	 */
	SITEIMPORT_API FVector GetFloorOffsetMetres(const FImportArea& Floor);

	/** The shift (metres, the floorplan's right and up: FImportArea::Shift) that moves a floor by WorldOffset (metres, world X and Y): GetFloorOffsetMetres the other way. */
	SITEIMPORT_API FVector2D GetShiftForWorldOffset(const FVector2D& WorldOffset);

	/**
	 * How tall a pillar on a floor stands (metres): up to the underside of the slab of the next floor above it (the lowest
	 * top area more than SameHeightMetres higher, less SlabThicknessMetres), or TopFloorPillarHeight on the top floor (and for
	 * AreaIndex INDEX_NONE: no areas). At least 0.05 m.
	 */
	SITEIMPORT_API double GetPillarHeight(const TArray<FImportArea>& Areas, int32 AreaIndex, double TopFloorPillarHeight);

	/** Moves a wall (or slab) made from a floor's plan to where the floor is (GetFloorOffsetMetres). */
	SITEIMPORT_API void FloorToWorld(FWallBox& Wall, const FImportArea& Floor);

	/** "6 m", "-3.5 m": a floor's height as the panel and messages show it (to the centimetre, no trailing zeros). */
	SITEIMPORT_API FString FormatFloorHeight(double Metres);
}
