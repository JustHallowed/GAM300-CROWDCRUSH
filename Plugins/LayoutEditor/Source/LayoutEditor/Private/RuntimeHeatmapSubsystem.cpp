#include "RuntimeHeatmapSubsystem.h"
#include "Components/BoxComponent.h"
#include "DensityHeatmap.h"
#include "EngineUtils.h"
#include "LayoutEditorSystem.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY_STATIC(LogRuntimeHeatmap, Log, All);

namespace RuntimeHeatmap {
	constexpr double Margin = 500.0;			// Measured area kept around the outermost objects (5 m)
	constexpr double SnapSize = 500.0;			// Edges are rounded out to 5 m, so small moves don't resize (and reset) it
	constexpr double BelowObjects = 100.0;		// Height measured below the lowest object (1 m)
	constexpr double AboveObjects = 300.0;		// and above the highest (3 m)
	constexpr float FitInterval = 0.5f;			// How often the layout is checked, in seconds

	double SnapDown(double Value) { return FMath::FloorToDouble(Value / SnapSize) * SnapSize; }
	double SnapUp(double Value) { return FMath::CeilToDouble(Value / SnapSize) * SnapSize; }
}

URuntimeHeatmapSubsystem::URuntimeHeatmapSubsystem() {
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(TEXT("/Game/Heatmap/M_DensityHeatmap.M_DensityHeatmap"));
	HeatmapMaterial = Material.Object;
}

void URuntimeHeatmapSubsystem::Tick(float DeltaTime) {
	using namespace RuntimeHeatmap;
	Super::Tick(DeltaTime);

	if (bLevelHasHeatmap) {
		return;
	}

	TimeUntilFit -= DeltaTime;
	if (TimeUntilFit > 0.f) return;
	TimeUntilFit = FitInterval;

	// Checked every time, not just at the start: with World Partition the level's own heatmap can stream in after BeginPlay
	if (HasLevelHeatmap()) {
		bLevelHasHeatmap = true;
		if (IsValid(Heatmap)) {
			Heatmap->Destroy();
			UE_LOG(LogRuntimeHeatmap, Log, TEXT("The level's own heatmap loaded: removed the created one"));
		}
		Heatmap = nullptr;
		return;
	}

	FitToLayout();
}

bool URuntimeHeatmapSubsystem::HasLevelHeatmap() const {
	for (TActorIterator<ADensityHeatmap> It(GetWorld()); It; ++It) {
		if (*It != Heatmap) {
			return true;
		}
	}
	return false;
}

void URuntimeHeatmapSubsystem::FitToLayout() {
	using namespace RuntimeHeatmap;
	const ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>();
	const FBox ObjectsArea = Layout ? Layout->GetLayoutBounds() : FBox(ForceInit);
	if (!ObjectsArea.IsValid) return; // Nothing placed yet

	const FBox WantedArea(
		FVector(SnapDown(ObjectsArea.Min.X - Margin), SnapDown(ObjectsArea.Min.Y - Margin), ObjectsArea.Min.Z - BelowObjects),
		FVector(SnapUp(ObjectsArea.Max.X + Margin), SnapUp(ObjectsArea.Max.Y + Margin), ObjectsArea.Max.Z + AboveObjects));

	// Only ever grows: resizing starts the heatmap again from empty
	const FBox NewArea = CoveredArea.IsValid ? (CoveredArea + WantedArea) : WantedArea;
	if (CoveredArea.IsValid && NewArea.Equals(CoveredArea)) return;
	
	CoveredArea = NewArea;
	const FVector Center = CoveredArea.GetCenter();
	const FVector HalfSize = CoveredArea.GetExtent();

	if (IsValid(Heatmap)) {
		Heatmap->SetArea(Center, HalfSize);
	} else {
		// Does at runtime same as ADensityHeatmap in the editor using M_DensityHeatmap.
		Heatmap = GetWorld()->SpawnActorDeferred<ADensityHeatmap>(ADensityHeatmap::StaticClass(), FTransform(Center));
		if (!Heatmap) {
			UE_LOG(LogRuntimeHeatmap, Error, TEXT("Couldn't create a density heatmap"));
			return;
		}
		Heatmap->SetFlags(RF_Transient);
		Heatmap->HeatmapMaterial = HeatmapMaterial;
		Heatmap->Area->SetBoxExtent(HalfSize);
		Heatmap->FinishSpawning(FTransform(Center));
	}

	UE_LOG(LogRuntimeHeatmap, Log, TEXT("Heatmap now measures %.0f x %.0f x %.0f m around %s"),
		2.0 * HalfSize.X / 100.0, 2.0 * HalfSize.Y / 100.0, 2.0 * HalfSize.Z / 100.0, *(Center / 100.0).ToCompactString());
}

//Require by Unreal, let profiler measure how long this take each frame
TStatId URuntimeHeatmapSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(URuntimeHeatmapSubsystem, STATGROUP_Tickables);
}

bool URuntimeHeatmapSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}
