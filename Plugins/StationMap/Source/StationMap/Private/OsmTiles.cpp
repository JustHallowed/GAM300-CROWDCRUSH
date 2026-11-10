// Fill out your copyright notice in the Description page of Project Settings.

#include "OsmTiles.h"

#include "OsmDatabase.h"
#include "OsmMapLog.h"
#include "OsmProjection.h"
#include "SQLiteDatabase.h"
#include "Algo/Unique.h"
#include "SQLitePreparedStatement.h"

// The tile loader's helpers and the map's look. The ones declared in OsmTiles.h are public (some only to be reusable
// and testable); the rest are only used here.
namespace OsmTiles
{
	// Road surfaces sit above street level, far enough not to flicker against the ground plane (GroundOffsetCm) when
	// seen from a distance. Each road layer is a little higher than the one below it so crossings don't flicker;
	// footpaths are drawn on top.
	constexpr float RoadBaseZ = 10.f;
	constexpr float RoadLayerStepZ = 1.5f;

	// POI markers: square posts, in cm
	constexpr float PoiHalfWidth = 40.f;
	constexpr float PoiHeight = 800.f;

	// Colours are written as sRGB bytes (as in a colour picker); the material's Color parameter is linear
	FLinearColor Srgb(uint8 R, uint8 G, uint8 B)
	{
		return FLinearColor::FromSRGBColor(FColor(R, G, B));
	}

	// OSM closes a polygon by repeating its first node; drop the duplicate
	void DropClosingNode(TArray<FVector>& Points)
	{
		if (Points.Num() > 1 && FVector::DistSquared2D(Points[0], Points.Last()) < 1.0)
		{
			Points.Pop();
		}
	}

	// OSM landuse/leisure/amenity areas (parks, parking, pitches, ...) that are in the buildings table.
	// They're drawn as thin 2 m slabs instead of buildings.
	bool IsGroundFeature(const FString& Type)
	{
		static const TSet<FString> Types = {
			TEXT("parking"), TEXT("parking_lot"), TEXT("bicycle_parking"),
			TEXT("park"), TEXT("garden"), TEXT("grass"), TEXT("meadow"), TEXT("forest"), TEXT("wood"),
			TEXT("scrub"), TEXT("heath"), TEXT("allotments"), TEXT("orchard"), TEXT("vineyard"),
			TEXT("pitch"), TEXT("playground"), TEXT("sports_centre"), TEXT("track"),
			TEXT("farmland"), TEXT("farmyard"), TEXT("farm"), TEXT("greenhouse_horticulture"),
			TEXT("water"), TEXT("reservoir"), TEXT("basin"), TEXT("beach"), TEXT("sand"),
			TEXT("cemetery"), TEXT("construction"), TEXT("brownfield"), TEXT("greenfield"), TEXT("quarry"),
			TEXT("landfill")
		};
		return Types.Contains(Type);
	}

	// Building type -> approximate number of floors. The database has no building:levels column yet.
	int32 BuildingLevels(const FString& Type)
	{
		if (Type == TEXT("apartments"))  return 8;
		if (Type == TEXT("hospital"))    return 5;
		if (Type == TEXT("commercial"))  return 4;
		if (Type == TEXT("retail"))      return 3;
		if (Type == TEXT("school"))      return 3;
		if (Type == TEXT("university"))  return 3;
		if (Type == TEXT("residential")) return 3;
		if (Type == TEXT("house"))       return 1;
		if (Type == TEXT("detached"))    return 1;
		if (Type == TEXT("industrial"))  return 2;
		if (Type == TEXT("warehouse"))   return 3;
		if (Type == TEXT("garage"))      return 1;
		if (Type == TEXT("garages"))     return 1;
		if (Type == TEXT("shed"))        return 1;
		return 2;
	}

	bool IsFootpath(const FString& Type)
	{
		return Type == TEXT("footway") || Type == TEXT("path") || Type == TEXT("pedestrian")
			|| Type == TEXT("cycleway") || Type == TEXT("steps");
	}

	// Draw order of road types: higher layers are drawn on top where roads cross
	int32 RoadLayer(const FString& Type)
	{
		if (IsFootpath(Type))                                         return 7;
		if (Type.StartsWith(TEXT("motorway")))                        return 6;
		if (Type.StartsWith(TEXT("trunk")))                           return 5;
		if (Type.StartsWith(TEXT("primary")))                         return 4;
		if (Type.StartsWith(TEXT("secondary")))                       return 3;
		if (Type.StartsWith(TEXT("tertiary")))                        return 2;
		if (Type == TEXT("residential") || Type == TEXT("unclassified") ||
			Type == TEXT("living_street"))                            return 1;
		return 0;
	}

	uint32 ColorKey(const FLinearColor& C)
	{
		return (uint32(C.R * 255.f) << 16) | (uint32(C.G * 255.f) << 8) | uint32(C.B * 255.f);
	}

	// 2D ear clipping (the prof's Triangulate2D). Fan triangulation only works for convex polygons, and OSM
	// footprints are often L-shaped. Outputs indices into Poly; winding is fixed later by AddTriangle.
	void Triangulate2D(const TArray<FVector>& Poly, TArray<int32>& OutTris)
	{
		const int32 N = Poly.Num();
		if (N < 3) return;
		if (N == 3) { OutTris.Append({ 0, 1, 2 }); return; }

		// Signed area (positive = counter-clockwise in XY)
		double Area = 0.0;
		for (int32 i = 0; i < N; ++i)
		{
			const int32 j = (i + 1) % N;
			Area += Poly[i].X * Poly[j].Y - Poly[j].X * Poly[i].Y;
		}
		const bool bCCW = (Area > 0.0);

		TArray<int32> Idx;
		Idx.Reserve(N);
		for (int32 i = 0; i < N; ++i) Idx.Add(i);

		auto InTriangle = [](const FVector& A, const FVector& B, const FVector& C, const FVector& P)
		{
			const double D1 = (P.X - B.X) * (A.Y - B.Y) - (A.X - B.X) * (P.Y - B.Y);
			const double D2 = (P.X - C.X) * (B.Y - C.Y) - (B.X - C.X) * (P.Y - C.Y);
			const double D3 = (P.X - A.X) * (C.Y - A.Y) - (C.X - A.X) * (P.Y - A.Y);
			return !((D1 < 0 || D2 < 0 || D3 < 0) && (D1 > 0 || D2 > 0 || D3 > 0));
		};

		auto IsEar = [&](int32 Pi, int32 Ci, int32 Ni)
		{
			const FVector& A = Poly[Idx[Pi]];
			const FVector& B = Poly[Idx[Ci]];
			const FVector& C = Poly[Idx[Ni]];
			// Must be a convex corner for the polygon's winding
			const double Cross = (B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X);
			if (bCCW ? (Cross <= 0.0) : (Cross >= 0.0)) return false;
			// No other corner may lie inside the ear
			for (int32 k = 0; k < Idx.Num(); ++k)
			{
				if (k == Pi || k == Ci || k == Ni) continue;
				if (InTriangle(A, B, C, Poly[Idx[k]])) return false;
			}
			return true;
		};

		int32 Remaining = Idx.Num();
		int32 Curr = 0;
		int32 Attempts = 0;
		const int32 MaxAttempts = Remaining * Remaining + 1;
		while (Remaining > 3 && Attempts <= MaxAttempts)
		{
			const int32 Prev = (Curr - 1 + Remaining) % Remaining;
			const int32 Next = (Curr + 1) % Remaining;
			if (IsEar(Prev, Curr, Next))
			{
				OutTris.Append({ Idx[Prev], Idx[Curr], Idx[Next] });
				Idx.RemoveAt(Curr);
				--Remaining;
				if (Curr >= Remaining) Curr = 0;
				Attempts = 0;
			}
			else
			{
				Curr = (Curr + 1) % Remaining;
				++Attempts;
			}
		}
		if (Remaining == 3)
		{
			OutTris.Append({ Idx[0], Idx[1], Idx[2] });
		}
	}

	// Road types by road class (RoadClass); every other type is class 3. One list for the classes, the
	// overview tiles' query and the links' colours.
	struct FRoadClassEntry
	{
		const TCHAR* Type;
		int32 Class;
	};
	const FRoadClassEntry RoadClasses[] = {
		{ TEXT("motorway"), 0 }, { TEXT("trunk"), 0 },
		{ TEXT("primary"), 1 }, { TEXT("secondary"), 1 },
		{ TEXT("tertiary"), 2 }, { TEXT("residential"), 2 }, { TEXT("unclassified"), 2 }, { TEXT("living_street"), 2 },
	};

	// A "_link" road is a ramp or slip road of the road type before it ("primary_link" -> "primary")
	FString BaseRoadType(const FString& Type)
	{
		return Type.EndsWith(TEXT("_link")) ? Type.LeftChop(5) : Type;
	}

	// The road types of classes 0 to MaxClass and their links, as an SQL list: 'motorway', 'motorway_link', ...
	FString RoadTypesUpToClass(int32 MaxClass)
	{
		TArray<FString> Types;
		for (const FRoadClassEntry& Entry : RoadClasses)
		{
			if (Entry.Class > MaxClass) continue;
			Types.Add(FString::Printf(TEXT("'%s'"), Entry.Type));
			Types.Add(FString::Printf(TEXT("'%s_link'"), Entry.Type));
		}
		return FString::Join(Types, TEXT(", "));
	}
}

// ---------------------------------------------------------------------------
// FOsmMeshSection
// ---------------------------------------------------------------------------

void FOsmMeshSection::AddTriangle(const FVector& A, const FVector& B, const FVector& C, const FVector& Normal)
{
	// A procedural mesh triangle faces the side where (B - A) x (C - A) points away (same rule as
	// UKismetProceduralMeshLibrary::GenerateBoxMesh), so swap two corners if it would face the wrong way.
	const bool bFlip = FVector::DotProduct(FVector::CrossProduct(B - A, C - A), Normal) > 0.0;
	const int32 Base = Vertices.Num();
	Vertices.Add(A);
	Vertices.Add(bFlip ? C : B);
	Vertices.Add(bFlip ? B : C);
	Normals.Add(Normal);
	Normals.Add(Normal);
	Normals.Add(Normal);
	Triangles.Append({ Base, Base + 1, Base + 2 });
}

void FOsmMeshSection::AddQuad(const FVector& A, const FVector& B, const FVector& C, const FVector& D, const FVector& Normal)
{
	AddTriangle(A, B, C, Normal);
	AddTriangle(A, C, D, Normal);
}

void FOsmMeshSection::AddPrism(const TArray<FVector>& Footprint, double Bottom, double Top)
{
	const int32 N = Footprint.Num();
	if (N < 3) return;

	for (int32 i = 0; i < N; ++i)
	{
		const int32 j = (i + 1) % N;
		const FVector V0(Footprint[i].X, Footprint[i].Y, Bottom);
		const FVector V1(Footprint[j].X, Footprint[j].Y, Bottom);
		const FVector V2(Footprint[j].X, Footprint[j].Y, Top);
		const FVector V3(Footprint[i].X, Footprint[i].Y, Top);
		const FVector Edge = (V1 - V0).GetSafeNormal();
		const FVector WallNormal(-Edge.Y, Edge.X, 0.0);
		// Both sides, so it doesn't matter which way round the footprint is wound
		AddQuad(V0, V1, V2, V3, WallNormal);
		AddQuad(V0, V1, V2, V3, -WallNormal);
	}

	TArray<int32> RoofTris;
	OsmTiles::Triangulate2D(Footprint, RoofTris);
	for (int32 t = 0; t + 2 < RoofTris.Num(); t += 3)
	{
		AddTriangle(
			FVector(Footprint[RoofTris[t]].X, Footprint[RoofTris[t]].Y, Top),
			FVector(Footprint[RoofTris[t + 1]].X, Footprint[RoofTris[t + 1]].Y, Top),
			FVector(Footprint[RoofTris[t + 2]].X, Footprint[RoofTris[t + 2]].Y, Top),
			FVector::UpVector);
	}
}

// ---------------------------------------------------------------------------
// Type -> colour, width, height
// ---------------------------------------------------------------------------

FLinearColor OsmTiles::RoadTypeColor(const FString& RawType)
{
	// A ramp has its road's colour
	const FString Type = BaseRoadType(RawType);
	if (Type == TEXT("motorway"))      return Srgb(255,  61,  61);
	if (Type == TEXT("trunk"))         return Srgb(255, 140,  51);
	if (Type == TEXT("primary"))       return Srgb(255, 219,   0);
	if (Type == TEXT("secondary"))     return Srgb(199, 199,   0);
	if (Type == TEXT("tertiary"))      return Srgb(179, 179, 179);
	if (Type == TEXT("residential"))   return Srgb(161, 161, 161);
	if (Type == TEXT("service"))       return Srgb(120, 120, 120);
	if (Type == TEXT("footway"))       return Srgb( 79, 199,  79);
	if (Type == TEXT("path"))          return Srgb( 79, 199,  79);
	if (Type == TEXT("cycleway"))      return Srgb( 61, 140, 219);
	if (Type == TEXT("living_street")) return Srgb(140, 181, 140);
	if (Type == TEXT("steps"))         return Srgb(161, 120,  79);
	return                                    Srgb( 99,  99,  99);
}

float OsmTiles::RoadWidthCm(const FString& Type)
{
	if (IsFootpath(Type))                           return 200.f;
	if (Type.StartsWith(TEXT("motorway")))          return 1200.f;
	if (Type.StartsWith(TEXT("trunk")))             return 1000.f;
	if (Type.StartsWith(TEXT("primary")))           return 900.f;
	if (Type.StartsWith(TEXT("secondary")))         return 800.f;
	if (Type.StartsWith(TEXT("tertiary")))          return 700.f;
	if (Type == TEXT("residential"))                return 600.f;
	if (Type == TEXT("living_street"))              return 500.f;
	if (Type == TEXT("unclassified"))               return 500.f;
	if (Type == TEXT("track"))                      return 300.f;
	return 400.f;
}

FLinearColor OsmTiles::BuildingColor(const FString& Type)
{
	// Buildings
	if (Type == TEXT("apartments"))  return Srgb(180, 120, 200);
	if (Type == TEXT("hospital"))    return Srgb(255, 100, 100);
	// Warm colours instead of the prof's blues: blue is kept for clickable stations (AStationMarker)
	if (Type == TEXT("commercial"))  return Srgb(225, 190, 150);
	if (Type == TEXT("retail"))      return Srgb(240, 170, 120);
	if (Type == TEXT("school"))      return Srgb(255, 200,  80);
	if (Type == TEXT("university"))  return Srgb(255, 220, 100);
	if (Type == TEXT("residential")) return Srgb(200, 200, 200);
	if (Type == TEXT("house"))       return Srgb(210, 210, 210);
	if (Type == TEXT("detached"))    return Srgb(220, 220, 220);
	if (Type == TEXT("industrial"))  return Srgb(160, 140, 120);
	if (Type == TEXT("garage"))      return Srgb(170, 170, 165);
	if (Type == TEXT("garages"))     return Srgb(170, 170, 165);
	if (Type == TEXT("shed"))        return Srgb(180, 155, 120);
	if (Type == TEXT("warehouse"))   return Srgb(150, 135, 115);

	// Ground features
	if (Type == TEXT("parking") || Type == TEXT("parking_lot") || Type == TEXT("bicycle_parking"))
		return Srgb(120, 120, 135);
	if (Type == TEXT("park") || Type == TEXT("garden") || Type == TEXT("grass") || Type == TEXT("meadow"))
		return Srgb(120, 200, 100);
	if (Type == TEXT("forest") || Type == TEXT("wood") || Type == TEXT("scrub") || Type == TEXT("heath"))
		return Srgb( 60, 130,  60);
	if (Type == TEXT("allotments") || Type == TEXT("orchard") || Type == TEXT("vineyard") ||
		Type == TEXT("farmland") || Type == TEXT("farmyard") || Type == TEXT("farm") ||
		Type == TEXT("greenhouse_horticulture"))
		return Srgb(190, 200, 120);
	if (Type == TEXT("pitch") || Type == TEXT("track"))
		return Srgb( 80, 170,  80);
	if (Type == TEXT("playground"))    return Srgb(255, 180,  80);
	if (Type == TEXT("sports_centre")) return Srgb( 80, 200, 160);
	if (Type == TEXT("water") || Type == TEXT("reservoir") || Type == TEXT("basin"))
		return Srgb( 80, 150, 220);
	if (Type == TEXT("beach") || Type == TEXT("sand"))
		return Srgb(225, 205, 145);
	if (Type == TEXT("cemetery"))      return Srgb(160, 175, 145);
	if (Type == TEXT("construction") || Type == TEXT("brownfield") || Type == TEXT("landfill"))
		return Srgb(200, 140,  60);
	if (Type == TEXT("greenfield"))    return Srgb(170, 210, 140);
	if (Type == TEXT("quarry"))        return Srgb(180, 160, 140);

	return Srgb(180, 180, 180);
}

// Height = 6 m for the first floor + 3 m per extra floor. Ground features are 2 m slabs.
float OsmTiles::BuildingHeightCm(const FString& Type)
{
	if (IsGroundFeature(Type)) return 200.f;

	return 600.f + FMath::Max(BuildingLevels(Type) - 1, 0) * 300.f;
}

int32 OsmTiles::RoadClass(const FString& HighwayType)
{
	const FString Base = BaseRoadType(HighwayType);
	for (const FRoadClassEntry& Entry : RoadClasses)
	{
		if (Base == Entry.Type) return Entry.Class;
	}
	return 3;
}

// ---------------------------------------------------------------------------
// Loading a tile (worker thread)
// ---------------------------------------------------------------------------

namespace
{
	const TCHAR* LayerName(EOsmTileLayer Layer)
	{
		return Layer == EOsmTileLayer::Detail ? TEXT("detail") : TEXT("overview");
	}

	// What a tile's queries return, before any geometry is built
	struct FTileRows
	{
		struct FRoad
		{
			int64 RoadId = 0;
			int32 Sequence = 0;
			FString HighwayType;
			double Lat = 0.0;
			double Lon = 0.0;
		};
		struct FBuilding
		{
			int64 BuildingId = 0;
			FString BuildingType;
			double Lat = 0.0;
			double Lon = 0.0;
		};
		TArray<FRoad> Roads;
		TArray<FBuilding> Buildings;
		TArray<TPair<double, double>> Pois;
	};

	// The R-trees store 32-bit floats rounded outwards, so a point within a float step of a tile's edge isn't "inside"
	// it in either tile: each query asks for boxes overlapping the tile, and which tile owns what is decided on the
	// exact coordinates for road nodes and POIs (InTile below, and the tables' doubles), and on the centre of the
	// R-tree's float box for buildings (the same value in every tile and region, so still one owner)
	void QueryTile(FSQLiteDatabase& Db, const FOsmTileRequest& Request, FTileRows& Out)
	{
		const bool bDetail = Request.Layer == EOsmTileLayer::Detail;

		// Every node of the roads with a node in (or within a float step of) the tile, so segments leaving the tile
		// are whole. Overview tiles only have the main roads.
		FString RoadSql = TEXT("SELECT rn.road_id, r.highway_type, rn.sequence, n.lat, n.lon ")
			TEXT("FROM road_nodes AS rn JOIN roads AS r ON r.road_id = rn.road_id JOIN nodes AS n ON n.node_id = rn.node_id ")
			TEXT("WHERE rn.road_id IN (SELECT rn2.road_id FROM nodes_rtree AS idx JOIN road_nodes AS rn2 ON rn2.node_id = idx.node_id ")
			TEXT("  WHERE idx.max_lon >= ?1 AND idx.min_lon <= ?2 AND idx.max_lat >= ?3 AND idx.min_lat <= ?4) ");
		if (!bDetail)
		{
			RoadSql += FString::Printf(TEXT("AND r.highway_type IN (%s) "), *OsmTiles::RoadTypesUpToClass(2));
		}
		RoadSql += TEXT("ORDER BY rn.road_id, rn.sequence");
		{
			FSQLitePreparedStatement St(Db, *RoadSql);
			St.SetBindingValueByIndex(1, Request.MinLon);
			St.SetBindingValueByIndex(2, Request.MaxLon);
			St.SetBindingValueByIndex(3, Request.MinLat);
			St.SetBindingValueByIndex(4, Request.MaxLat);
			while (St.Step() == ESQLitePreparedStatementStepResult::Row)
			{
				FTileRows::FRoad& Row = Out.Roads.AddDefaulted_GetRef();
				St.GetColumnValueByIndex(0, Row.RoadId);
				St.GetColumnValueByIndex(1, Row.HighwayType);
				St.GetColumnValueByIndex(2, Row.Sequence);
				St.GetColumnValueByIndex(3, Row.Lat);
				St.GetColumnValueByIndex(4, Row.Lon);
			}
		}
		if (!bDetail) return;

		// Buildings whose bounding box's centre is in the tile (the overlap test lets the R-tree find them)
		{
			FSQLitePreparedStatement St(Db,
				TEXT("SELECT b.building_id, b.building_type, bn.lat, bn.lon ")
				TEXT("FROM buildings_rtree AS idx JOIN buildings AS b ON b.building_id = idx.building_id ")
				TEXT("JOIN building_nodes AS bn ON bn.building_id = b.building_id ")
				TEXT("WHERE idx.max_lon >= ?1 AND idx.min_lon <= ?2 AND idx.max_lat >= ?3 AND idx.min_lat <= ?4 ")
				TEXT("  AND (idx.min_lon + idx.max_lon) * 0.5 >= ?1 AND (idx.min_lon + idx.max_lon) * 0.5 < ?2 ")
				TEXT("  AND (idx.min_lat + idx.max_lat) * 0.5 >= ?3 AND (idx.min_lat + idx.max_lat) * 0.5 < ?4 ")
				TEXT("ORDER BY b.building_id, bn.sequence"));
			St.SetBindingValueByIndex(1, Request.MinLon);
			St.SetBindingValueByIndex(2, Request.MaxLon);
			St.SetBindingValueByIndex(3, Request.MinLat);
			St.SetBindingValueByIndex(4, Request.MaxLat);
			while (St.Step() == ESQLitePreparedStatementStepResult::Row)
			{
				FTileRows::FBuilding& Row = Out.Buildings.AddDefaulted_GetRef();
				St.GetColumnValueByIndex(0, Row.BuildingId);
				St.GetColumnValueByIndex(1, Row.BuildingType);
				St.GetColumnValueByIndex(2, Row.Lat);
				St.GetColumnValueByIndex(3, Row.Lon);
			}
		}

		// POIs in the tile
		{
			FSQLitePreparedStatement St(Db,
				TEXT("SELECT p.lat, p.lon FROM pois_rtree AS idx JOIN pois AS p ON p.poi_id = idx.poi_id ")
				TEXT("WHERE idx.max_lon >= ?1 AND idx.min_lon <= ?2 AND idx.max_lat >= ?3 AND idx.min_lat <= ?4 ")
				TEXT("  AND p.lon >= ?1 AND p.lon < ?2 AND p.lat >= ?3 AND p.lat < ?4"));
			St.SetBindingValueByIndex(1, Request.MinLon);
			St.SetBindingValueByIndex(2, Request.MaxLon);
			St.SetBindingValueByIndex(3, Request.MinLat);
			St.SetBindingValueByIndex(4, Request.MaxLat);
			while (St.Step() == ESQLitePreparedStatementStepResult::Row)
			{
				double Lat = 0.0, Lon = 0.0;
				St.GetColumnValueByIndex(0, Lat);
				St.GetColumnValueByIndex(1, Lon);
				Out.Pois.Emplace(Lat, Lon);
			}
		}
	}

	FVector Project(const FOsmTileRequest& Request, double Lat, double Lon)
	{
		return OsmProjection::GeoToLocal(Lat, Lon, Request.OriginLat, Request.OriginLon);
	}

	bool InTile(const FOsmTileRequest& Request, double Lat, double Lon)
	{
		return Lat >= Request.MinLat && Lat < Request.MaxLat && Lon >= Request.MinLon && Lon < Request.MaxLon;
	}

	// Roads as flat ribbons, one per segment, extended at both ends so joints don't show gaps. Only consecutive nodes
	// of one road form a segment (a node missing from the export leaves a gap in the sequence), and a segment belongs to
	// the tile holding its first node.
	void BuildRoads(const FOsmTileRequest& Request, const TArray<FTileRows::FRoad>& Roads, FOsmTileData& Data)
	{
		const FTileRows::FRoad* Prev = nullptr;
		for (const FTileRows::FRoad& Row : Roads)
		{
			if (Prev && Prev->RoadId == Row.RoadId && Row.Sequence == Prev->Sequence + 1 && InTile(Request, Prev->Lat, Prev->Lon))
			{
				const FVector P0 = Project(Request, Prev->Lat, Prev->Lon);
				const FVector P1 = Project(Request, Row.Lat, Row.Lon);
				const FVector Dir = (P1 - P0).GetSafeNormal2D();
				if (!Dir.IsNearlyZero())
				{
					const double HalfWidth = OsmTiles::RoadWidthCm(Row.HighwayType) * 0.5;
					const FVector Side(-Dir.Y * HalfWidth, Dir.X * HalfWidth, 0.0);
					const FVector Extend = Dir * HalfWidth;
					const FVector Z(0.0, 0.0, OsmTiles::RoadBaseZ + OsmTiles::RoadLayer(Row.HighwayType) * OsmTiles::RoadLayerStepZ);
					const FVector A = P0 - Extend + Z;
					const FVector B = P1 + Extend + Z;

					const int32 Class = OsmTiles::RoadClass(Row.HighwayType);
					const FLinearColor Color = OsmTiles::RoadTypeColor(Row.HighwayType);
					FOsmMeshSection& Section = Data.Roads[Class].FindOrAdd(OsmTiles::ColorKey(Color));
					Section.Color = Color;
					Section.AddQuad(A - Side, B - Side, B + Side, A + Side, FVector::UpVector);
					++Data.RoadSegments[Class];
				}
			}
			Prev = &Row;
		}
	}

	// Wall quads (both sides) per polygon edge plus an ear-clipped roof, grouped by colour
	void BuildBuildings(const FOsmTileRequest& Request, const TArray<FTileRows::FBuilding>& Buildings, FOsmTileData& Data)
	{
		TArray<FVector> Corners;
		for (int32 First = 0; First < Buildings.Num();)
		{
			int32 End = First;
			Corners.Reset();
			while (End < Buildings.Num() && Buildings[End].BuildingId == Buildings[First].BuildingId)
			{
				Corners.Add(Project(Request, Buildings[End].Lat, Buildings[End].Lon));
				++End;
			}
			OsmTiles::DropClosingNode(Corners);
			if (Corners.Num() >= 3)
			{
				const FString& Type = Buildings[First].BuildingType;
				const FLinearColor Color = OsmTiles::BuildingColor(Type);
				FOsmMeshSection& Section = Data.Buildings.FindOrAdd(OsmTiles::ColorKey(Color));
				Section.Color = Color;
				Section.AddPrism(Corners, 0.0, OsmTiles::BuildingHeightCm(Type));
				++Data.BuildingCount;
			}
			First = End;
		}
	}

	// A square post per POI
	void BuildPois(const FOsmTileRequest& Request, const TArray<TPair<double, double>>& Pois, FOsmTileData& Data)
	{
		Data.Pois.Color = OsmTiles::Srgb(0, 220, 220);
		for (const TPair<double, double>& Poi : Pois)
		{
			const FVector P = Project(Request, Poi.Key, Poi.Value);
			const double W = OsmTiles::PoiHalfWidth;
			const FVector C[4] = {
				P + FVector(-W, -W, 0.0), P + FVector(W, -W, 0.0), P + FVector(W, W, 0.0), P + FVector(-W, W, 0.0)
			};
			const FVector Up(0.0, 0.0, OsmTiles::PoiHeight);
			for (int32 i = 0; i < 4; ++i)
			{
				const int32 j = (i + 1) % 4;
				const FVector Outward = ((C[i] + C[j]) * 0.5 - P).GetSafeNormal();
				Data.Pois.AddQuad(C[i], C[j], C[j] + Up, C[i] + Up, Outward);
			}
			Data.Pois.AddQuad(C[0] + Up, C[1] + Up, C[2] + Up, C[3] + Up, FVector::UpVector);
			++Data.PoiCount;
		}
	}
}

TSharedPtr<FOsmTileData> OsmTiles::BuildTileData(const FOsmTileRequest& Request, const std::atomic<bool>* Cancelled)
{
	auto IsCancelled = [Cancelled]() { return Cancelled && Cancelled->load(); };
	if (IsCancelled()) return nullptr;
	const double StartSeconds = FPlatformTime::Seconds();

	// The queries hold the database lock; the geometry is built after it's released
	FTileRows Rows;
	for (const FString& Path : Request.DatabasePaths)
	{
		const bool bOpened = OsmDatabase::WithDatabase(Path, [&Request, &Rows](FSQLiteDatabase& Db) { QueryTile(Db, Request, Rows); });
		if (!bOpened || IsCancelled()) return nullptr;
	}
	if (Request.DatabasePaths.Num() > 1)
	{
		// A road crossing a region border is in both regions, whole: keep one copy of each of its nodes
		Rows.Roads.Sort([](const FTileRows::FRoad& A, const FTileRows::FRoad& B)
		{
			return A.RoadId != B.RoadId ? A.RoadId < B.RoadId : A.Sequence < B.Sequence;
		});
		Rows.Roads.SetNum(Algo::Unique(Rows.Roads, [](const FTileRows::FRoad& A, const FTileRows::FRoad& B)
		{
			return A.RoadId == B.RoadId && A.Sequence == B.Sequence;
		}));
	}

	TSharedPtr<FOsmTileData> Data = MakeShared<FOsmTileData>();
	BuildRoads(Request, Rows.Roads, *Data);
	BuildBuildings(Request, Rows.Buildings, *Data);
	BuildPois(Request, Rows.Pois, *Data);

	UE_LOG(LogOsmMap, Verbose, TEXT("OsmMapActor: %s tile (%.4f, %.4f) loaded in %.1f ms"), LayerName(Request.Layer),
		Request.MinLat, Request.MinLon, (FPlatformTime::Seconds() - StartSeconds) * 1000.0);
	return Data;
}
