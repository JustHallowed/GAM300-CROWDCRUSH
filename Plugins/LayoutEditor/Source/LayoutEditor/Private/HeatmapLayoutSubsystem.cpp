#include "HeatmapLayoutSubsystem.h"
#include "Components/BoxComponent.h"
#include "CrowdEscalator.h"
#include "DensityArea.h"
#include "DensityHeatmap.h"
#include "EngineUtils.h"
#include "LayoutEditorSystem.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"

DEFINE_LOG_CATEGORY_STATIC(LogHeatmapLayout, Log, All);

void UHeatmapLayoutSubsystem::OnWorldBeginPlay(UWorld& InWorld) {
	Super::OnWorldBeginPlay(InWorld);

	if (UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&InWorld)) {
		NavSys->OnNavigationGenerationFinishedDelegate.AddUniqueDynamic(this, &UHeatmapLayoutSubsystem::HandleNavigationGenerationFinished);
	}
	// A navmesh built with the level (or already built) sends no finished event: look once it's there
	TimeUntilDetect = DetectDelay;
}

void UHeatmapLayoutSubsystem::Deinitialize() {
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
				DetectLevels();
			}
		}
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
	bool bHeightsChanged = Valid.Levels.Num() != Settings.Levels.Num();
	for (int32 Index = 0; !bHeightsChanged && Index < Valid.Levels.Num(); ++Index) {
		bHeightsChanged = Valid.Levels[Index].FloorZ != Settings.Levels[Index].FloorZ;
	}
	if (bHeightsChanged) {
		bAutoLevels = false;
	}
	Settings = MoveTemp(Valid);
	bSettingsFromLayout = true;
	ApplyToHeatmaps(/*bForce*/ true);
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

bool UHeatmapLayoutSubsystem::DetectLevels() {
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
	TArray<FHeatmapLevel> Levels = HeatmapLevels::MakeLevels(FloorZs, Settings.Levels);
	if (!(Levels == Settings.Levels)) {
		UE_LOG(LogHeatmapLayout, Log, TEXT("Heatmap levels found in the navmesh: %d"), Levels.Num());
		Settings.Levels = MoveTemp(Levels);
		bSettingsFromLayout = true;
		ApplyToHeatmaps(/*bForce*/ true);
	}
	return true;
}

TArray<FDensityAreaBox> UHeatmapLayoutSubsystem::CollectAreaBoxes() const {
	// Escalators first, so a Density Area placed over one wins; Density Areas in layout order (the last placed wins), and
	// any not in the layout before them
	TArray<FDensityAreaBox> EscalatorBoxes;
	TArray<FDensityAreaBox> AreaBoxes;
	TSet<const AActor*> Seen;
	if (const ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>()) {
		for (const FLayoutObject& Object : Layout->GetObjects()) {
			if (!IsValid(Object.Actor)) {
				continue;
			}
			Seen.Add(Object.Actor);
			if (const ADensityArea* Area = Cast<ADensityArea>(Object.Actor)) {
				AreaBoxes.Add(Area->GetAreaBox());
			}
		}
	}
	TArray<FDensityAreaBox> Boxes;
	for (TActorIterator<ADensityArea> It(GetWorld()); It; ++It) {
		if (!Seen.Contains(*It)) {
			Boxes.Add(It->GetAreaBox());
		}
	}
	for (TActorIterator<ACrowdEscalator> It(GetWorld()); It; ++It) {
		if (const UBoxComponent* Walkway = It->GetBox()) {
			FDensityAreaBox& Box = EscalatorBoxes.AddDefaulted_GetRef();
			Box.Transform = Walkway->GetComponentTransform();
			Box.Extent = Walkway->GetUnscaledBoxExtent();
			Box.Type = EFruinAreaType::Stairway;
		}
	}
	Boxes.Insert(EscalatorBoxes, 0);
	Boxes.Append(AreaBoxes);
	return Boxes;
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
