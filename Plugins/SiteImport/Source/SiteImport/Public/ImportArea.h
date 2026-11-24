#pragma once

#include "CoreMinimal.h"
#include "ImportArea.generated.h"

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
 * sections side by side; one top area is imported at a time (FDxfSettings::ImportArea).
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

	bool operator==(const FImportArea& Other) const;
};

namespace SiteImport {
	/** The same box, or both not valid (FBox2D's == ignores bIsValid). */
	SITEIMPORT_API bool IsSameBox(const FBox2D& A, const FBox2D& B);

	/** Most areas one floorplan may have: more is a mistake (or a damaged file), not a station. */
	constexpr int32 MaxImportAreas = 64;

	/**
	 * Makes a floorplan's areas safe to use, and its keep area follow them: areas that aren't areas (SiteImport::IsUsableArea)
	 * are dropped, boxes cut to Bounds if it's valid (a picture's (0, 0) - (1, 1)), at most MaxImportAreas; ImportArea
	 * becomes a top area (the first one if it wasn't one, INDEX_NONE if there's none). With areas, KeepArea is the
	 * import area's box (not valid without one). Without areas, KeepArea is left as it is (a keep area from an older
	 * build, or none).
	 */
	SITEIMPORT_API void SanitizeImportAreas(TArray<FImportArea>& Areas, int32& ImportArea, FBox2D& KeepArea, const FBox2D& Bounds = FBox2D(ForceInit));

	/** True if areas are marked but none of them is a top view: there's nothing to make walls from. */
	SITEIMPORT_API bool HasAreasButNoTop(const TArray<FImportArea>& Areas, int32 ImportArea);

	/** "Top view" / "Side view" */
	SITEIMPORT_API const TCHAR* GetAreaKindName(EImportAreaKind Kind);

	/** What messages call the keep area: "import area" when areas are marked (it's the import area), else "keep area". */
	SITEIMPORT_API const TCHAR* GetKeepAreaName(const TArray<FImportArea>& Areas);
}
