#include "CaptureOverlay.h"

#include "CrowdLiftActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "NavAreas/NavArea_Default.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"

namespace {
	bool IsInZRange(double Z, const TOptional<FVector2D>& ZRangeCm) {
		return !ZRangeCm || (Z >= ZRangeCm->X && Z <= ZRangeCm->Y);
	}

	void Blend(FColor& Pixel, const FColor& Tint, float Opacity) {
		Pixel.R = uint8(FMath::Lerp(float(Pixel.R), float(Tint.R), Opacity));
		Pixel.G = uint8(FMath::Lerp(float(Pixel.G), float(Tint.G), Opacity));
		Pixel.B = uint8(FMath::Lerp(float(Pixel.B), float(Tint.B), Opacity));
	}

	// What covers each pixel: the height of the highest polygon over it and that polygon's tint (null: none)
	struct FCover {
		double Z = -UE_DOUBLE_BIG_NUMBER;
		const FColor* Tint = nullptr;
	};

	/** Marks the pixels whose centres are inside triangle A, B, C (pixel coordinates, either winding) as covered at Z, unless something higher is */
	void CoverTriangle(TArray<FCover>& Covers, const CaptureOverlay::FPictureFrame& Frame, const FVector2D& A, const FVector2D& B, const FVector2D& C,
		double Z, const FColor& Tint) {
		const double TwiceSignedArea = FVector2D::CrossProduct(B - A, C - A);
		if (FMath::IsNearlyZero(TwiceSignedArea)) {
			return;
		}
		const int32 MinU = FMath::Max(0, FMath::FloorToInt32(FMath::Min3(A.X, B.X, C.X)));
		const int32 MaxU = FMath::Min(Frame.Width - 1, FMath::CeilToInt32(FMath::Max3(A.X, B.X, C.X)));
		const int32 MinV = FMath::Max(0, FMath::FloorToInt32(FMath::Min3(A.Y, B.Y, C.Y)));
		const int32 MaxV = FMath::Min(Frame.Height - 1, FMath::CeilToInt32(FMath::Max3(A.Y, B.Y, C.Y)));
		for (int32 V = MinV; V <= MaxV; ++V) {
			for (int32 U = MinU; U <= MaxU; ++U) {
				const FVector2D P(U + 0.5, V + 0.5);
				// Inside when all three edge functions have the triangle's own sign
				const bool bInside = FVector2D::CrossProduct(B - A, P - A) * TwiceSignedArea >= 0.0
					&& FVector2D::CrossProduct(C - B, P - B) * TwiceSignedArea >= 0.0
					&& FVector2D::CrossProduct(A - C, P - C) * TwiceSignedArea >= 0.0;
				FCover& Cover = Covers[V * Frame.Width + U];
				if (bInside && Z > Cover.Z) {
					Cover.Z = Z;
					Cover.Tint = &Tint;
				}
			}
		}
	}
}

TArray<CaptureOverlay::FNavPolygon> CaptureOverlay::CollectNavPolygons(UWorld& World, const FPictureFrame& Frame, const TOptional<FVector2D>& ZRangeCm) {
	TArray<FNavPolygon> Polygons;
	const UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
	// The const overload only reads the navmesh there is: it never makes one
	const ARecastNavMesh* NavMesh = Nav ? Cast<ARecastNavMesh>(Nav->GetDefaultNavDataInstance()) : nullptr;
	if (!NavMesh) {
		return Polygons;
	}
	const uint32 DefaultAreaId = uint32(NavMesh->GetAreaID(UNavArea_Default::StaticClass()));
	TArray<FNavTileRef> Tiles;
	NavMesh->GetAllNavMeshTiles(Tiles);
	TArray<FNavPoly> TilePolys;
	const FBox2D Picture(Frame.Min, Frame.Max);
	for (const FNavTileRef& Tile : Tiles) {
		TilePolys.Reset();
		if (!NavMesh->GetPolysInTile(Tile, TilePolys)) {
			continue;
		}
		for (const FNavPoly& Poly : TilePolys) {
			if (!IsInZRange(Poly.Center.Z, ZRangeCm)) {
				continue;
			}
			FNavPolygon Polygon;
			if (!NavMesh->GetPolyVerts(Poly.Ref, Polygon.Verts) || Polygon.Verts.Num() < 3) {
				continue;
			}
			FBox2D Bounds(ForceInit);
			for (const FVector& Vert : Polygon.Verts) {
				Bounds += FVector2D(Vert);
			}
			if (!Bounds.Intersect(Picture)) {
				continue;
			}
			Polygon.Z = Poly.Center.Z;
			Polygon.bDefaultArea = NavMesh->GetPolyAreaID(Poly.Ref) == DefaultAreaId;
			Polygons.Add(MoveTemp(Polygon));
		}
	}
	return Polygons;
}

TArray<FVector> CaptureOverlay::CollectLiftLobbies(UWorld& World, const TOptional<FVector2D>& ZRangeCm) {
	TArray<FVector> Lobbies;
	for (TActorIterator<ACrowdLift> It(&World); It; ++It) {
		for (int32 Stop = 0; Stop < It->StopCount; ++Stop) {
			const FVector Lobby = It->GetLobbyLocation(Stop);
			if (IsInZRange(Lobby.Z, ZRangeCm)) {
				Lobbies.Add(Lobby);
			}
		}
	}
	return Lobbies;
}

void CaptureOverlay::DrawNavmesh(TArray<FColor>& Pixels, const FPictureFrame& Frame, TConstArrayView<FNavPolygon> Polygons, TConstArrayView<FVector> Lobbies) {
	if (Pixels.Num() != Frame.Width * Frame.Height) {
		return;
	}
	TArray<FCover> Covers;
	Covers.SetNum(Pixels.Num());
	for (const FNavPolygon& Polygon : Polygons) {
		if (Polygon.Verts.Num() < 3) {
			continue;
		}
		const FColor& Tint = Polygon.bDefaultArea ? WalkableTint : OtherAreaTint;
		const FVector2D First = Frame.ToPixel(Polygon.Verts[0]);
		for (int32 Index = 1; Index + 1 < Polygon.Verts.Num(); ++Index) {
			CoverTriangle(Covers, Frame, First, Frame.ToPixel(Polygon.Verts[Index]), Frame.ToPixel(Polygon.Verts[Index + 1]), Polygon.Z, Tint);
		}
	}
	// Each pixel tinted once, by what is highest over it
	for (int32 Index = 0; Index < Pixels.Num(); ++Index) {
		if (Covers[Index].Tint) {
			Blend(Pixels[Index], *Covers[Index].Tint, TintOpacity);
		}
	}

	TArray<FDot> LobbyDots;
	for (const FVector& Lobby : Lobbies) {
		LobbyDots.Add({ Lobby, LobbyColor });
	}
	DrawDots(Pixels, Frame, LobbyDots, LobbyRadiusPixels);
}

void CaptureOverlay::LayChangedOver(TArray<FColor>& Picture, const TArray<FColor>& With, const TArray<FColor>& Without, uint8 MinChange) {
	if (Picture.Num() != With.Num() || With.Num() != Without.Num()) {
		return;
	}
	for (int32 Index = 0; Index < Picture.Num(); ++Index) {
		const FColor& Shown = With[Index];
		const FColor& Hidden = Without[Index];
		const int32 Change = FMath::Max3(FMath::Abs(Shown.R - Hidden.R), FMath::Abs(Shown.G - Hidden.G), FMath::Abs(Shown.B - Hidden.B));
		if (Change > MinChange) {
			Picture[Index] = FColor(Shown.R, Shown.G, Shown.B, 255);
		}
	}
}

void CaptureOverlay::DrawDots(TArray<FColor>& Pixels, const FPictureFrame& Frame, TConstArrayView<FDot> Dots, int32 RadiusPixels) {
	if (Pixels.Num() != Frame.Width * Frame.Height) {
		return;
	}
	for (const FDot& Dot : Dots) {
		const FVector2D Centre = Frame.ToPixel(Dot.Location);
		for (int32 V = -RadiusPixels; V <= RadiusPixels; ++V) {
			for (int32 U = -RadiusPixels; U <= RadiusPixels; ++U) {
				const int32 PixelU = FMath::FloorToInt32(Centre.X) + U;
				const int32 PixelV = FMath::FloorToInt32(Centre.Y) + V;
				if (U * U + V * V <= RadiusPixels * RadiusPixels && PixelU >= 0 && PixelU < Frame.Width && PixelV >= 0 && PixelV < Frame.Height) {
					Pixels[PixelV * Frame.Width + PixelU] = Dot.Color;
				}
			}
		}
	}
}
