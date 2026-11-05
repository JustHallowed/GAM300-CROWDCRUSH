// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include <atomic>

// Geometry of one colour, uploaded as one mesh section (one draw call)
struct STATIONMAP_API FOsmMeshSection
{
	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	FLinearColor Color;

	// Adds a triangle whose front face points along Normal, whatever order the corners are given in
	void AddTriangle(const FVector& A, const FVector& B, const FVector& C, const FVector& Normal);

	// Adds a flat quad A-B-C-D (corners in order around it) facing along Normal
	void AddQuad(const FVector& A, const FVector& B, const FVector& C, const FVector& D, const FVector& Normal);

	// Adds an extruded footprint (XY of each point; any winding, convex or not): walls on both sides from Bottom
	// to Top, and an ear-clipped roof at Top
	void AddPrism(const TArray<FVector>& Footprint, double Bottom, double Top);
};

/** The map's two kinds of tile (AOsmMapActor) */
enum class EOsmTileLayer : uint8
{
	// Main roads (classes 0-2), seen from above Lod2AltM
	Overview,
	// Every road, the buildings and the POIs, seen from up to Lod2AltM
	Detail,
	Count
};

/** What loading one map tile needs, copied so the worker thread never touches the actor */
struct STATIONMAP_API FOsmTileRequest
{
	// The database files to read: the whole map, or the regions of a split map that the tile overlaps
	TArray<FString> DatabasePaths;
	double OriginLat = 0.0;
	double OriginLon = 0.0;
	// The tile, half-open ([Min, Max)), so whatever lies on a border belongs to one tile
	double MinLat = 0.0;
	double MaxLat = 0.0;
	double MinLon = 0.0;
	double MaxLon = 0.0;
	EOsmTileLayer Layer = EOsmTileLayer::Detail;
};

/** One tile's geometry in actor space, built on a worker thread (OsmTiles::BuildTileData) */
struct STATIONMAP_API FOsmTileData
{
	static constexpr int32 RoadClassCount = 4;

	// Road ribbons by road class (OsmTiles::RoadClass), each grouped by colour. A segment belongs to the tile
	// holding its first node.
	TMap<uint32, FOsmMeshSection> Roads[RoadClassCount];
	int32 RoadSegments[RoadClassCount] = {};
	// Buildings, grouped by colour. A building belongs to the tile holding the centre of its bounding box.
	TMap<uint32, FOsmMeshSection> Buildings;
	int32 BuildingCount = 0;
	FOsmMeshSection Pois;
	int32 PoiCount = 0;
};

/**
 * The OSM map's tiles and look, apart from the actor that shows them (AOsmMapActor): loading a tile's data from the
 * map database and building its geometry (on a worker thread), and the colours, widths and heights by OSM type.
 */
namespace OsmTiles
{
	// Road class by highway type, which decides from how high a road is drawn: 0 motorway/trunk (always), 1
	// primary/secondary (below AOsmMapActor::Lod0AltM), 2 tertiary/residential/unclassified/living_street (below
	// Lod1AltM), 3 everything else (below Lod2AltM). A "_link" road (a ramp) has the class of the road it links.
	STATIONMAP_API int32 RoadClass(const FString& HighwayType);

	// The road types of classes 0 to MaxClass and their links, as an SQL list ('motorway', 'motorway_link', ...)
	STATIONMAP_API FString RoadTypesUpToClass(int32 MaxClass);

	// Loads one tile from the database and builds its geometry. Runs on a worker thread; reads only Request.
	// Null if the database can't be opened, or if Cancelled is set (checked before the queries and after them).
	STATIONMAP_API TSharedPtr<FOsmTileData> BuildTileData(const FOsmTileRequest& Request, const std::atomic<bool>* Cancelled = nullptr);

	STATIONMAP_API FLinearColor RoadTypeColor(const FString& HighwayType);
	STATIONMAP_API float RoadWidthCm(const FString& HighwayType);
	STATIONMAP_API FLinearColor BuildingColor(const FString& BuildingType);
	// A type-based guess: the database has no building:levels yet
	STATIONMAP_API float BuildingHeightCm(const FString& BuildingType);

	// Colours are written as sRGB bytes (as in a colour picker); materials take linear colours
	STATIONMAP_API FLinearColor Srgb(uint8 R, uint8 G, uint8 B);
	// Geometry of one colour goes into one mesh section, keyed by this
	STATIONMAP_API uint32 ColorKey(const FLinearColor& Color);
	// OSM closes a polygon by repeating its first node; drops the duplicate
	STATIONMAP_API void DropClosingNode(TArray<FVector>& Points);
}
