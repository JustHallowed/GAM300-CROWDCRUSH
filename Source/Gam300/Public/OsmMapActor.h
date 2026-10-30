// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "UObject/ObjectSaveContext.h"
#include "OsmMapActor.generated.h"

class FSQLiteDatabase;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UProceduralMeshComponent;

// Geometry of one colour, uploaded as one mesh section (one draw call)
struct FOsmMeshSection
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

/**
 * OpenStreetMap streets: roads, extruded buildings and POIs. Used as the station map (/Game/OSM/StationMap); it can
 * also be put around a hand-built station, with ExcludedBuildingIds and StationCutout hiding OSM's own station.
 *
 * Ported from Prof Parminder's map viewer (geomapr, MapViewerUnreal, AMapViewActor, Phase 6). It reads the same
 * SQLite database (map_extended.db) with the same R-tree queries, re-queries only when the camera leaves the cached
 * area, and changes road detail with camera height.
 *
 * Changes from the prof's version:
 * - The database is found relative to Content/OsmData, which is staged as a loose file in the .exe.
 * - The map origin is a fixed latitude/longitude (OriginLat/OriginLon) instead of the first node in the database.
 * - All geometry is in actor space: move and rotate the actor to line the map up with the station.
 * - Roads and POIs are procedural meshes instead of debug lines, which Shipping builds don't draw.
 * - A ground plane, with an optional hole for a hand-built station (StationCutout).
 * - ExcludedBuildingIds and StationCutout can remove OSM's own station so it doesn't overlap a hand-built one.
 * - If the database can't be opened where it is (a folder the user can't write to), a copy under Saved is used.
 *
 * The map is scenery only: no collision, and it never affects the navmesh, so the crowd and the station's navmesh
 * are unchanged. Local axes: +X = north, +Y = east, Z = 0 is street level.
 */
UCLASS()
class GAM300_API AOsmMapActor : public AActor
{
	GENERATED_BODY()

public:
	AOsmMapActor();

	// Map database. A relative path is under Content/OsmData; an absolute path is used as is.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map")
	FString DatabaseFile = TEXT("map_extended.db");

	// Latitude/longitude placed at the actor's location (default: centre of Punggol MRT's OSM footprint)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map")
	double OriginLat = 1.4051537;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map")
	double OriginLon = 103.9023709;

	// OSM building ids that are never drawn, e.g. 35091648 (Punggol MRT) when a hand-built station replaces it
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Station")
	TArray<int64> ExcludedBuildingIds;

	// Where a hand-built station is, in actor space (cm). Buildings centred inside it and roads crossing it aren't
	// drawn, and the ground has a hole there. Off on the station map.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Station")
	bool bUseStationCutout = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Station", meta = (EditCondition = "bUseStationCutout"))
	FBox StationCutout = FBox(FVector(-12600.0, -7900.0, -10000.0), FVector(12600.0, 7900.0, 10000.0));

	// Half the size of the ground square around the actor, in metres. 0 = no ground.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Ground", meta = (ClampMin = "0"))
	float GroundHalfSizeM = 1500.f;

	// Ground height in cm, below street level so it doesn't flicker against floors or a landscape at Z = 0
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Ground")
	float GroundOffsetCm = -30.f;

	// Extra area queried around the view, so small camera moves don't hit the database again
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Cache", meta = (ClampMin = "0"))
	float CacheMargin = 0.20f;

	// How often the camera position is checked for a new query, in seconds
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Cache", meta = (ClampMin = "0"))
	float CheckIntervalSeconds = 0.1f;

	// Half the queried area around the camera is the camera height, but at least this many metres
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Cache", meta = (ClampMin = "100"))
	float MinViewRadiusM = 600.f;

	// Half the area shown in the editor viewport (not playing), in metres
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Map|Editor", meta = (ClampMin = "100"))
	float EditorViewRadiusM = 1500.f;

	// Camera heights (metres above the map) where road detail drops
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

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map")
	TObjectPtr<UProceduralMeshComponent> RoadMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map")
	TObjectPtr<UProceduralMeshComponent> BuildingMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map")
	TObjectPtr<UProceduralMeshComponent> PoiMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map|Stats")
	int32 QueryCount = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map|Stats")
	int32 DrawnSegmentCount = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map|Stats")
	int32 TotalSegmentCount = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map|Stats")
	int32 BuildingCount = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Map|Stats")
	int32 PoiCount = 0;

	// Full path of the database file that is opened
	UFUNCTION(BlueprintPure, Category = "Map")
	FString GetDatabaseFullPath() const;

	// Actor-space position (cm) of a latitude/longitude, and back
	UFUNCTION(BlueprintPure, Category = "Map")
	FVector GeoToLocal(double Lat, double Lon) const;

	UFUNCTION(BlueprintPure, Category = "Map")
	void LocalToGeo(const FVector& Local, double& OutLat, double& OutLon) const;

	// World-space corners of an OSM building's footprint at street level (closing corner removed).
	// False if the building isn't in the database.
	UFUNCTION(BlueprintCallable, Category = "Map")
	bool GetBuildingFootprint(int64 BuildingId, TArray<FVector>& OutWorldPoints) const;

protected:
	virtual void BeginPlay() override;
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void Tick(float DeltaTime) override;
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }
	virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	struct FRoadRow
	{
		int64 RoadId = 0;
		int32 Sequence = 0;
		FString HighwayType;
		double Lat = 0.0;
		double Lon = 0.0;
	};

	// One vertex of a building polygon; rows are grouped by BuildingId, in sequence order
	struct FBuildingRow
	{
		int64 BuildingId = 0;
		FString BuildingType;
		double Lat = 0.0;
		double Lon = 0.0;
	};

	struct FPoiRow
	{
		double Lat = 0.0;
		double Lon = 0.0;
		FString PoiType;
	};

	bool InitOrigin();
	void RequestFullRefresh();
	// The prof's three-layer dirty-flag check: re-query the layers the view has left, then redraw
	void UpdateMap();

	// Camera position in actor space; false when there is no player camera (editor viewport)
	bool GetViewLocation(FVector& OutLocal) const;
	float GetCameraAltitudeM() const;
	void GetCameraGeoBounds(double& OutMinLon, double& OutMaxLon, double& OutMinLat, double& OutMaxLat) const;

	void QueryAndStore(double MinLon, double MaxLon, double MinLat, double MaxLat);
	void QueryAndStoreBuildings(double MinLon, double MaxLon, double MinLat, double MaxLat);
	void QueryAndStorePOIs(double MinLon, double MaxLon, double MinLat, double MaxLat);

	void RedrawAll(float AltitudeM);
	void RebuildGroundMesh();
	void RebuildRoadMesh(float AltitudeM);
	void RebuildBuildingMesh();
	void RebuildPoiMesh();
	void ClearAllMeshes();

	bool IsInCutout(const FVector& Local) const;
	void UploadSections(UProceduralMeshComponent* Mesh, TMap<uint32, FOsmMeshSection>& Sections);
	UMaterialInstanceDynamic* GetColorMaterial(const FLinearColor& Color);

	static FLinearColor RoadTypeColor(const FString& Type);
	static float RoadWidthCm(const FString& Type);
	int32 LodLevel(float AltM) const;
	bool IsTypeVisible(const FString& Type, float AltM) const;

	static FLinearColor BuildingColor(const FString& Type);
	// A type-based guess: the database has no building:levels yet
	static float BuildingHeightCm(const FString& Type);

	// Opens the database read-only, falling back to a copy under Saved/OsmData (see the .cpp)
	bool OpenDatabase(FSQLiteDatabase& Db) const;

	// Base material with a "Color" parameter; each colour gets one dynamic instance
	UPROPERTY()
	TObjectPtr<UMaterialInterface> BaseMaterial;

	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<UMaterialInstanceDynamic>> ColorMaterials;

	bool bRefInitialised = false;
	// Set when the database can't be opened, so it isn't retried (and logged) every tick
	bool bInitFailed = false;

	// Road dirty-flag cache
	double CacheMinLon = 0.0, CacheMaxLon = 0.0;
	double CacheMinLat = 0.0, CacheMaxLat = 0.0;
	bool bNeedsRefresh = true;
	float TimeSinceLastCheck = 0.f;
	float LastDrawAltitudeM = -1.f;
	TArray<FRoadRow> CachedRows;

	// Building dirty-flag cache
	double BldCacheMinLon = 0.0, BldCacheMaxLon = 0.0;
	double BldCacheMinLat = 0.0, BldCacheMaxLat = 0.0;
	bool bBldNeedsRefresh = true;
	TArray<FBuildingRow> CachedBuildings;

	// POI dirty-flag cache
	double PoiCacheMinLon = 0.0, PoiCacheMaxLon = 0.0;
	double PoiCacheMinLat = 0.0, PoiCacheMaxLat = 0.0;
	bool bPoiNeedsRefresh = true;
	TArray<FPoiRow> CachedPOIs;
};
