// Fill out your copyright notice in the Description page of Project Settings.


#include "OsmMapActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "SQLiteDatabase.h"
#include "SQLitePreparedStatement.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY_STATIC(LogOsmMap, Log, All);

namespace
{
	// Metres per degree, as in the prof's viewer (equirectangular projection around the origin)
	constexpr double MetresPerDegLat = 110540.0;
	constexpr double MetresPerDegLonAtEquator = 111320.0;

	// The folder under Content that holds the database (staged as a loose file in the .exe)
	const TCHAR* DataFolder = TEXT("OsmData");

	// BasicShapeMaterial's colour parameter
	const FName ColorParam(TEXT("Color"));

	// Road surfaces sit above street level, far enough not to flicker against a floor or landscape at Z = 0 when
	// seen from a distance. Each road layer is a little higher than the one below it so crossings don't flicker;
	// footpaths are drawn on top.
	constexpr float RoadBaseZ = 10.f;
	constexpr float RoadLayerStepZ = 1.5f;

	// POI markers: square posts, in cm
	constexpr float PoiHalfWidth = 40.f;
	constexpr float PoiHeight = 800.f;

	FLinearColor Srgb(uint8 R, uint8 G, uint8 B)
	{
		return FLinearColor(R / 255.f, G / 255.f, B / 255.f);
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
	Triangulate2D(Footprint, RoofTris);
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

FLinearColor AOsmMapActor::RoadTypeColor(const FString& Type)
{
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

float AOsmMapActor::RoadWidthCm(const FString& Type)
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

FLinearColor AOsmMapActor::BuildingColor(const FString& Type)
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
float AOsmMapActor::BuildingHeightCm(const FString& Type)
{
	if (IsGroundFeature(Type)) return 200.f;

	return 600.f + FMath::Max(BuildingLevels(Type) - 1, 0) * 300.f;
}

// Higher camera = more zoomed out = lower level
int32 AOsmMapActor::LodLevel(float AltM) const
{
	if (AltM > Lod0AltM) return 0;
	if (AltM > Lod1AltM) return 1;
	if (AltM > Lod2AltM) return 2;
	return 3;
}

bool AOsmMapActor::IsTypeVisible(const FString& Type, float AltM) const
{
	const int32 Lod = LodLevel(AltM);
	if (Lod >= 3) return true;
	if (Type == TEXT("motorway") || Type == TEXT("trunk")) return true;
	if (Lod >= 1 && (Type == TEXT("primary") || Type == TEXT("secondary"))) return true;
	if (Lod >= 2 && (Type == TEXT("tertiary") || Type == TEXT("residential") ||
		Type == TEXT("unclassified") || Type == TEXT("living_street"))) return true;
	return false;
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

	auto MakeMesh = [this](const TCHAR* Name)
	{
		UProceduralMeshComponent* Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(Name);
		Mesh->SetupAttachment(RootComponent);
		// Scenery only: nothing collides with the map and it never changes the navmesh
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->bUseAsyncCooking = true;
		return Mesh;
	};
	GroundMesh = MakeMesh(TEXT("GroundMesh"));
	RoadMesh = MakeMesh(TEXT("RoadMesh"));
	BuildingMesh = MakeMesh(TEXT("BuildingMesh"));
	PoiMesh = MakeMesh(TEXT("PoiMesh"));
	// Flat surfaces don't need shadows
	GroundMesh->SetCastShadow(false);
	RoadMesh->SetCastShadow(false);

	// Hard reference, so it's cooked into the .exe. It has a "Color" parameter.
	static ConstructorHelpers::FObjectFinder<UMaterial> MaterialFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial"));
	if (MaterialFinder.Succeeded())
	{
		BaseMaterial = MaterialFinder.Object;
	}
}

FString AOsmMapActor::GetDatabaseFullPath() const
{
	FString Path = DatabaseFile;
	if (FPaths::IsRelative(Path))
	{
		Path = FPaths::ProjectContentDir() / DataFolder / Path;
	}
	return FPaths::ConvertRelativePathToFull(Path);
}

bool AOsmMapActor::OpenDatabase(FSQLiteDatabase& Db) const
{
	const FString Path = GetDatabaseFullPath();
	if (Db.Open(*Path, ESQLiteDatabaseOpenMode::ReadOnly)) return true;

	// SQLite's Unreal file layer opens a file with write access unless the file itself is marked read-only, so a
	// read-only open fails in a folder the user can't write to (e.g. Program Files). Use a copy under Saved then,
	// refreshed when the original is newer.
	if (!FPaths::FileExists(Path)) return false;
	IFileManager& Files = IFileManager::Get();
	const FString Copy = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / DataFolder / FPaths::GetCleanFilename(Path));
	if (!FPaths::FileExists(Copy) || Files.GetTimeStamp(*Copy) < Files.GetTimeStamp(*Path) || Files.FileSize(*Copy) != Files.FileSize(*Path))
	{
		if (Files.Copy(*Copy, *Path) != COPY_OK) return false;
	}
	return Db.Open(*Copy, ESQLiteDatabaseOpenMode::ReadOnly);
}

FVector AOsmMapActor::GeoToLocal(double Lat, double Lon) const
{
	// +X = north, +Y = east, in cm
	const double MetresPerDegLon = MetresPerDegLonAtEquator * FMath::Cos(FMath::DegreesToRadians(OriginLat));
	return FVector((Lat - OriginLat) * MetresPerDegLat * 100.0, (Lon - OriginLon) * MetresPerDegLon * 100.0, 0.0);
}

void AOsmMapActor::LocalToGeo(const FVector& Local, double& OutLat, double& OutLon) const
{
	const double MetresPerDegLon = MetresPerDegLonAtEquator * FMath::Cos(FMath::DegreesToRadians(OriginLat));
	OutLat = OriginLat + Local.X / (MetresPerDegLat * 100.0);
	OutLon = OriginLon + Local.Y / (MetresPerDegLon * 100.0);
}

bool AOsmMapActor::GetBuildingFootprint(int64 BuildingId, TArray<FVector>& OutWorldPoints) const
{
	OutWorldPoints.Reset();

	FSQLiteDatabase Db;
	if (!OpenDatabase(Db)) return false;
	{
		FSQLitePreparedStatement St(Db,
			TEXT("SELECT lat, lon FROM building_nodes WHERE building_id = ? ORDER BY sequence"));
		St.SetBindingValueByIndex(1, BuildingId);
		while (St.Step() == ESQLitePreparedStatementStepResult::Row)
		{
			double Lat = 0.0, Lon = 0.0;
			St.GetColumnValueByIndex(0, Lat);
			St.GetColumnValueByIndex(1, Lon);
			OutWorldPoints.Add(GetActorTransform().TransformPosition(GeoToLocal(Lat, Lon)));
		}
	}
	Db.Close();

	DropClosingNode(OutWorldPoints);
	return OutWorldPoints.Num() >= 3;
}

bool AOsmMapActor::InitOrigin()
{
	const FString Path = GetDatabaseFullPath();
	FSQLiteDatabase Db;
	if (!OpenDatabase(Db))
	{
		UE_LOG(LogOsmMap, Error, TEXT("OsmMapActor: cannot open %s"), *Path);
		bInitFailed = true;
		return false;
	}
	Db.Close();

	bRefInitialised = true;
	bInitFailed = false;
	RebuildGroundMesh();
	UE_LOG(LogOsmMap, Log, TEXT("OsmMapActor: opened %s, origin (%.6f, %.6f)"), *Path, OriginLat, OriginLon);
	return true;
}

void AOsmMapActor::RequestFullRefresh()
{
	bNeedsRefresh = true;
	bBldNeedsRefresh = true;
	bPoiNeedsRefresh = true;
	TimeSinceLastCheck = CheckIntervalSeconds;
}

void AOsmMapActor::BeginPlay()
{
	Super::BeginPlay();

	bRefInitialised = false;
	if (InitOrigin())
	{
		RequestFullRefresh();
	}
}

// Editor preview: build the map as soon as the actor is placed or a property changes. Moving the actor doesn't
// re-query, because the map is built in actor space.
void AOsmMapActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	const UWorld* World = GetWorld();
	if (!World || World->IsGameWorld() || bRefInitialised || bInitFailed)
	{
		return;
	}
	if (InitOrigin())
	{
		RequestFullRefresh();
		UpdateMap();
	}
}

#if WITH_EDITOR
void AOsmMapActor::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	// Rebuild from scratch on any change; Super re-runs the construction script
	bRefInitialised = false;
	bInitFailed = false;
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

// The map is rebuilt from the database whenever it's needed, so don't save the generated geometry or materials
// into the level (it would add megabytes to the actor file on every save).
void AOsmMapActor::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	ClearAllMeshes();
	bRefInitialised = false;
	Super::PreSave(ObjectSaveContext);
}

// ---------------------------------------------------------------------------
// Tick: three-layer dirty-flag check
// ---------------------------------------------------------------------------

void AOsmMapActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (!bRefInitialised)
	{
		if (bInitFailed || !InitOrigin())
		{
			return;
		}
		RequestFullRefresh();
	}

	TimeSinceLastCheck += DeltaTime;
	if (TimeSinceLastCheck < CheckIntervalSeconds && !bNeedsRefresh) return;
	TimeSinceLastCheck = 0.f;

	UpdateMap();
}

void AOsmMapActor::UpdateMap()
{
	double VMinLon, VMaxLon, VMinLat, VMaxLat;
	GetCameraGeoBounds(VMinLon, VMaxLon, VMinLat, VMaxLat);
	const float CurrentAlt = GetCameraAltitudeM();
	const double LonSpan = VMaxLon - VMinLon;
	const double LatSpan = VMaxLat - VMinLat;

	// Roads
	const bool bRoadsOutside = bNeedsRefresh ||
		VMinLon < CacheMinLon || VMaxLon > CacheMaxLon ||
		VMinLat < CacheMinLat || VMaxLat > CacheMaxLat;
	const bool bLodChanged = (LodLevel(CurrentAlt) != LodLevel(LastDrawAltitudeM));

	// Buildings
	const bool bBldVisible = (CurrentAlt <= ShowBuildingsAltM);
	const bool bBldThresholdCrossed = (bBldVisible != (LastDrawAltitudeM <= ShowBuildingsAltM));
	const bool bBldOutside = bBldNeedsRefresh ||
		VMinLon < BldCacheMinLon || VMaxLon > BldCacheMaxLon ||
		VMinLat < BldCacheMinLat || VMaxLat > BldCacheMaxLat;

	// POIs
	const bool bPoiVisible = (CurrentAlt <= ShowPoisAltM);
	const bool bPoiThresholdCrossed = (bPoiVisible != (LastDrawAltitudeM <= ShowPoisAltM));
	const bool bPoiOutside = bPoiNeedsRefresh ||
		VMinLon < PoiCacheMinLon || VMaxLon > PoiCacheMaxLon ||
		VMinLat < PoiCacheMinLat || VMaxLat > PoiCacheMaxLat;

	bool bAnyDirty = false;

	if (bRoadsOutside)
	{
		CacheMinLon = VMinLon - LonSpan * CacheMargin;
		CacheMaxLon = VMaxLon + LonSpan * CacheMargin;
		CacheMinLat = VMinLat - LatSpan * CacheMargin;
		CacheMaxLat = VMaxLat + LatSpan * CacheMargin;
		QueryAndStore(CacheMinLon, CacheMaxLon, CacheMinLat, CacheMaxLat);
		bNeedsRefresh = false;
		++QueryCount;
		bAnyDirty = true;
	}
	else if (bLodChanged)
	{
		bAnyDirty = true;
	}

	if (bBldVisible && (bBldOutside || bBldThresholdCrossed))
	{
		BldCacheMinLon = VMinLon - LonSpan * CacheMargin;
		BldCacheMaxLon = VMaxLon + LonSpan * CacheMargin;
		BldCacheMinLat = VMinLat - LatSpan * CacheMargin;
		BldCacheMaxLat = VMaxLat + LatSpan * CacheMargin;
		QueryAndStoreBuildings(BldCacheMinLon, BldCacheMaxLon, BldCacheMinLat, BldCacheMaxLat);
		bBldNeedsRefresh = false;
		bAnyDirty = true;
	}
	else if (bBldThresholdCrossed && !bBldVisible)
	{
		CachedBuildings.Reset();
		BuildingCount = 0;
		bAnyDirty = true;
	}

	if (bPoiVisible && (bPoiOutside || bPoiThresholdCrossed))
	{
		PoiCacheMinLon = VMinLon - LonSpan * CacheMargin;
		PoiCacheMaxLon = VMaxLon + LonSpan * CacheMargin;
		PoiCacheMinLat = VMinLat - LatSpan * CacheMargin;
		PoiCacheMaxLat = VMaxLat + LatSpan * CacheMargin;
		QueryAndStorePOIs(PoiCacheMinLon, PoiCacheMaxLon, PoiCacheMinLat, PoiCacheMaxLat);
		bPoiNeedsRefresh = false;
		bAnyDirty = true;
	}
	else if (bPoiThresholdCrossed && !bPoiVisible)
	{
		CachedPOIs.Reset();
		PoiCount = 0;
		bAnyDirty = true;
	}

	if (bAnyDirty)
	{
		const double T0 = FPlatformTime::Seconds();
		RedrawAll(CurrentAlt);
		UE_LOG(LogOsmMap, Log, TEXT("OsmMapActor: roads=%d/%d bld=%d poi=%d lod=%d alt=%.0f m (%.1f ms)"),
			DrawnSegmentCount, TotalSegmentCount, BuildingCount, PoiCount, LodLevel(CurrentAlt),
			(double)CurrentAlt, (FPlatformTime::Seconds() - T0) * 1000.0);
		LastDrawAltitudeM = CurrentAlt;
	}
}

// ---------------------------------------------------------------------------
// Camera
// ---------------------------------------------------------------------------

bool AOsmMapActor::GetViewLocation(FVector& OutLocal) const
{
	const UWorld* World = GetWorld();
	const APlayerController* PC = (World && World->IsGameWorld()) ? World->GetFirstPlayerController() : nullptr;
	if (!PC || !PC->PlayerCameraManager)
	{
		return false;
	}
	OutLocal = GetActorTransform().InverseTransformPosition(PC->PlayerCameraManager->GetCameraLocation());
	return true;
}

float AOsmMapActor::GetCameraAltitudeM() const
{
	FVector Local;
	if (GetViewLocation(Local))
	{
		return FMath::Max(Local.Z / 100.f, 0.f);
	}
	// Editor viewport: full detail
	return 0.f;
}

void AOsmMapActor::GetCameraGeoBounds(double& OutMinLon, double& OutMaxLon, double& OutMinLat, double& OutMaxLat) const
{
	FVector Centre = FVector::ZeroVector;
	double HalfExtentM = EditorViewRadiusM;
	if (GetViewLocation(Centre))
	{
		HalfExtentM = FMath::Max(Centre.Z / 100.0, (double)MinViewRadiusM);
	}

	double MinLat, MinLon, MaxLat, MaxLon;
	LocalToGeo(FVector(Centre.X - HalfExtentM * 100.0, Centre.Y - HalfExtentM * 100.0, 0.0), MinLat, MinLon);
	LocalToGeo(FVector(Centre.X + HalfExtentM * 100.0, Centre.Y + HalfExtentM * 100.0, 0.0), MaxLat, MaxLon);
	OutMinLon = MinLon;
	OutMaxLon = MaxLon;
	OutMinLat = MinLat;
	OutMaxLat = MaxLat;
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------

// Roads: nodes CONTAINED in the box (R-tree)
void AOsmMapActor::QueryAndStore(double MinLon, double MaxLon, double MinLat, double MaxLat)
{
	CachedRows.Reset();

	FSQLiteDatabase Db;
	if (!OpenDatabase(Db)) return;
	{
		FSQLitePreparedStatement St(Db,
			TEXT("SELECT r.road_id, r.highway_type, rn.sequence, n.lat, n.lon ")
			TEXT("FROM nodes_rtree AS idx ")
			TEXT("JOIN nodes      AS n  ON n.node_id  = idx.node_id ")
			TEXT("JOIN road_nodes AS rn ON rn.node_id = n.node_id ")
			TEXT("JOIN roads      AS r  ON r.road_id  = rn.road_id ")
			TEXT("WHERE idx.min_lon >= ? AND idx.max_lon <= ? ")
			TEXT("  AND idx.min_lat >= ? AND idx.max_lat <= ? ")
			TEXT("ORDER BY r.road_id, rn.sequence"));
		St.SetBindingValueByIndex(1, MinLon);
		St.SetBindingValueByIndex(2, MaxLon);
		St.SetBindingValueByIndex(3, MinLat);
		St.SetBindingValueByIndex(4, MaxLat);
		while (St.Step() == ESQLitePreparedStatementStepResult::Row)
		{
			FRoadRow Row;
			St.GetColumnValueByIndex(0, Row.RoadId);
			St.GetColumnValueByIndex(1, Row.HighwayType);
			St.GetColumnValueByIndex(2, Row.Sequence);
			St.GetColumnValueByIndex(3, Row.Lat);
			St.GetColumnValueByIndex(4, Row.Lon);
			CachedRows.Add(MoveTemp(Row));
		}
	}
	Db.Close();
}

// Buildings: bounding boxes OVERLAPPING the box (R-tree)
void AOsmMapActor::QueryAndStoreBuildings(double MinLon, double MaxLon, double MinLat, double MaxLat)
{
	CachedBuildings.Reset();
	BuildingCount = 0;

	FSQLiteDatabase Db;
	if (!OpenDatabase(Db)) return;
	{
		FSQLitePreparedStatement St(Db,
			TEXT("SELECT b.building_id, b.building_type, bn.lat, bn.lon ")
			TEXT("FROM buildings_rtree AS idx ")
			TEXT("JOIN buildings       AS b  ON b.building_id  = idx.building_id ")
			TEXT("JOIN building_nodes  AS bn ON bn.building_id = b.building_id ")
			TEXT("WHERE idx.max_lon >= ? AND idx.min_lon <= ? ")
			TEXT("  AND idx.max_lat >= ? AND idx.min_lat <= ? ")
			TEXT("ORDER BY b.building_id, bn.sequence"));
		St.SetBindingValueByIndex(1, MinLon);
		St.SetBindingValueByIndex(2, MaxLon);
		St.SetBindingValueByIndex(3, MinLat);
		St.SetBindingValueByIndex(4, MaxLat);
		while (St.Step() == ESQLitePreparedStatementStepResult::Row)
		{
			FBuildingRow Row;
			St.GetColumnValueByIndex(0, Row.BuildingId);
			St.GetColumnValueByIndex(1, Row.BuildingType);
			St.GetColumnValueByIndex(2, Row.Lat);
			St.GetColumnValueByIndex(3, Row.Lon);
			CachedBuildings.Add(MoveTemp(Row));
		}
	}
	Db.Close();
}

// POIs: points CONTAINED in the box
void AOsmMapActor::QueryAndStorePOIs(double MinLon, double MaxLon, double MinLat, double MaxLat)
{
	CachedPOIs.Reset();

	FSQLiteDatabase Db;
	if (!OpenDatabase(Db)) return;
	{
		FSQLitePreparedStatement St(Db,
			TEXT("SELECT lat, lon, poi_type FROM pois ")
			TEXT("WHERE lon >= ? AND lon <= ? AND lat >= ? AND lat <= ?"));
		St.SetBindingValueByIndex(1, MinLon);
		St.SetBindingValueByIndex(2, MaxLon);
		St.SetBindingValueByIndex(3, MinLat);
		St.SetBindingValueByIndex(4, MaxLat);
		while (St.Step() == ESQLitePreparedStatementStepResult::Row)
		{
			FPoiRow Row;
			St.GetColumnValueByIndex(0, Row.Lat);
			St.GetColumnValueByIndex(1, Row.Lon);
			St.GetColumnValueByIndex(2, Row.PoiType);
			CachedPOIs.Add(MoveTemp(Row));
		}
	}
	Db.Close();
}

// ---------------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------------

bool AOsmMapActor::IsInCutout(const FVector& Local) const
{
	return bUseStationCutout && StationCutout.IsValid && StationCutout.IsInsideXY(Local);
}

UMaterialInstanceDynamic* AOsmMapActor::GetColorMaterial(const FLinearColor& Color)
{
	if (!BaseMaterial) return nullptr;

	const uint32 Key = ColorKey(Color);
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
void AOsmMapActor::UploadSections(UProceduralMeshComponent* Mesh, TMap<uint32, FOsmMeshSection>& Sections)
{
	Mesh->ClearAllMeshSections();

	static const TArray<FVector2D> NoUVs;
	static const TArray<FColor> NoColors;
	static const TArray<FProcMeshTangent> NoTangents;

	int32 SectionIndex = 0;
	for (TPair<uint32, FOsmMeshSection>& Pair : Sections)
	{
		const FOsmMeshSection& Section = Pair.Value;
		if (Section.Triangles.Num() == 0) continue;

		Mesh->CreateMeshSection(SectionIndex, Section.Vertices, Section.Triangles, Section.Normals,
			NoUVs, NoColors, NoTangents, false);
		Mesh->SetMaterial(SectionIndex, GetColorMaterial(Section.Color));
		++SectionIndex;
	}
}

void AOsmMapActor::ClearAllMeshes()
{
	for (UProceduralMeshComponent* Mesh : { GroundMesh.Get(), RoadMesh.Get(), BuildingMesh.Get(), PoiMesh.Get() })
	{
		if (Mesh)
		{
			Mesh->ClearAllMeshSections();
			Mesh->EmptyOverrideMaterials();
		}
	}
}

void AOsmMapActor::RedrawAll(float AltitudeM)
{
	RebuildRoadMesh(AltitudeM);

	if (AltitudeM <= ShowBuildingsAltM)
	{
		RebuildBuildingMesh();
	}
	else
	{
		BuildingMesh->ClearAllMeshSections();
	}

	if (AltitudeM <= ShowPoisAltM && CachedPOIs.Num() > 0)
	{
		RebuildPoiMesh();
	}
	else
	{
		PoiMesh->ClearAllMeshSections();
	}
}

// A square around the actor, with a hole where the station is
void AOsmMapActor::RebuildGroundMesh()
{
	TMap<uint32, FOsmMeshSection> Sections;
	const double Half = GroundHalfSizeM * 100.0;
	if (Half > 0.0)
	{
		FOsmMeshSection& Ground = Sections.Add(0);
		Ground.Color = Srgb(150, 155, 145);
		const double Z = GroundOffsetCm;
		const FVector Up = FVector::UpVector;

		auto AddRect = [&](double MinX, double MinY, double MaxX, double MaxY)
		{
			if (MaxX - MinX < 1.0 || MaxY - MinY < 1.0) return;
			Ground.AddQuad(FVector(MinX, MinY, Z), FVector(MaxX, MinY, Z), FVector(MaxX, MaxY, Z), FVector(MinX, MaxY, Z), Up);
		};

		if (bUseStationCutout && StationCutout.IsValid)
		{
			const double HoleMinX = FMath::Clamp(StationCutout.Min.X, -Half, Half);
			const double HoleMaxX = FMath::Clamp(StationCutout.Max.X, -Half, Half);
			const double HoleMinY = FMath::Clamp(StationCutout.Min.Y, -Half, Half);
			const double HoleMaxY = FMath::Clamp(StationCutout.Max.Y, -Half, Half);
			AddRect(-Half, -Half, HoleMinX, Half);         // south strip
			AddRect(HoleMaxX, -Half, Half, Half);          // north strip
			AddRect(HoleMinX, -Half, HoleMaxX, HoleMinY);  // west of the hole
			AddRect(HoleMinX, HoleMaxY, HoleMaxX, Half);   // east of the hole
		}
		else
		{
			AddRect(-Half, -Half, Half, Half);
		}
	}
	UploadSections(GroundMesh, Sections);
}

// Roads as flat ribbons, one per segment, extended at both ends so joints don't show gaps
void AOsmMapActor::RebuildRoadMesh(float AltitudeM)
{
	TMap<uint32, FOsmMeshSection> Sections;
	int32 Drawn = 0;
	int32 Total = 0;

	const FRoadRow* Prev = nullptr;
	for (const FRoadRow& Row : CachedRows)
	{
		// Only consecutive nodes of the same road form a segment (nodes outside the queried box are missing)
		if (Prev && Prev->RoadId == Row.RoadId && Row.Sequence == Prev->Sequence + 1)
		{
			++Total;
			const FVector P0 = GeoToLocal(Prev->Lat, Prev->Lon);
			const FVector P1 = GeoToLocal(Row.Lat, Row.Lon);
			const bool bCut = IsInCutout(P0) || IsInCutout(P1) || IsInCutout((P0 + P1) * 0.5);
			if (!bCut && IsTypeVisible(Row.HighwayType, AltitudeM))
			{
				const FVector Dir = (P1 - P0).GetSafeNormal2D();
				if (!Dir.IsNearlyZero())
				{
					const double HalfWidth = RoadWidthCm(Row.HighwayType) * 0.5;
					const FVector Side(-Dir.Y * HalfWidth, Dir.X * HalfWidth, 0.0);
					const FVector Extend = Dir * HalfWidth;
					const FVector Z(0.0, 0.0, RoadBaseZ + RoadLayer(Row.HighwayType) * RoadLayerStepZ);
					const FVector A = P0 - Extend + Z;
					const FVector B = P1 + Extend + Z;

					const FLinearColor Color = RoadTypeColor(Row.HighwayType);
					FOsmMeshSection& Section = Sections.FindOrAdd(ColorKey(Color));
					Section.Color = Color;
					Section.AddQuad(A - Side, B - Side, B + Side, A + Side, FVector::UpVector);
					++Drawn;
				}
			}
		}
		Prev = &Row;
	}

	DrawnSegmentCount = Drawn;
	TotalSegmentCount = Total;
	UploadSections(RoadMesh, Sections);
}

// Wall quads (both sides) per polygon edge plus an ear-clipped roof, grouped by colour
void AOsmMapActor::RebuildBuildingMesh()
{
	TMap<uint32, FOsmMeshSection> Sections;
	TArray<FVector> Nodes;
	int64 CurId = -1;
	FString CurType;
	int32 Drawn = 0;

	auto FlushBuilding = [&]()
	{
		DropClosingNode(Nodes);
		const int32 N = Nodes.Num();
		if (N < 3 || ExcludedBuildingIds.Contains(CurId)) return;

		FVector Centroid = FVector::ZeroVector;
		for (const FVector& Node : Nodes) Centroid += Node;
		if (IsInCutout(Centroid / N)) return;

		const FLinearColor Color = BuildingColor(CurType);
		const double H = BuildingHeightCm(CurType);
		FOsmMeshSection& Section = Sections.FindOrAdd(ColorKey(Color));
		Section.Color = Color;
		Section.AddPrism(Nodes, 0.0, H);
		++Drawn;
	};

	for (const FBuildingRow& Row : CachedBuildings)
	{
		if (Row.BuildingId != CurId)
		{
			FlushBuilding();
			Nodes.Reset();
			CurId = Row.BuildingId;
			CurType = Row.BuildingType;
		}
		Nodes.Add(GeoToLocal(Row.Lat, Row.Lon));
	}
	FlushBuilding();

	BuildingCount = Drawn;
	UploadSections(BuildingMesh, Sections);
}

// A square post per POI
void AOsmMapActor::RebuildPoiMesh()
{
	TMap<uint32, FOsmMeshSection> Sections;
	FOsmMeshSection& Section = Sections.Add(0);
	Section.Color = Srgb(0, 220, 220);
	int32 Drawn = 0;

	for (const FPoiRow& Row : CachedPOIs)
	{
		const FVector P = GeoToLocal(Row.Lat, Row.Lon);
		if (IsInCutout(P)) continue;

		const double W = PoiHalfWidth;
		const FVector C[4] = {
			P + FVector(-W, -W, 0.0), P + FVector(W, -W, 0.0), P + FVector(W, W, 0.0), P + FVector(-W, W, 0.0)
		};
		const FVector Up(0.0, 0.0, PoiHeight);
		for (int32 i = 0; i < 4; ++i)
		{
			const int32 j = (i + 1) % 4;
			const FVector Outward = ((C[i] + C[j]) * 0.5 - P).GetSafeNormal();
			Section.AddQuad(C[i], C[j], C[j] + Up, C[i] + Up, Outward);
		}
		Section.AddQuad(C[0] + Up, C[1] + Up, C[2] + Up, C[3] + Up, FVector::UpVector);
		++Drawn;
	}

	PoiCount = Drawn;
	UploadSections(PoiMesh, Sections);
}
