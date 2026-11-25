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
 * An area of a floorplan marked by the user (or accepted from SiteImport::FindDxfViews), in the floorplan's own
 * coordinates: a picture's fractions (X right, Y down), a drawing's units. A drawing often holds several plans and
 * sections side by side. Every top area is a floor (SiteImport::GetFloorAreaIndices): its walls are made at its FloorHeight,
 * moved by its Shift; the import area (FDxfSettings::ImportArea) is the main floor, which places the drawing on the floor.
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

	/** A top area's floor: the height of its walking surface above the level's floor, in metres */
	UPROPERTY()
	double FloorHeight = 0.0;

	/**
	 * Where a top area's plan really is from where it's drawn, in metres along the floorplan's own right (X) and up (Y):
	 * plans drawn side by side are moved onto each other (a plan drawn 40 m right of its place: (-40, 0))
	 */
	UPROPERTY()
	FVector2D Shift = FVector2D::ZeroVector;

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

	/** A floor lower or higher than this (metres) stands on a slab of its own; nearer 0 it's on the level's floor. */
	constexpr double MinSlabFloorHeightMetres = 0.05;

	/** Thickness of a slab made under a floor (metres): the layout editor's Floor's own. */
	constexpr double SlabThicknessMetres = 0.2;

	/**
	 * Makes a floorplan's areas safe to use, and its keep area follow them: areas that aren't areas (SiteImport::IsUsableArea)
	 * are dropped, boxes cut to Bounds if it's valid (a picture's (0, 0) - (1, 1)), at most MaxImportAreas; ImportArea
	 * becomes a top area (the first one if it wasn't one, INDEX_NONE if there's none). With areas, KeepArea is the
	 * import area's box (not valid without one). Without areas, KeepArea is left as it is (a keep area from an older
	 * build, or none). Floor heights and shifts that aren't numbers become 0, others are clamped to MaxFloorHeightMetres
	 * and MaxFloorShiftMetres.
	 */
	SITEIMPORT_API void SanitizeImportAreas(TArray<FImportArea>& Areas, int32& ImportArea, FBox2D& KeepArea, const FBox2D& Bounds = FBox2D(ForceInit));

	/** True if areas are marked but none of them is a top view: there's nothing to make walls from. */
	SITEIMPORT_API bool HasAreasButNoTop(const TArray<FImportArea>& Areas, int32 ImportArea);

	/** "Top view" / "Side view" */
	SITEIMPORT_API const TCHAR* GetAreaKindName(EImportAreaKind Kind);

	/** What messages call the keep area: "import area" when areas are marked (it's the import area), else "keep area". */
	SITEIMPORT_API const TCHAR* GetKeepAreaName(const TArray<FImportArea>& Areas);

	/**
	 * The floors of a floorplan: the indices into Areas of its top areas, in order. Empty when it has no areas (the whole
	 * floorplan is one floor at 0 m) or only side views.
	 */
	SITEIMPORT_API TArray<int32> GetFloorAreaIndices(const TArray<FImportArea>& Areas);

	/**
	 * Where a floor is from where its plan is drawn, in metres on world axes: its Shift (the floorplan's right is the world
	 * +Y, its up the world +X, as walls are made) and its FloorHeight. Zero for a side view.
	 */
	SITEIMPORT_API FVector GetFloorOffsetMetres(const FImportArea& Floor);

	/** Moves a wall (or slab) made from a floor's plan to where the floor is (GetFloorOffsetMetres). */
	SITEIMPORT_API void FloorToWorld(FWallBox& Wall, const FImportArea& Floor);

	/** "6 m", "-3.5 m": a floor's height as the panel and messages show it (to the centimetre, no trailing zeros). */
	SITEIMPORT_API FString FormatFloorHeight(double Metres);
}
