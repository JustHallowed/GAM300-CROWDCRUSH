// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OsmTiles.h"
#include "Tasks/Task.h"
#include "UObject/ObjectSaveContext.h"
#include "OsmMapActor.generated.h"

class FSQLiteDatabase;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UProceduralMeshComponent;

/** A railway station in the map's database (its stations table) */
struct STATIONMAP_API FOsmStation
{
	// Row in this database (numbered from 1 in build order, so it changes when the database is rebuilt), for
	// GetStationOutline
	int64 Id = 0;
	// The OSM element ("node", "way" or "relation") and its id: the same across rebuilds
	FString OsmType;
	int64 OsmId = 0;
	FString Name;
	// OSM ref, e.g. "NE17;CP4;PTC"
	FString Ref;
	// The station's point at street level, in world space
	FVector Location = FVector::ZeroVector;
	// The building that shows the station on the map; 0 = none (use GetStationOutline, or just Location)
	int64 BuildingId = 0;
};

/**
 * OpenStreetMap streets for the station map (/Game/OSM/StationMap): roads, extruded buildings (the stations' too) and
 * POIs from the map's database, on a ground plane reaching far past the data.
 *
 * Ported from Prof Parminder's map viewer (geomapr, MapViewerUnreal, AMapViewActor, Phase 6): the same SQLite database
 * (map_extended.db), R-tree queries, colours and road detail by camera height.
 *
 * The map is loaded in square tiles around what the camera sees, each built once on a worker thread and shown or
 * hidden by camera height (no re-query when zooming):
 * - detail tiles (TileSizeM): every road, the buildings and the POIs, while the camera is up to Lod2AltM high;
 * - overview tiles (OverviewTileSizeM): the main roads (classes 0-2, OsmTiles::RoadClass), when higher.
 * Loading a tile (the queries and the geometry) is OsmTiles::BuildTileData.
 * Which tiles: where the view meets the ground (the screen corners' rays, capped at MaxViewDistanceM), so the far
 * side of a tilted view is filled; tiles that leave it are unloaded. Only one connection to the database is open at a
 * time (OsmDatabase::WithDatabase), as SQLite's Unreal file layer opens it exclusively.
 * A map too big for one file (all of Singapore) is split into region files with an index (its regions
 * table: file and lat/lon box per region): DatabaseFile is then the index, and each tile reads only the regions it overlaps.
 *
 * Changes from the prof's version: the database is under Content/OsmData (a loose file in the .exe), or copied to
 * Saved when it can't be opened where it is; a fixed origin (OriginLat/OriginLon) at the actor; geometry in actor
 * space as procedural meshes (debug lines don't draw in Shipping); the ground plane; the tiles.
 *
 * The map is scenery only: no collision, and it never affects the navmesh. Local axes: +X = north, +Y = east,
 * Z = 0 is street level.
 */
UCLASS()
class STATIONMAP_API AOsmMapActor : public AActor
{
	GENERATED_BODY()

public:
	AOsmMapActor();

	// Map database: the whole map, or the index of a map split into region files (which are next to it). A relative path
	// is under Content/OsmData; an absolute path is used as is.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map")
	FString DatabaseFile = TEXT("map_extended.db");

	// Latitude/longitude placed at the actor's location (default: centre of Punggol MRT's OSM footprint)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map")
	double OriginLat = 1.4051537;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map")
	double OriginLon = 103.9023709;

	// How far the ground reaches past the furthest data in the database, in metres. Far enough that the level's fog
	// and atmosphere hide its edge from the highest camera.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Ground", meta = (ClampMin = "0"))
	float GroundMarginM = 50000.f;

	// Ground height in cm, below the roads (10-20 cm up) so they don't flicker against it
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Ground")
	float GroundOffsetCm = -30.f;

	// Side of a detail tile (every road, buildings, POIs), in metres
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Tiles", meta = (ClampMin = "100"))
	float TileSizeM = 1000.f;

	// Side of an overview tile (main roads, seen from above Lod2AltM), in metres
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Tiles", meta = (ClampMin = "500"))
	float OverviewTileSizeM = 4000.f;

	// How far the view's rays reach over the ground (a ray at or above the horizon is cut here), in metres
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Tiles", meta = (ClampMin = "1000"))
	float MaxViewDistanceM = 30000.f;

	// Tile loads queued at once (they run one at a time, nearest the middle of the view first), and finished tiles
	// turned into meshes per frame
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Tiles", meta = (ClampMin = "1"))
	int32 MaxTileLoadsInFlight = 4;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Tiles", meta = (ClampMin = "1"))
	int32 MaxTileUploadsPerFrame = 2;

	// How often the view is checked for tiles to load or unload, in seconds
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Tiles", meta = (ClampMin = "0"))
	float CheckIntervalSeconds = 0.1f;

	// Half the area loaded around the camera when its view can't be read (no viewport), in metres; at least the
	// camera height
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Tiles", meta = (ClampMin = "100"))
	float MinViewRadiusM = 600.f;

	// Half the area shown in the editor viewport (not playing), in metres
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Editor", meta = (ClampMin = "100"))
	float EditorViewRadiusM = 1500.f;

	// Camera heights (metres above the map) where road detail drops. Below Lod2AltM the detail tiles are shown.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|LOD")
	float Lod0AltM = 40000.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|LOD")
	float Lod1AltM = 12000.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|LOD")
	float Lod2AltM = 3000.f;

	// Buildings and POIs are shown below these camera heights (metres)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Layers")
	float ShowBuildingsAltM = 2000.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Layers")
	float ShowPoisAltM = 600.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map")
	TObjectPtr<UProceduralMeshComponent> GroundMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map|Stats")
	int32 LoadedTileCount = 0;

	// What is drawn now: the visible parts of the loaded tiles
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map|Stats")
	int32 DrawnSegmentCount = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map|Stats")
	int32 DrawnBuildingCount = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map|Stats")
	int32 DrawnPoiCount = 0;

	// Full path of the database file that is opened
	UFUNCTION(BlueprintPure, Category = "Map")
	FString GetDatabaseFullPath() const;

	// Full path of a database file named as in DatabaseFile: a relative path is under Content/OsmData
	static FString ResolveDatabasePath(const FString& File);

	// Actor-space position (cm) of a latitude/longitude, and back
	UFUNCTION(BlueprintPure, Category = "Map")
	FVector GeoToLocal(double Lat, double Lon) const;

	UFUNCTION(BlueprintPure, Category = "Map")
	void LocalToGeo(const FVector& Local, double& OutLat, double& OutLon) const;

	// World-space corners of an OSM building's footprint at street level (closing corner removed).
	// False if the building isn't in the database.
	UFUNCTION(BlueprintCallable, Category = "Map")
	bool GetBuildingFootprint(int64 BuildingId, TArray<FVector>& OutWorldPoints) const;

	// The database's railway stations. False if it can't be opened; true and none for a database without stations
	// (e.g. one built without stations).
	bool GetStations(TArray<FOsmStation>& OutStations) const;

	// World-space corners at street level of a station's own outline (a station area without a building).
	// False if it has none.
	bool GetStationOutline(int64 StationId, TArray<FVector>& OutWorldPoints) const;

	// Actor-space area (cm, at Z = 0) the map's data covers: its road nodes (which reach furthest), or for a split map
	// its regions' boxes. False until the database has been opened.
	bool GetDataBounds(FBox& OutLocalBounds) const;

	// The database files to read for a lat/lon box: the whole map, or the regions of a split map that the box overlaps
	// (everything a tile in the box owns is in one of them). Empty until the database has been opened.
	TArray<FString> RegionFilesOverlapping(double MinLat, double MaxLat, double MinLon, double MaxLon) const;

	// Where the view meets the ground (Z = 0), in the camera's space: each corner ray's ground point, or, for a ray
	// that misses the ground within MaxDistanceCm (at or above the horizon, or too far), the point MaxDistanceCm along
	// it, dropped to the ground. Plus the point under the camera.
	static TArray<FVector2D> GroundFootprint(const FVector& Camera, TConstArrayView<FVector> CornerDirections, double MaxDistanceCm);

	// Indices of the tiles (TileSizeCm squares from the origin) covering Points, MarginTiles more on each side.
	// Min and Max are both inside the range, unlike FIntRect's own convention: don't use Contains/Area/Width on it.
	static FIntRect TilesCovering(TConstArrayView<FVector2D> Points, double TileSizeCm, int32 MarginTiles);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void Tick(float DeltaTime) override;
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }
	virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	struct FTileKey
	{
		EOsmTileLayer Layer = EOsmTileLayer::Detail;
		FIntPoint Index = FIntPoint::ZeroValue;

		bool operator==(const FTileKey& Other) const { return Layer == Other.Layer && Index == Other.Index; }
		friend uint32 GetTypeHash(const FTileKey& Key) { return HashCombine(GetTypeHash(Key.Index), static_cast<uint32>(Key.Layer)); }
	};

	struct FLoadedTile
	{
		// Owned by the actor (OwnedComponents); destroyed when the tile is unloaded
		TObjectPtr<UProceduralMeshComponent> Roads;
		TObjectPtr<UProceduralMeshComponent> Buildings;
		TObjectPtr<UProceduralMeshComponent> Pois;
		// Mesh sections of Roads, by road class
		TArray<int32> RoadSections[FOsmTileData::RoadClassCount];
		int32 RoadSegments[FOsmTileData::RoadClassCount] = {};
		int32 BuildingCount = 0;
		int32 PoiCount = 0;
	};

	struct FPendingTile
	{
		UE::Tasks::TTask<TSharedPtr<FOsmTileData>> Task;
		// Set when the tile isn't wanted any more: the load stops at its next check
		TSharedRef<std::atomic<bool>> Cancelled = MakeShared<std::atomic<bool>>(false);
	};

	// A database file holding part of the map, and the lat/lon box it covers (half-open)
	struct FMapRegion
	{
		FString Path;
		double MinLat = 0.0;
		double MaxLat = 0.0;
		double MinLon = 0.0;
		double MaxLon = 0.0;
	};

	// What should show at a camera height
	struct FTileVisibility
	{
		int32 Lod = 3;
		EOsmTileLayer Layer = EOsmTileLayer::Detail;
		bool bBuildings = true;
		bool bPois = true;

		bool operator==(const FTileVisibility& Other) const
		{
			return Lod == Other.Lod && Layer == Other.Layer && bBuildings == Other.bBuildings && bPois == Other.bPois;
		}
	};

	bool InitOrigin();
	// Database path that opens (the original, or the copy under Saved), resolved once on the game thread
	FString ResolveOpenablePath() const;
	// OpenablePath, or resolved now if the map hasn't been opened yet (e.g. a marker asking before BeginPlay)
	FString GetOpenablePath() const;

	// The index's regions table, each resolved to a file that opens; bOutSplit false and
	// the index itself, covering everything, for a map in one file
	TArray<FMapRegion> ReadRegions(const FString& IndexPath, bool& bOutSplit) const;
	// Regions, or read now if the map hasn't been opened yet
	TArray<FMapRegion> GetRegions() const;
	// For a map in one file: DataBounds from its road nodes. False if it can't be opened.
	bool ReadNodeBounds();

	// Camera position and the screen corners' ray directions, in actor space. False without a player camera (editor
	// viewport); OutCornerDirections is empty if the viewport can't be read.
	bool GetView(FVector& OutCameraLocal, TArray<FVector>& OutCornerDirections) const;

	void UpdateTiles();
	void UploadFinishedTiles();
	// Turns a loaded tile into meshes
	void UploadTile(const FTileKey& Key, const FOsmTileData& Data);
	void UnloadTile(const FTileKey& Key);
	void UnloadAllTiles();
	// Stops and forgets the tile loads still running
	void CancelPendingTiles();
	// What should show at the camera's height now
	FTileVisibility GetTileVisibility() const;
	// Shows each loaded tile's parts for the camera height, when that changes
	void UpdateTileVisibility();
	void ApplyTileVisibility(const FTileKey& Key, FLoadedTile& Tile, const FTileVisibility& Visibility) const;
	// Recounts the Drawn* stats from the loaded tiles
	void CountDrawn();
	FOsmTileRequest MakeTileRequest(const FTileKey& Key) const;
	double TileSizeCm(EOsmTileLayer Layer) const;

	void RebuildGroundMesh();
	// Uploads sections as Mesh's sections FirstSection, FirstSection + 1, ...; returns the section index of each
	TArray<int32> UploadSections(UProceduralMeshComponent* Mesh, const TMap<uint32, FOsmMeshSection>& Sections, int32 FirstSection = 0);
	UProceduralMeshComponent* MakeTileMesh(bool bCastShadow);
	UMaterialInstanceDynamic* GetColorMaterial(const FLinearColor& Color);

	int32 LodLevel(float AltM) const;

	// With LogOsmMap at Verbose: logs the frame cost and what the map draws every 2 s
	void LogStatsIfVerbose(float DeltaTime);

	// Base material with a "Color" parameter; each colour gets one dynamic instance
	UPROPERTY()
	TObjectPtr<UMaterialInterface> BaseMaterial;

	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<UMaterialInstanceDynamic>> ColorMaterials;

	// See GetDataBounds; read when the database is opened
	FBox DataBounds = FBox(ForceInit);
	// The DatabaseFile that opens (see ResolveOpenablePath): the whole map, or the index of a map split into regions
	FString OpenablePath;
	TArray<FMapRegion> Regions;

	// LogStatsIfVerbose's running averages
	double StatsReportSeconds = 0.0;
	double StatsFrameMsSum = 0.0;
	int32 StatsFrames = 0;

	bool bRefInitialised = false;
	// Set when the database can't be opened, so it isn't retried (and logged) every tick
	bool bInitFailed = false;

	TMap<FTileKey, FLoadedTile> Tiles;
	TMap<FTileKey, FPendingTile> PendingTiles;
	// The last tile load started: the next one waits for it, so loads run one at a time without holding a worker
	// thread blocked on the database lock
	UE::Tasks::TTask<TSharedPtr<FOsmTileData>> LastTileLoad;
	// After a tile couldn't be loaded (the database didn't open), none is started before this time (FPlatformTime)
	double TileRetrySeconds = 0.0;
	bool bLoggedTileFailure = false;
	// Tiles of each layer that may stay loaded (inclusive, see TilesCovering); unset when the layer isn't wanted
	TOptional<FIntRect> KeepTiles[static_cast<int32>(EOsmTileLayer::Count)];
	float TimeSinceLastCheck = 0.f;
	// What UpdateTileVisibility last applied
	TOptional<FTileVisibility> AppliedVisibility;
	float LastAltitudeM = 0.f;
};
