// Fill out your copyright notice in the Description page of Project Settings.


#include "OsmMapActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "OsmDatabase.h"
#include "OsmMapLog.h"
#include "OsmProjection.h"
#include "ProceduralMeshComponent.h"
#include "SQLiteDatabase.h"
#include "SQLitePreparedStatement.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY(LogOsmMap);

namespace
{
	// The folder under Content that holds the database (staged as a loose file in the .exe)
	const TCHAR* DataFolder = TEXT("OsmData");


	// BasicShapeMaterial's colour parameter
	const FName ColorParam(TEXT("Color"));

	int32 LayerIndex(EOsmTileLayer Layer)
	{
		return static_cast<int32>(Layer);
	}
}

// Higher camera = more zoomed out = lower level
int32 AOsmMapActor::LodLevel(float AltM) const
{
	if (AltM > Lod0AltM) return 0;
	if (AltM > Lod1AltM) return 1;
	if (AltM > Lod2AltM) return 2;
	return 3;
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------

AOsmMapActor::AOsmMapActor()
{
	PrimaryActorTick.bCanEverTick = true;
	// The layout editor lets the camera fly while the game is paused, so keep streaming the map then too
	PrimaryActorTick.bTickEvenWhenPaused = true;

	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	GroundMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("GroundMesh"));
	GroundMesh->SetupAttachment(RootComponent);
	// Scenery only: nothing collides with the map and it never changes the navmesh
	GroundMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	GroundMesh->SetCanEverAffectNavigation(false);
	// Flat surfaces don't need shadows
	GroundMesh->SetCastShadow(false);

	// Hard reference, so it's cooked into the .exe. It has a "Color" parameter.
	static ConstructorHelpers::FObjectFinder<UMaterial> MaterialFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial"));
	if (MaterialFinder.Succeeded())
	{
		BaseMaterial = MaterialFinder.Object;
	}
}

FString AOsmMapActor::GetDatabaseFullPath() const
{
	return ResolveDatabasePath(DatabaseFile);
}

FString AOsmMapActor::ResolveDatabasePath(const FString& File)
{
	FString Path = File;
	if (FPaths::IsRelative(Path))
	{
		Path = FPaths::ProjectContentDir() / DataFolder / Path;
	}
	return FPaths::ConvertRelativePathToFull(Path);
}

FString AOsmMapActor::ResolveOpenablePath() const
{
	return OsmDatabase::OpenableFile(GetDatabaseFullPath(), FPaths::ProjectSavedDir() / DataFolder);
}

FString AOsmMapActor::GetOpenablePath() const
{
	return OpenablePath.IsEmpty() ? ResolveOpenablePath() : OpenablePath;
}

TArray<AOsmMapActor::FMapRegion> AOsmMapActor::ReadRegions(const FString& IndexPath, bool& bOutSplit) const
{
	TArray<FMapRegion> Found;
	bOutSplit = false;
	OsmDatabase::WithDatabase(IndexPath, [&Found, &bOutSplit](FSQLiteDatabase& Db)
	{
		if (!OsmDatabase::HasTable(Db, TEXT("regions"))) return;
		bOutSplit = true;
		FSQLitePreparedStatement St(Db, TEXT("SELECT file, min_lat, max_lat, min_lon, max_lon FROM regions ORDER BY region_id"));
		while (St.Step() == ESQLitePreparedStatementStepResult::Row)
		{
			FMapRegion& Region = Found.AddDefaulted_GetRef();
			St.GetColumnValueByIndex(0, Region.Path);
			St.GetColumnValueByIndex(1, Region.MinLat);
			St.GetColumnValueByIndex(2, Region.MaxLat);
			St.GetColumnValueByIndex(3, Region.MinLon);
			St.GetColumnValueByIndex(4, Region.MaxLon);
		}
	});
	if (!bOutSplit)
	{
		// One file with everything
		return { FMapRegion{ IndexPath, -90.0, 90.0, -180.0, 180.0 } };
	}

	// Region files are named relative to the index (the original, not a copy under Saved)
	const FString Folder = FPaths::GetPath(GetDatabaseFullPath());
	for (int32 Index = Found.Num() - 1; Index >= 0; --Index)
	{
		const FString File = Folder / Found[Index].Path;
		Found[Index].Path = OsmDatabase::OpenableFile(File, FPaths::ProjectSavedDir() / DataFolder);
		if (Found[Index].Path.IsEmpty())
		{
			UE_LOG(LogOsmMap, Error, TEXT("OsmMapActor: region file %s of %s can't be opened; that part of the map is empty"), *File, *IndexPath);
			Found.RemoveAt(Index);
		}
	}
	return Found;
}

TArray<AOsmMapActor::FMapRegion> AOsmMapActor::GetRegions() const
{
	if (bRefInitialised) return Regions;
	bool bSplit = false;
	return ReadRegions(GetOpenablePath(), bSplit);
}

FVector AOsmMapActor::GeoToLocal(double Lat, double Lon) const
{
	return OsmProjection::GeoToLocal(Lat, Lon, OriginLat, OriginLon);
}

void AOsmMapActor::LocalToGeo(const FVector& Local, double& OutLat, double& OutLon) const
{
	OsmProjection::LocalToGeo(Local, OriginLat, OriginLon, OutLat, OutLon);
}

bool AOsmMapActor::GetBuildingFootprint(int64 BuildingId, TArray<FVector>& OutWorldPoints) const
{
	OutWorldPoints.Reset();
	// The index first: a split map's index has the stations' buildings, which is what markers ask for. Then the regions:
	// a building is in one, which isn't known from its id, so each is asked until it's found.
	const FString IndexPath = GetOpenablePath();
	TArray<FString> Paths = { IndexPath };
	auto AddRegions = [this, &Paths, &IndexPath]()
	{
		for (const FMapRegion& Region : GetRegions())
		{
			if (Region.Path != IndexPath) Paths.Add(Region.Path);
		}
	};
	for (int32 PathIndex = 0; PathIndex < Paths.Num(); ++PathIndex)
	{
		OsmDatabase::WithDatabase(Paths[PathIndex], [&](FSQLiteDatabase& Db)
		{
			FSQLitePreparedStatement St(Db, TEXT("SELECT lat, lon FROM building_nodes WHERE building_id = ? ORDER BY sequence"));
			St.SetBindingValueByIndex(1, BuildingId);
			while (St.Step() == ESQLitePreparedStatementStepResult::Row)
			{
				double Lat = 0.0, Lon = 0.0;
				St.GetColumnValueByIndex(0, Lat);
				St.GetColumnValueByIndex(1, Lon);
				OutWorldPoints.Add(GetActorTransform().TransformPosition(GeoToLocal(Lat, Lon)));
			}
		});
		if (OutWorldPoints.Num() > 0) break;
		if (PathIndex == 0) AddRegions();
	}
	OsmTiles::DropClosingNode(OutWorldPoints);
	return OutWorldPoints.Num() >= 3;
}

bool AOsmMapActor::GetStations(TArray<FOsmStation>& OutStations) const
{
	OutStations.Reset();
	return OsmDatabase::WithDatabase(GetOpenablePath(), [&](FSQLiteDatabase& Db)
	{
		if (!OsmDatabase::HasTable(Db, TEXT("stations"))) return;
		FSQLitePreparedStatement St(Db,
			TEXT("SELECT station_id, osm_type, osm_id, name, ref, lat, lon, building_id FROM stations ORDER BY station_id"));
		while (St.Step() == ESQLitePreparedStatementStepResult::Row)
		{
			FOsmStation& Station = OutStations.AddDefaulted_GetRef();
			double Lat = 0.0, Lon = 0.0;
			St.GetColumnValueByIndex(0, Station.Id);
			St.GetColumnValueByIndex(1, Station.OsmType);
			St.GetColumnValueByIndex(2, Station.OsmId);
			St.GetColumnValueByIndex(3, Station.Name);
			St.GetColumnValueByIndex(4, Station.Ref);
			St.GetColumnValueByIndex(5, Lat);
			St.GetColumnValueByIndex(6, Lon);
			St.GetColumnValueByIndex(7, Station.BuildingId);
			Station.Location = GetActorTransform().TransformPosition(GeoToLocal(Lat, Lon));
		}
	});
}

bool AOsmMapActor::GetStationOutline(int64 StationId, TArray<FVector>& OutWorldPoints) const
{
	OutWorldPoints.Reset();
	OsmDatabase::WithDatabase(GetOpenablePath(), [&](FSQLiteDatabase& Db)
	{
		if (!OsmDatabase::HasTable(Db, TEXT("station_nodes"))) return;
		FSQLitePreparedStatement St(Db, TEXT("SELECT lat, lon FROM station_nodes WHERE station_id = ? ORDER BY sequence"));
		St.SetBindingValueByIndex(1, StationId);
		while (St.Step() == ESQLitePreparedStatementStepResult::Row)
		{
			double Lat = 0.0, Lon = 0.0;
			St.GetColumnValueByIndex(0, Lat);
			St.GetColumnValueByIndex(1, Lon);
			OutWorldPoints.Add(GetActorTransform().TransformPosition(GeoToLocal(Lat, Lon)));
		}
	});
	return OutWorldPoints.Num() >= 3;
}

bool AOsmMapActor::GetDataBounds(FBox& OutLocalBounds) const
{
	OutLocalBounds = DataBounds;
	return DataBounds.IsValid != 0;
}

bool AOsmMapActor::ReadNodeBounds()
{
	return OsmDatabase::WithDatabase(OpenablePath, [this](FSQLiteDatabase& Db)
	{
		FSQLitePreparedStatement St(Db,
			TEXT("SELECT COUNT(*), MIN(min_lat), MAX(max_lat), MIN(min_lon), MAX(max_lon) FROM nodes_rtree"));
		int64 NodeCount = 0;
		// With no nodes MIN/MAX are NULL, which would read as lat/lon 0 and stretch the ground to the equator
		if (St.Step() == ESQLitePreparedStatementStepResult::Row && St.GetColumnValueByIndex(0, NodeCount) && NodeCount > 0)
		{
			double MinLat = 0.0, MaxLat = 0.0, MinLon = 0.0, MaxLon = 0.0;
			St.GetColumnValueByIndex(1, MinLat);
			St.GetColumnValueByIndex(2, MaxLat);
			St.GetColumnValueByIndex(3, MinLon);
			St.GetColumnValueByIndex(4, MaxLon);
			DataBounds += GeoToLocal(MinLat, MinLon);
			DataBounds += GeoToLocal(MaxLat, MaxLon);
		}
	});
}

TArray<FString> AOsmMapActor::RegionFilesOverlapping(double MinLat, double MaxLat, double MinLon, double MaxLon) const
{
	TArray<FString> Paths;
	for (const FMapRegion& Region : Regions)
	{
		if (Region.MaxLat >= MinLat && Region.MinLat <= MaxLat && Region.MaxLon >= MinLon && Region.MinLon <= MaxLon)
		{
			Paths.Add(Region.Path);
		}
	}
	return Paths;
}

bool AOsmMapActor::InitOrigin()
{
	OpenablePath = ResolveOpenablePath();
	bool bSplit = false;
	Regions = OpenablePath.IsEmpty() ? TArray<FMapRegion>() : ReadRegions(OpenablePath, bSplit);

	// Area covered by the data, for the ground and the tiles: the regions of a split map, or else the road nodes, which
	// reach furthest (buildings and POIs lie inside them)
	DataBounds.Init();
	if (bSplit)
	{
		for (const FMapRegion& Region : Regions)
		{
			DataBounds += GeoToLocal(Region.MinLat, Region.MinLon);
			DataBounds += GeoToLocal(Region.MaxLat, Region.MaxLon);
		}
	}
	const bool bOpened = !OpenablePath.IsEmpty() && (bSplit || ReadNodeBounds());
	if (!bOpened)
	{
		UE_LOG(LogOsmMap, Error, TEXT("OsmMapActor: cannot open %s"), *GetDatabaseFullPath());
		bInitFailed = true;
		return false;
	}

	bRefInitialised = true;
	bInitFailed = false;
	TimeSinceLastCheck = CheckIntervalSeconds;
	TileRetrySeconds = 0.0;
	bLoggedTileFailure = false;
	RebuildGroundMesh();
	UE_LOG(LogOsmMap, Log, TEXT("OsmMapActor: opened %s (%d region%s), origin (%.6f, %.6f)"), *OpenablePath, Regions.Num(),
		Regions.Num() == 1 ? TEXT("") : TEXT("s"), OriginLat, OriginLon);
	return true;
}

void AOsmMapActor::BeginPlay()
{
	Super::BeginPlay();

	CancelPendingTiles();
	UnloadAllTiles();
	bRefInitialised = false;
	InitOrigin();
}

void AOsmMapActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	CancelPendingTiles();
	UnloadAllTiles();
	Super::EndPlay(EndPlayReason);
}

// Editor preview: build the map as soon as the actor is placed or a property changes; Tick loads the tiles. Moving
// the actor doesn't reload, because the map is built in actor space.
void AOsmMapActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	const UWorld* World = GetWorld();
	if (!World || World->IsGameWorld() || bRefInitialised || bInitFailed)
	{
		return;
	}
	InitOrigin();
}

#if WITH_EDITOR
void AOsmMapActor::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	// Rebuild from scratch on any change; Super re-runs the construction script
	CancelPendingTiles();
	UnloadAllTiles();
	bRefInitialised = false;
	bInitFailed = false;
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

// The map is rebuilt from the database whenever it's needed, so don't save the generated geometry or materials
// into the level (it would add megabytes to the actor file on every save). Tile meshes are transient anyway.
void AOsmMapActor::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	CancelPendingTiles();
	UnloadAllTiles();
	GroundMesh->ClearAllMeshSections();
	GroundMesh->EmptyOverrideMaterials();
	bRefInitialised = false;
	Super::PreSave(ObjectSaveContext);
}

void AOsmMapActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (!bRefInitialised && (bInitFailed || !InitOrigin()))
	{
		return;
	}

	UploadFinishedTiles();

	TimeSinceLastCheck += DeltaTime;
	if (TimeSinceLastCheck >= CheckIntervalSeconds)
	{
		TimeSinceLastCheck = 0.f;
		UpdateTiles();
	}
	UpdateTileVisibility();

	LogStatsIfVerbose(DeltaTime);
}

// The frame cost (what stat unit shows) and what the map draws, every 2 s, so it can be measured from the log (e.g. in
// a packaged build, or by a tool that can't read the screen)
void AOsmMapActor::LogStatsIfVerbose(float DeltaTime)
{
	if (!UE_LOG_ACTIVE(LogOsmMap, Verbose) || !GetWorld() || !GetWorld()->IsGameWorld()) return;

	StatsFrameMsSum += DeltaTime * 1000.0;
	++StatsFrames;
	const double NowSeconds = FPlatformTime::Seconds();
	if (StatsReportSeconds == 0.0)
	{
		StatsReportSeconds = NowSeconds;
	}
	if (NowSeconds - StatsReportSeconds < 2.0) return;

	UE_LOG(LogOsmMap, Verbose,
		TEXT("OsmMapActor stats: frame %.1f ms average over %d frames; %.0f m up, %d tiles, drawing %d road segments, %d buildings, %d POIs"),
		StatsFrameMsSum / FMath::Max(StatsFrames, 1), StatsFrames, LastAltitudeM, LoadedTileCount, DrawnSegmentCount, DrawnBuildingCount, DrawnPoiCount);
	StatsReportSeconds = NowSeconds;
	StatsFrameMsSum = 0.0;
	StatsFrames = 0;
}

// ---------------------------------------------------------------------------
// Tiles: which ones
// ---------------------------------------------------------------------------

bool AOsmMapActor::GetView(FVector& OutCameraLocal, TArray<FVector>& OutCornerDirections) const
{
	OutCornerDirections.Reset();
	const UWorld* World = GetWorld();
	const APlayerController* PC = (World && World->IsGameWorld()) ? World->GetFirstPlayerController() : nullptr;
	if (!PC || !PC->PlayerCameraManager)
	{
		return false;
	}
	const FTransform& ToWorld = GetActorTransform();
	OutCameraLocal = ToWorld.InverseTransformPosition(PC->PlayerCameraManager->GetCameraLocation());

	int32 SizeX = 0, SizeY = 0;
	PC->GetViewportSize(SizeX, SizeY);
	if (SizeX <= 0 || SizeY <= 0)
	{
		return true;
	}
	for (const FVector2D Corner : { FVector2D(0, 0), FVector2D(SizeX, 0), FVector2D(SizeX, SizeY), FVector2D(0, SizeY) })
	{
		FVector Origin, Direction;
		if (!PC->DeprojectScreenPositionToWorld(Corner.X, Corner.Y, Origin, Direction))
		{
			OutCornerDirections.Reset();
			return true;
		}
		OutCornerDirections.Add(ToWorld.InverseTransformVectorNoScale(Direction));
	}
	return true;
}

TArray<FVector2D> AOsmMapActor::GroundFootprint(const FVector& Camera, TConstArrayView<FVector> CornerDirections, double MaxDistanceCm)
{
	TArray<FVector2D> Points;
	Points.Add(FVector2D(Camera.X, Camera.Y));
	for (const FVector& RawDirection : CornerDirections)
	{
		const FVector Direction = RawDirection.GetSafeNormal();
		// Distance along the ray to the ground (Z = 0), if it goes down to it
		const double ToGround = Direction.Z < -UE_KINDA_SMALL_NUMBER ? -Camera.Z / Direction.Z : TNumericLimits<double>::Max();
		const FVector Point = Camera + Direction * FMath::Min(ToGround, MaxDistanceCm);
		Points.Add(FVector2D(Point.X, Point.Y));
	}
	return Points;
}

FIntRect AOsmMapActor::TilesCovering(TConstArrayView<FVector2D> Points, double TileSizeCm, int32 MarginTiles)
{
	if (Points.IsEmpty()) return FIntRect();
	FBox2D Box(ForceInit);
	for (const FVector2D& Point : Points) Box += Point;
	return FIntRect(
		FMath::FloorToInt32(Box.Min.X / TileSizeCm) - MarginTiles, FMath::FloorToInt32(Box.Min.Y / TileSizeCm) - MarginTiles,
		FMath::FloorToInt32(Box.Max.X / TileSizeCm) + MarginTiles, FMath::FloorToInt32(Box.Max.Y / TileSizeCm) + MarginTiles);
}

double AOsmMapActor::TileSizeCm(EOsmTileLayer Layer) const
{
	return (Layer == EOsmTileLayer::Detail ? TileSizeM : OverviewTileSizeM) * 100.0;
}

void AOsmMapActor::UpdateTiles()
{
	FVector Camera = FVector::ZeroVector;
	TArray<FVector> Corners;
	const bool bHasCamera = GetView(Camera, Corners);
	LastAltitudeM = bHasCamera ? FMath::Max(Camera.Z / 100.0, 0.0) : 0.f;

	TArray<FVector2D> Footprint;
	if (Corners.Num() == 4)
	{
		Footprint = GroundFootprint(Camera, Corners, MaxViewDistanceM * 100.0);
	}
	else
	{
		// No view to read (editor viewport, or no game viewport): a square around the camera (or the actor)
		const double Half = (bHasCamera ? FMath::Max<double>(LastAltitudeM, MinViewRadiusM) : EditorViewRadiusM) * 100.0;
		Footprint = { FVector2D(Camera.X - Half, Camera.Y - Half), FVector2D(Camera.X + Half, Camera.Y + Half) };
	}
	FVector2D FootprintCentre = FVector2D::ZeroVector;
	for (const FVector2D& Point : Footprint) FootprintCentre += Point;
	FootprintCentre /= Footprint.Num();

	// Both layers are loaded near the switch height, so neither pops in empty when it's crossed
	constexpr float LayerOverlap = 1.25f;
	auto IsLayerWanted = [this](EOsmTileLayer Layer)
	{
		return Layer == EOsmTileLayer::Detail ? LastAltitudeM <= Lod2AltM * LayerOverlap : LastAltitudeM > Lod2AltM / LayerOverlap;
	};

	struct FCandidate
	{
		FTileKey Key;
		double DistSq;
	};
	TArray<FCandidate> ToLoad;
	for (const EOsmTileLayer Layer : { EOsmTileLayer::Overview, EOsmTileLayer::Detail })
	{
		TOptional<FIntRect>& Keep = KeepTiles[LayerIndex(Layer)];
		if (!IsLayerWanted(Layer) || !DataBounds.IsValid)
		{
			Keep.Reset();
			continue;
		}
		const double Size = TileSizeCm(Layer);
		const FIntRect DataTiles = TilesCovering({ FVector2D(DataBounds.Min), FVector2D(DataBounds.Max) }, Size, 0);
		FIntRect View = TilesCovering(Footprint, Size, 1);
		View.Min = View.Min.ComponentMax(DataTiles.Min);
		View.Max = View.Max.ComponentMin(DataTiles.Max);
		// Tiles stay loaded one tile beyond the view, so small moves don't unload and reload them
		Keep = FIntRect(View.Min - FIntPoint(1, 1), View.Max + FIntPoint(1, 1));

		for (int32 X = View.Min.X; X <= View.Max.X; ++X)
		{
			for (int32 Y = View.Min.Y; Y <= View.Max.Y; ++Y)
			{
				const FTileKey Key{ Layer, FIntPoint(X, Y) };
				if (Tiles.Contains(Key) || PendingTiles.Contains(Key)) continue;
				const FVector2D Centre((X + 0.5) * Size, (Y + 0.5) * Size);
				ToLoad.Add({ Key, FVector2D::DistSquared(Centre, FootprintCentre) });
			}
		}
	}

	// Unload what's out of reach, and stop loading it
	auto IsKept = [this](const FTileKey& Key)
	{
		const TOptional<FIntRect>& Keep = KeepTiles[LayerIndex(Key.Layer)];
		return Keep && Key.Index.X >= Keep->Min.X && Key.Index.X <= Keep->Max.X && Key.Index.Y >= Keep->Min.Y && Key.Index.Y <= Keep->Max.Y;
	};
	TArray<FTileKey> ToUnload;
	for (const TPair<FTileKey, FLoadedTile>& Tile : Tiles)
	{
		if (!IsKept(Tile.Key)) ToUnload.Add(Tile.Key);
	}
	for (const FTileKey& Key : ToUnload)
	{
		UnloadTile(Key);
	}
	if (ToUnload.Num() > 0)
	{
		CountDrawn();
	}
	for (auto It = PendingTiles.CreateIterator(); It; ++It)
	{
		if (!IsKept(It.Key()))
		{
			It.Value().Cancelled->store(true);
			It.RemoveCurrent();
		}
	}

	// After a failed load, wait a little before trying again
	if (FPlatformTime::Seconds() < TileRetrySeconds) return;

	// Nearest the middle of the view first. Each load waits for the one before it: they'd only queue on the database
	// lock otherwise, holding worker threads.
	ToLoad.Sort([](const FCandidate& A, const FCandidate& B) { return A.DistSq < B.DistSq; });
	for (const FCandidate& Candidate : ToLoad)
	{
		if (PendingTiles.Num() >= MaxTileLoadsInFlight) break;
		const FOsmTileRequest Request = MakeTileRequest(Candidate.Key);
		FPendingTile Pending;
		const TSharedRef<std::atomic<bool>> Cancelled = Pending.Cancelled;
		auto Load = [Request, Cancelled]() { return OsmTiles::BuildTileData(Request, &Cancelled.Get()); };
		Pending.Task = LastTileLoad.IsValid()
			? UE::Tasks::Launch(UE_SOURCE_LOCATION, MoveTemp(Load), UE::Tasks::Prerequisites(LastTileLoad), UE::Tasks::ETaskPriority::BackgroundNormal)
			: UE::Tasks::Launch(UE_SOURCE_LOCATION, MoveTemp(Load), UE::Tasks::ETaskPriority::BackgroundNormal);
		LastTileLoad = Pending.Task;
		PendingTiles.Add(Candidate.Key, MoveTemp(Pending));
	}
}

FOsmTileRequest AOsmMapActor::MakeTileRequest(const FTileKey& Key) const
{
	const double Size = TileSizeCm(Key.Layer);
	FOsmTileRequest Request;
	Request.OriginLat = OriginLat;
	Request.OriginLon = OriginLon;
	Request.Layer = Key.Layer;
	LocalToGeo(FVector(Key.Index.X * Size, Key.Index.Y * Size, 0.0), Request.MinLat, Request.MinLon);
	LocalToGeo(FVector((Key.Index.X + 1) * Size, (Key.Index.Y + 1) * Size, 0.0), Request.MaxLat, Request.MaxLon);
	Request.DatabasePaths = RegionFilesOverlapping(Request.MinLat, Request.MaxLat, Request.MinLon, Request.MaxLon);
	return Request;
}

void AOsmMapActor::CancelPendingTiles()
{
	for (TPair<FTileKey, FPendingTile>& Pending : PendingTiles)
	{
		Pending.Value.Cancelled->store(true);
	}
	PendingTiles.Empty();
	// It holds the last tile's geometry until the next load
	LastTileLoad = {};
}

// ---------------------------------------------------------------------------
// Tiles: meshes (game thread)
// ---------------------------------------------------------------------------

void AOsmMapActor::UploadFinishedTiles()
{
	int32 Uploaded = 0;
	for (auto It = PendingTiles.CreateIterator(); It && Uploaded < MaxTileUploadsPerFrame; ++It)
	{
		if (!It.Value().Task.IsCompleted()) continue;
		const TSharedPtr<FOsmTileData> Data = It.Value().Task.GetResult();
		const FTileKey Key = It.Key();
		It.RemoveCurrent();
		if (!Data)
		{
			// Only a tile still wanted gets here, so the database didn't open (e.g. another program has it open). The
			// tile is tried again later.
			TileRetrySeconds = FPlatformTime::Seconds() + 2.0;
			if (!bLoggedTileFailure)
			{
				UE_LOG(LogOsmMap, Warning, TEXT("OsmMapActor: can't open the map's database (%s, or one of its region files) to load the map; trying again every 2 s"), *OpenablePath);
				bLoggedTileFailure = true;
			}
			continue;
		}
		UploadTile(Key, *Data);
		++Uploaded;
		// Loading works again, so a later failure is logged again
		bLoggedTileFailure = false;
	}
	if (Uploaded > 0)
	{
		LoadedTileCount = Tiles.Num();
		CountDrawn();
		UE_LOG(LogOsmMap, Verbose, TEXT("OsmMapActor: %d tiles loaded (%d loading), drawing %d road segments, %d buildings, %d POIs at %.0f m"),
			LoadedTileCount, PendingTiles.Num(), DrawnSegmentCount, DrawnBuildingCount, DrawnPoiCount, LastAltitudeM);
	}
}

UProceduralMeshComponent* AOsmMapActor::MakeTileMesh(bool bCastShadow)
{
	UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
	Mesh->SetupAttachment(RootComponent);
	// Scenery only: nothing collides with the map and it never changes the navmesh
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCanEverAffectNavigation(false);
	Mesh->SetCastShadow(bCastShadow);
	Mesh->RegisterComponent();
	return Mesh;
}

void AOsmMapActor::UploadTile(const FTileKey& Key, const FOsmTileData& Data)
{
	UnloadTile(Key);
	FLoadedTile& Tile = Tiles.Add(Key);

	// Flat roads don't need shadows
	Tile.Roads = MakeTileMesh(false);
	int32 NextSection = 0;
	for (int32 Class = 0; Class < FOsmTileData::RoadClassCount; ++Class)
	{
		Tile.RoadSections[Class] = UploadSections(Tile.Roads, Data.Roads[Class], NextSection);
		NextSection += Tile.RoadSections[Class].Num();
		Tile.RoadSegments[Class] = Data.RoadSegments[Class];
	}
	if (Data.BuildingCount > 0)
	{
		Tile.Buildings = MakeTileMesh(true);
		UploadSections(Tile.Buildings, Data.Buildings);
		Tile.BuildingCount = Data.BuildingCount;
	}
	if (Data.PoiCount > 0)
	{
		Tile.Pois = MakeTileMesh(true);
		UploadSections(Tile.Pois, { { 0u, Data.Pois } });
		Tile.PoiCount = Data.PoiCount;
	}
	ApplyTileVisibility(Key, Tile, GetTileVisibility());
}

void AOsmMapActor::UnloadTile(const FTileKey& Key)
{
	FLoadedTile Tile;
	if (!Tiles.RemoveAndCopyValue(Key, Tile)) return;
	for (UProceduralMeshComponent* Mesh : { Tile.Roads.Get(), Tile.Buildings.Get(), Tile.Pois.Get() })
	{
		if (Mesh)
		{
			Mesh->DestroyComponent();
		}
	}
	LoadedTileCount = Tiles.Num();
}

void AOsmMapActor::UnloadAllTiles()
{
	TArray<FTileKey> Keys;
	Tiles.GetKeys(Keys);
	for (const FTileKey& Key : Keys)
	{
		UnloadTile(Key);
	}
	AppliedVisibility.Reset();
	CountDrawn();
}

AOsmMapActor::FTileVisibility AOsmMapActor::GetTileVisibility() const
{
	FTileVisibility Visibility;
	Visibility.Lod = LodLevel(LastAltitudeM);
	Visibility.Layer = LastAltitudeM <= Lod2AltM ? EOsmTileLayer::Detail : EOsmTileLayer::Overview;
	Visibility.bBuildings = LastAltitudeM <= ShowBuildingsAltM;
	Visibility.bPois = LastAltitudeM <= ShowPoisAltM;
	return Visibility;
}

void AOsmMapActor::ApplyTileVisibility(const FTileKey& Key, FLoadedTile& Tile, const FTileVisibility& Visibility) const
{
	const bool bTileShown = Key.Layer == Visibility.Layer;
	Tile.Roads->SetVisibility(bTileShown);
	for (int32 Class = 0; Class < FOsmTileData::RoadClassCount; ++Class)
	{
		for (const int32 Section : Tile.RoadSections[Class])
		{
			Tile.Roads->SetMeshSectionVisible(Section, Class <= Visibility.Lod);
		}
	}
	if (Tile.Buildings) Tile.Buildings->SetVisibility(bTileShown && Visibility.bBuildings);
	if (Tile.Pois) Tile.Pois->SetVisibility(bTileShown && Visibility.bPois);
}

void AOsmMapActor::UpdateTileVisibility()
{
	const FTileVisibility Visibility = GetTileVisibility();
	if (AppliedVisibility && *AppliedVisibility == Visibility) return;
	AppliedVisibility = Visibility;

	for (TPair<FTileKey, FLoadedTile>& Tile : Tiles)
	{
		ApplyTileVisibility(Tile.Key, Tile.Value, Visibility);
	}
	CountDrawn();
}

void AOsmMapActor::CountDrawn()
{
	const FTileVisibility Visibility = GetTileVisibility();
	DrawnSegmentCount = DrawnBuildingCount = DrawnPoiCount = 0;
	for (const TPair<FTileKey, FLoadedTile>& Tile : Tiles)
	{
		if (Tile.Key.Layer != Visibility.Layer) continue;
		for (int32 Class = 0; Class <= FMath::Min(Visibility.Lod, FOsmTileData::RoadClassCount - 1); ++Class)
		{
			DrawnSegmentCount += Tile.Value.RoadSegments[Class];
		}
		DrawnBuildingCount += Visibility.bBuildings ? Tile.Value.BuildingCount : 0;
		DrawnPoiCount += Visibility.bPois ? Tile.Value.PoiCount : 0;
	}
}

// ---------------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------------

UMaterialInstanceDynamic* AOsmMapActor::GetColorMaterial(const FLinearColor& Color)
{
	if (!BaseMaterial) return nullptr;

	const uint32 Key = OsmTiles::ColorKey(Color);
	if (const TObjectPtr<UMaterialInstanceDynamic>* Found = ColorMaterials.Find(Key))
	{
		return *Found;
	}
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(BaseMaterial, this);
	Material->SetVectorParameterValue(ColorParam, Color);
	ColorMaterials.Add(Key, Material);
	return Material;
}

// One mesh section and one material per colour group
TArray<int32> AOsmMapActor::UploadSections(UProceduralMeshComponent* Mesh, const TMap<uint32, FOsmMeshSection>& Sections, int32 FirstSection)
{
	static const TArray<FVector2D> NoUVs;
	static const TArray<FColor> NoColors;
	static const TArray<FProcMeshTangent> NoTangents;

	TArray<int32> Indices;
	int32 SectionIndex = FirstSection;
	for (const TPair<uint32, FOsmMeshSection>& Pair : Sections)
	{
		const FOsmMeshSection& Section = Pair.Value;
		if (Section.Triangles.Num() == 0) continue;

		Mesh->CreateMeshSection(SectionIndex, Section.Vertices, Section.Triangles, Section.Normals,
			NoUVs, NoColors, NoTangents, false);
		Mesh->SetMaterial(SectionIndex, GetColorMaterial(Section.Color));
		Indices.Add(SectionIndex);
		++SectionIndex;
	}
	return Indices;
}

// One rectangle under everything in the database, GroundMarginM wider on each side
void AOsmMapActor::RebuildGroundMesh()
{
	GroundMesh->ClearAllMeshSections();
	TMap<uint32, FOsmMeshSection> Sections;
	if (DataBounds.IsValid)
	{
		const FBox Area = DataBounds.ExpandBy(FVector(GroundMarginM * 100.0, GroundMarginM * 100.0, 0.0));
		const double Z = GroundOffsetCm;
		FOsmMeshSection& Ground = Sections.Add(0);
		Ground.Color = OsmTiles::Srgb(70, 76, 68);
		Ground.AddQuad(FVector(Area.Min.X, Area.Min.Y, Z), FVector(Area.Max.X, Area.Min.Y, Z),
			FVector(Area.Max.X, Area.Max.Y, Z), FVector(Area.Min.X, Area.Max.Y, Z), FVector::UpVector);
	}
	UploadSections(GroundMesh, Sections);
}
