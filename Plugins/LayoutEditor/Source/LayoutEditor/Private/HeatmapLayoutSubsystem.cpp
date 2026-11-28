#include "HeatmapLayoutSubsystem.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CrowdEscalator.h"
#include "DensityArea.h"
#include "DensityHeatmap.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "LayoutEditorSystem.h"
#include "LayoutUndoRedoSystem.h"
#include "NavigationSystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NavMesh/RecastNavMesh.h"
#include "SeeThroughMesh.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY_STATIC(LogHeatmapLayout, Log, All);

namespace HeatmapAreaPlanes {
	constexpr double PlaneThickness = 1.0;	// cm
}

UHeatmapLayoutSubsystem::UHeatmapLayoutSubsystem() {
	// Hard references from the class default, like the layout editor's engine shapes, so they're cooked into the .exe
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> PassThrough(TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent"));
	PlaneMesh = Cube.Object;
	PlaneMaterial = PassThrough.Object;
}

void UHeatmapLayoutSubsystem::OnWorldBeginPlay(UWorld& InWorld) {
	Super::OnWorldBeginPlay(InWorld);

	if (UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&InWorld)) {
		NavSys->OnNavigationGenerationFinishedDelegate.AddUniqueDynamic(this, &UHeatmapLayoutSubsystem::HandleNavigationGenerationFinished);
	}
	// A navmesh built with the level (or already built) sends no finished event: look once it's there
	TimeUntilDetect = DetectDelay;
}

void UHeatmapLayoutSubsystem::Deinitialize() {
	// A world being torn down takes its actors with it; otherwise (a subsystem going early) the planes are removed here
	if (GetWorld() && !GetWorld()->bIsTearingDown) {
		DestroyAreaPlanes();
	}
	AreaPlanes.Reset();
	if (UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld())) {
		NavSys->OnNavigationGenerationFinishedDelegate.RemoveAll(this);
	}
	Super::Deinitialize();
}

TStatId UHeatmapLayoutSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UHeatmapLayoutSubsystem, STATGROUP_Tickables);
}

bool UHeatmapLayoutSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UHeatmapLayoutSubsystem::HandleNavigationGenerationFinished(ANavigationData* NavData) {
	if (bAutoLevels) {
		TimeUntilDetect = DetectDelay;	// Restarted by each event of a burst
	}
}

void UHeatmapLayoutSubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);

	if (TimeUntilDetect >= 0.f && bAutoLevels) {
		TimeUntilDetect -= DeltaTime;
		if (TimeUntilDetect < 0.f) {
			UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
			if (NavSys && NavSys->IsNavigationBuildInProgress()) {
				TimeUntilDetect = DetectDelay;	// Still building: look again once it's done
			} else {
				DetectLevels(/*bByUser*/ false);
			}
		}
	}

	// Every frame while shown, so the planes follow level heights being dragged in the panel
	if (bShowAreas) {
		UpdateAreaPlanes();
	}

	TimeUntilRefresh -= DeltaTime;
	if (TimeUntilRefresh > 0.f) {
		return;
	}
	TimeUntilRefresh = RefreshInterval;

	// Escalators and Density Areas moved, placed, deleted or changed since the last look: every heatmap gets the new boxes
	TArray<FDensityAreaBox> Boxes = CollectAreaBoxes();
	const bool bBoxesChanged = Boxes != LastAreaBoxes;
	LastAreaBoxes = MoveTemp(Boxes);
	if (bBoxesChanged) {
		for (ADensityHeatmap* Heatmap : GetHeatmaps()) {
			Heatmap->SetAreaBoxes(LastAreaBoxes);
		}
	}
	ApplyToHeatmaps(/*bForce*/ false);
}

void UHeatmapLayoutSubsystem::SetShowAreas(bool bShow) {
	bShowAreas = bShow;
	UpdateAreaPlanes();
}

FLinearColor UHeatmapLayoutSubsystem::GetLevelColor(int32 LevelIndex) {
	static const FLinearColor Colors[] = {
		FColor(80, 200, 255), FColor(255, 90, 200), FColor(170, 255, 90),
		FColor(255, 230, 90), FColor(170, 130, 255), FColor(90, 255, 210),
	};
	return Colors[FMath::Max(LevelIndex, 0) % UE_ARRAY_COUNT(Colors)];
}

void UHeatmapLayoutSubsystem::UpdateAreaPlanes() {
	struct FWantedPlane {
		FTransform Transform;
		FLinearColor Color;
	};
	TArray<FWantedPlane> Wanted;
	if (bShowAreas) {
		for (const ADensityHeatmap* Heatmap : GetHeatmaps()) {
			if (!Heatmap->Area) {
				continue;
			}
			// The engine cube is 1 m across with its pivot in its middle: scaled to the area's footprint, turned with it
			const FTransform AreaTransform = Heatmap->Area->GetComponentTransform();
			const FVector Footprint = 2.0 * Heatmap->Area->GetUnscaledBoxExtent() * AreaTransform.GetScale3D().GetAbs();
			const FRotator Yaw(0.0, AreaTransform.Rotator().Yaw, 0.0);
			const FVector Scale(Footprint.X / 100.0, Footprint.Y / 100.0, HeatmapAreaPlanes::PlaneThickness / 100.0);
			auto AddPlane = [&](double CentreZ, const FLinearColor& Color, float Opacity) {
				FLinearColor Tint = Color;
				Tint.A = Opacity;
				Wanted.Add({ FTransform(Yaw, FVector(AreaTransform.GetLocation().X, AreaTransform.GetLocation().Y, CentreZ), Scale), Tint });
			};

			const TArray<FHeatmapLevel>& Levels = Heatmap->GetLevels();
			for (int32 LevelIndex = 0; LevelIndex < Levels.Num(); ++LevelIndex) {
				// A hidden level's plane would hide the level under it too
				if (Levels[LevelIndex].bVisible) {
					AddPlane(Levels[LevelIndex].FloorZ + LevelPlaneLift + 0.5 * HeatmapAreaPlanes::PlaneThickness, GetLevelColor(LevelIndex), LevelPlaneOpacity);
				}
			}
			// The splits: the top of every band but the highest, where an escalator's agents go to the level above
			const TArray<HeatmapLevels::FBand> Bands = Heatmap->GetLevelBands();
			for (int32 Index = 0; Index + 1 < Bands.Num(); ++Index) {
				AddPlane(Bands[Index].Top, FLinearColor::White, SplitPlaneOpacity);
			}
		}
	}

	AreaPlanes.RemoveAll([](const TObjectPtr<AStaticMeshActor>& Plane) { return !IsValid(Plane); });
	while (AreaPlanes.Num() > Wanted.Num()) {
		AreaPlanes.Pop()->Destroy();
	}
	for (int32 Index = 0; Index < Wanted.Num(); ++Index) {
		if (!AreaPlanes.IsValidIndex(Index)) {
			AStaticMeshActor* Plane = MakeAreaPlane();
			if (!Plane) {
				return;
			}
			AreaPlanes.Add(Plane);
		}
		AStaticMeshActor* Plane = AreaPlanes[Index];
		if (!Plane->GetActorTransform().Equals(Wanted[Index].Transform, 0.01)) {
			Plane->SetActorTransform(Wanted[Index].Transform);
		}
		if (UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Plane->GetStaticMeshComponent()->GetMaterial(0))) {
			Material->SetVectorParameterValue(SeeThroughMesh::TintParameter, Wanted[Index].Color);
		}
	}
}

AStaticMeshActor* UHeatmapLayoutSubsystem::MakeAreaPlane() {
	if (!PlaneMesh || !PlaneMaterial) {
		return nullptr;
	}
	// Made while the layout editor isn't adopting level actors, so it never becomes a layout object. Its colour is set by
	// UpdateAreaPlanes straight after
	return SeeThroughMesh::SpawnActor(*GetWorld(), *PlaneMesh, *PlaneMaterial, FLinearColor::White);
}

void UHeatmapLayoutSubsystem::DestroyAreaPlanes() {
	for (AStaticMeshActor* Plane : AreaPlanes) {
		if (IsValid(Plane)) {
			Plane->Destroy();
		}
	}
	AreaPlanes.Reset();
}

TArray<ADensityHeatmap*> UHeatmapLayoutSubsystem::GetHeatmaps() const {
	TArray<ADensityHeatmap*> Heatmaps;
	for (TActorIterator<ADensityHeatmap> It(GetWorld()); It; ++It) {
		Heatmaps.Add(*It);
	}
	return Heatmaps;
}

void UHeatmapLayoutSubsystem::ApplyToHeatmaps(bool bForce) {
	for (ADensityHeatmap* Heatmap : GetHeatmaps()) {
		const bool bHasSettings = HeatmapsWithSettings.Contains(Heatmap);
		if (bHasSettings && !bForce) {
			continue;
		}
		if (!bHasSettings && !bSettingsFromLayout) {
			// The first heatmap before any layout (a level's own, set up in the editor): its settings are the starting point
			Settings = Heatmap->GetSettings();
			Settings.MakeValid();
			bAutoLevels = Settings.Levels.IsEmpty();
			bSettingsFromLayout = true;
		}
		Heatmap->ApplySettings(Settings);
		Heatmap->SetAreaBoxes(LastAreaBoxes);
		HeatmapsWithSettings.Add(Heatmap);
	}
}

void UHeatmapLayoutSubsystem::SetSettings(const FDensityHeatmapSettings& NewSettings) {
	FDensityHeatmapSettings Valid = NewSettings;
	Valid.MakeValid();
	// A level added, removed or moved by hand: no longer replaced by what the navmesh shows. Renamed or hidden ones still are
	// (detection keeps their names and visibility)
	if (!HeatmapLevels::HaveSameHeights(Valid.Levels, Settings.Levels)) {
		bAutoLevels = false;
	}
	Settings = MoveTemp(Valid);
	bSettingsFromLayout = true;
	ApplyToHeatmaps(/*bForce*/ true);
	MarkLayoutChanged();
}

void UHeatmapLayoutSubsystem::MarkLayoutChanged() const {
	// Saved with the layout but not undoable: still needs saving (loading a layout marks it saved after)
	if (ULayoutUndoRedoSystem* Undo = GetWorld()->GetSubsystem<ULayoutUndoRedoSystem>()) {
		Undo->MarkChanged();
	}
}

void UHeatmapLayoutSubsystem::ApplyLayoutSettings(const FDensityHeatmapSettings& NewSettings, bool bNewAutoLevels) {
	Settings = NewSettings;
	Settings.MakeValid();
	bAutoLevels = bNewAutoLevels;
	bSettingsFromLayout = true;
	ApplyToHeatmaps(/*bForce*/ true);
	if (bAutoLevels) {
		TimeUntilDetect = DetectDelay;	// The layout's objects are only just placed: the navmesh will rebuild
	}
}

bool UHeatmapLayoutSubsystem::DetectLevels(bool bByUser) {
	// Turning detection back on is saved with the layout (whether or not the levels change)
	if (bByUser && !bAutoLevels) {
		MarkLayoutChanged();
	}
	bAutoLevels = true;
	TimeUntilDetect = -1.f;

	// Within the heatmaps' areas (where the levels matter), or the layout if there's no heatmap yet
	FBox Bounds(ForceInit);
	for (const ADensityHeatmap* Heatmap : GetHeatmaps()) {
		Bounds += Heatmap->Area->Bounds.GetBox();
	}
	if (!Bounds.IsValid) {
		const ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>();
		Bounds = Layout ? Layout->GetLayoutBounds() : FBox(ForceInit);
	}
	if (!Bounds.IsValid) {
		return false;
	}

	const TArray<double> FloorZs = HeatmapLevels::Detect(CollectWalkablePatches(*GetWorld(), Bounds));
	if (FloorZs.IsEmpty()) {
		return false;
	}
	// Floors that only shifted a little (a wall placed on one changes its walkable patches) keep their levels: new heights
	// would make the heatmaps' grids again, wiping their maps and the congestion markers' measurements
	TArray<FHeatmapLevel> Levels = HeatmapLevels::MakeLevels(FloorZs, Settings.Levels);
	if (!HeatmapLevels::HaveSameHeights(Levels, Settings.Levels, HeatmapLevels::FDetectParams().FloorTolerance)) {
		UE_LOG(LogHeatmapLayout, Log, TEXT("Heatmap levels found in the navmesh: %d"), Levels.Num());
		Settings.Levels = MoveTemp(Levels);
		bSettingsFromLayout = true;
		ApplyToHeatmaps(/*bForce*/ true);
		if (bByUser) {
			MarkLayoutChanged();
		}
	}
	return true;
}

TArray<FDensityAreaBox> UHeatmapLayoutSubsystem::CollectAreaBoxes() const {
	TArray<FDensityAreaBox> Boxes;
	for (const FAreaBoxSource& Source : CollectAreaBoxSources()) {
		Boxes.Add(Source.Box);
	}
	return Boxes;
}

TArray<UHeatmapLayoutSubsystem::FAreaBoxSource> UHeatmapLayoutSubsystem::CollectAreaBoxSources() const {
	// Escalators first, so a Density Area placed over one wins; Density Areas in layout order (the last placed wins), and
	// any not in the layout before them
	TMap<const AActor*, const FLayoutObject*> LayoutObjectOf;
	TArray<FAreaBoxSource> LayoutAreas;
	if (const ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>()) {
		for (const FLayoutObject& Object : Layout->GetObjects()) {
			if (!IsValid(Object.Actor)) {
				continue;
			}
			LayoutObjectOf.Add(Object.Actor, &Object);
			if (const ADensityArea* Area = Cast<ADensityArea>(Object.Actor)) {
				LayoutAreas.Add({ Area, &Object, Area->GetAreaBox() });
			}
		}
	}
	TArray<FAreaBoxSource> Sources;
	for (TActorIterator<ACrowdEscalator> It(GetWorld()); It; ++It) {
		if (const UBoxComponent* Walkway = It->GetBox()) {
			FAreaBoxSource& Source = Sources.AddDefaulted_GetRef();
			Source.Actor = *It;
			Source.LayoutObject = LayoutObjectOf.FindRef(*It);
			Source.Box.Transform = Walkway->GetComponentTransform();
			Source.Box.Extent = Walkway->GetUnscaledBoxExtent();
			Source.Box.Type = EFruinAreaType::Stairway;
		}
	}
	for (TActorIterator<ADensityArea> It(GetWorld()); It; ++It) {
		if (!LayoutObjectOf.Contains(*It)) {
			Sources.Add({ *It, nullptr, It->GetAreaBox() });
		}
	}
	Sources.Append(MoveTemp(LayoutAreas));
	return Sources;
}

TArray<HeatmapLevels::FWalkablePatch> UHeatmapLayoutSubsystem::CollectWalkablePatches(const UWorld& World, const FBox& Bounds) {
	TArray<HeatmapLevels::FWalkablePatch> Patches;
	const UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
	const ARecastNavMesh* NavMesh = NavSys ? Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance()) : nullptr;
	if (!NavMesh) {
		return Patches;
	}

	const double MinNormalZ = FMath::Cos(FMath::DegreesToRadians(MaxFlatSlopeDegrees));
	TArray<FNavTileRef> Tiles;
	NavMesh->GetAllNavMeshTiles(Tiles);
	TArray<FNavPoly> Polys;
	TArray<FVector> Verts;
	for (const FNavTileRef& Tile : Tiles) {
		Polys.Reset();
		if (!NavMesh->GetPolysInTile(Tile, Polys)) {
			continue;
		}
		for (const FNavPoly& Poly : Polys) {
			if (!Bounds.IsInsideXY(Poly.Center) || Poly.Center.Z < Bounds.Min.Z || Poly.Center.Z > Bounds.Max.Z) {
				continue;
			}
			Verts.Reset();
			if (!NavMesh->GetPolyVerts(Poly.Ref, Verts) || Verts.Num() < 3) {
				continue;
			}
			// Its normal (Newell's method: twice the area of its projection on each axis plane) gives its area across the
			// floor and its slope
			FVector Normal = FVector::ZeroVector;
			for (int32 Index = 0; Index < Verts.Num(); ++Index) {
				const FVector& A = Verts[Index];
				const FVector& B = Verts[(Index + 1) % Verts.Num()];
				Normal.X += (A.Y - B.Y) * (A.Z + B.Z);
				Normal.Y += (A.Z - B.Z) * (A.X + B.X);
				Normal.Z += (A.X - B.X) * (A.Y + B.Y);
			}
			const double Length = Normal.Size();
			if (Length <= UE_SMALL_NUMBER || FMath::Abs(Normal.Z) / Length < MinNormalZ) {
				continue;	// Degenerate, or a slope (an escalator ramp)
			}
			const double AreaM2 = 0.5 * FMath::Abs(Normal.Z) / 10000.0;
			Patches.Add({ Poly.Center.Z, AreaM2 });
		}
	}
	return Patches;
}
