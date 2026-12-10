#pragma once

#include "CoreMinimal.h"

class UWorld;

/**
 * What capture_view draws over its top-down picture on the CPU (no renderer needed for the drawing, so it is tested on a plain pixel
 * buffer): where agents can walk (the navmesh's polygons), lift lobbies, and agents as coloured dots. Collect from a world, then draw.
 */
namespace CaptureOverlay {
	// The tints, as named in capture_view's navmesh_legend and its description: walkable cyan, another nav area amber, lift lobbies white
	inline const FColor WalkableTint{ 0, 200, 255 };
	inline const FColor OtherAreaTint{ 255, 176, 32 };
	inline const FColor LobbyColor{ 255, 255, 255 };
	inline constexpr float TintOpacity = 0.45f;
	inline constexpr int32 LobbyRadiusPixels = 4;

	/** A dot to draw: where (cm) and its colour */
	struct FDot {
		FVector Location = FVector::ZeroVector;
		FColor Color = FColor::White;
	};

	/** Where a top-down picture is in the world (cm): X up the image (top = max X), Y across it (left = min Y) */
	struct FPictureFrame {
		FVector2D Min = FVector2D::ZeroVector;
		FVector2D Max = FVector2D::ZeroVector;
		int32 Width = 0;
		int32 Height = 0;

		// Pixel coordinates (u from the left, v from the top; not rounded) of a world point
		FVector2D ToPixel(const FVector& Point) const {
			return FVector2D((Point.Y - Min.Y) / (Max.Y - Min.Y) * Width, (Max.X - Point.X) / (Max.X - Min.X) * Height);
		}
	};

	/** One navmesh polygon: its corners (cm), its height (its centre's) and whether it is in the default nav area */
	struct FNavPolygon {
		TArray<FVector> Verts;
		double Z = 0.0;
		bool bDefaultArea = true;
	};

	/** The navmesh's polygons that reach into Frame and whose centres are within ZRangeCm ([min, max] cm; unset: all) */
	LAYOUTAGENT_API TArray<FNavPolygon> CollectNavPolygons(UWorld& World, const FPictureFrame& Frame, const TOptional<FVector2D>& ZRangeCm);

	/** Every lift's lobbies (where its link must meet the navmesh) within ZRangeCm */
	LAYOUTAGENT_API TArray<FVector> CollectLiftLobbies(UWorld& World, const TOptional<FVector2D>& ZRangeCm);

	/**
	 * Tints Pixels (Frame.Width x Frame.Height, rows from the top) where Polygons are, each pixel once by the highest polygon over it (so an
	 * upper floor covers a lower one), and draws Lobbies as dots. Polygons with fewer than 3 corners are skipped
	 */
	LAYOUTAGENT_API void DrawNavmesh(TArray<FColor>& Pixels, const FPictureFrame& Frame, TConstArrayView<FNavPolygon> Polygons, TConstArrayView<FVector> Lobbies);

	/**
	 * Lays over Picture the pixels of With that differ from Without (all three the same size) by more than MinChange in a channel: what
	 * something shown in With and not in Without adds (the heatmap in a lit picture, on the flat-colour layout)
	 */
	LAYOUTAGENT_API void LayChangedOver(TArray<FColor>& Picture, const TArray<FColor>& With, const TArray<FColor>& Without, uint8 MinChange);

	/** Draws each dot as a filled circle of radius RadiusPixels round its pixel, later dots over earlier ones */
	LAYOUTAGENT_API void DrawDots(TArray<FColor>& Pixels, const FPictureFrame& Frame, TConstArrayView<FDot> Dots, int32 RadiusPixels);
}
