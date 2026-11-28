// Fill out your copyright notice in the Description page of Project Settings.

#include "RuntimeNavigationSubsystem.h"

#include "Components/BrushComponent.h"
#include "EngineUtils.h"
#include "LayoutEditorSystem.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "PhysicsEngine/BodySetup.h"

DEFINE_LOG_CATEGORY_STATIC(LogRuntimeNavigation, Log, All);

namespace RuntimeNavigation {
	constexpr float AgentRadius = 40.f;			// The radius that the agent use to stay away from walls
	constexpr float AgentMaxSlope = 70.f;		// Generated permissively: UNavRefinementSubsystem blocks the slopes that are too steep
	constexpr double Margin = 1000.0;			// Walkable area kept around the outermost objects (10 m)
	constexpr double SnapSize = 1000.0;			// Box edges are rounded out to 10 m, so small moves don't resize it
	constexpr double BelowObjects = 500.0;		// Height covered below the lowest object (5 m)
	constexpr double AboveObjects = 1000.0;		// and above the highest (10 m)
	constexpr float FitInterval = 0.5f;			// How often the layout is checked, in seconds
	constexpr float CellSize = 10.f;			// Horizontal voxel size (the engine's default is about 19): finer cells give smaller polygons and truer slopes
	constexpr float CellHeight = 5.f;			// Vertical voxel size (the default is about 10): heights, and so measured slopes, get more precise

	double SnapDown(double Value) { return FMath::FloorToDouble(Value / SnapSize) * SnapSize; }
	double SnapUp(double Value) { return FMath::CeilToDouble(Value / SnapSize) * SnapSize; }

	// What the navmesh is generated with. Set when it is created and again when the engine registers it, as the engine
	// overwrites some of these with the project's defaults at that point
	void ApplyGenerationSettings(ARecastNavMesh& NavMesh) {
		NavMesh.AgentRadius = AgentRadius;
		NavMesh.AgentMaxSlope = AgentMaxSlope;
		NavMesh.NavMeshResolutionParams[static_cast<uint8>(ENavigationDataResolution::Default)].CellSize = CellSize;
		NavMesh.CellHeight = CellHeight;
	}
}

void URuntimeNavigationSubsystem::Tick(float DeltaTime) {
	using namespace RuntimeNavigation;
	Super::Tick(DeltaTime);

	if (!bCheckedLevel) {
		bCheckedLevel = true;
		SetUpIfMissing();
	}

	if (!bManaging) return;

	if (!bNavMeshReady) FinishNavMeshSetup();

	TimeUntilFit -= DeltaTime;
	if (TimeUntilFit <= 0.f) {
		TimeUntilFit = FitInterval;
		FitBoundsToLayout();
	}
}

void URuntimeNavigationSubsystem::SetUpIfMissing() {
	using namespace RuntimeNavigation;
	UWorld* World = GetWorld();
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!NavSys) {
		UE_LOG(LogRuntimeNavigation, Warning, TEXT("No navigation system in this map: agents can't walk"));
		return;
	}

	// The map has its own navigation, set up in the editor: leave it alone
	if (TActorIterator<ANavMeshBoundsVolume>(World) || TActorIterator<ARecastNavMesh>(World)) return;

	// Create the navmesh ourselves so it can be set to Dynamic (rebuilds while playing). 
	NavMesh = World->SpawnActorDeferred<ARecastNavMesh>(ARecastNavMesh::StaticClass(), FTransform::Identity);
	if (!NavMesh) {
		UE_LOG(LogRuntimeNavigation, Error, TEXT("Couldn't create a navmesh"));
		return;
	}
	NavMesh->SetFlags(RF_Transient);
	const FEnumProperty* RuntimeGenerationProperty = FindFProperty<FEnumProperty>(ANavigationData::StaticClass(), TEXT("RuntimeGeneration"));
	if (!RuntimeGenerationProperty) {
		UE_LOG(LogRuntimeNavigation, Error, TEXT("ANavigationData::RuntimeGeneration not found: the navmesh can't be made Dynamic"));
		NavMesh->Destroy();
		NavMesh = nullptr;
		return;
	}
	RuntimeGenerationProperty->GetUnderlyingProperty()->SetIntPropertyValue(RuntimeGenerationProperty->ContainerPtrToValuePtr<void>(NavMesh), static_cast<int64>(ERuntimeGenerationType::Dynamic));
	
	ApplyGenerationSettings(*NavMesh);
	NavMesh->FinishSpawning(FTransform::Identity);

	// The bounds box is created by FitBoundsToLayout once there is something to cover
	bManaging = true;
	UE_LOG(LogRuntimeNavigation, Log, TEXT("This map has no navigation: created a Dynamic navmesh that follows the layout"));
}

void URuntimeNavigationSubsystem::FinishNavMeshSetup() {
	using namespace RuntimeNavigation;
	// The engine registers the navmesh once there are bounds to build in, and then overwrites its agent size with the
	// project's default agent. Put ours back and build.
	if (!IsValid(NavMesh) || !NavMesh->IsRegistered()) {
		return;
	}
	
	ApplyGenerationSettings(*NavMesh);

	NavMesh->ConditionalConstructGenerator(); // Picks up the agent size
	NavMesh->RebuildAll();
	bNavMeshReady = true;

	UE_LOG(LogRuntimeNavigation, Log, TEXT("Navmesh registered (agent radius %.0f cm, %s), building"), NavMesh->AgentRadius,
		NavMesh->GetRuntimeGenerationMode() == ERuntimeGenerationType::Dynamic ? TEXT("Dynamic") : TEXT("NOT Dynamic"));
}

void URuntimeNavigationSubsystem::FitBoundsToLayout() {
	using namespace RuntimeNavigation;
	const ULayoutEditorSystem* Layout = GetWorld()->GetSubsystem<ULayoutEditorSystem>();
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (!Layout || !NavSys) {
		return;
	}

	const FBox ObjectsArea = Layout->GetLayoutBounds();
	if (!ObjectsArea.IsValid) {
		return; // Nothing placed yet: nowhere to walk
	}

	const FBox WantedArea(
		FVector(SnapDown(ObjectsArea.Min.X - Margin), SnapDown(ObjectsArea.Min.Y - Margin), SnapDown(ObjectsArea.Min.Z - BelowObjects)),
		FVector(SnapUp(ObjectsArea.Max.X + Margin), SnapUp(ObjectsArea.Max.Y + Margin), SnapUp(ObjectsArea.Max.Z + AboveObjects)));

	// Only ever grows: a resize rebuilds the whole box, so it shouldn't happen on every move
	const FBox NewArea = CoveredArea.IsValid ? (CoveredArea + WantedArea) : WantedArea;
	if (CoveredArea.IsValid && NewArea.Equals(CoveredArea)) {
		return;
	}
	CoveredArea = NewArea;
	const FVector Size = CoveredArea.GetSize();

	if (!IsValid(BoundsVolume)) {
		// The box's size normally comes from a brush drawn in the editor, which doesn't exist in a packaged game; a box
		// collision shape gives the brush component (and so the navigation system) the same bounds. The volume registers
		// with the navigation system as soon as it's spawned, still empty, so its real size is sent below like any resize.
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		BoundsVolume = GetWorld()->SpawnActor<ANavMeshBoundsVolume>(SpawnParams);
		if (!BoundsVolume) {
			UE_LOG(LogRuntimeNavigation, Error, TEXT("Couldn't create a navigation bounds box"));
			return;
		}
		UBrushComponent* Brush = BoundsVolume->GetBrushComponent();
		Brush->SetMobility(EComponentMobility::Movable); // It's moved as the layout grows
		UBodySetup* BodySetup = NewObject<UBodySetup>(Brush, NAME_None, RF_Transient);
		BodySetup->AggGeom.BoxElems.AddDefaulted();
		Brush->BrushBodySetup = BodySetup;
	}

	UBrushComponent* Brush = BoundsVolume->GetBrushComponent();
	FKBoxElem& Box = Brush->BrushBodySetup->AggGeom.BoxElems[0];
	Box.X = Size.X;
	Box.Y = Size.Y;
	Box.Z = Size.Z;
	BoundsVolume->SetActorLocation(CoveredArea.GetCenter());
	Brush->UpdateBounds();
	NavSys->OnNavigationBoundsUpdated(BoundsVolume);

	UE_LOG(LogRuntimeNavigation, Log, TEXT("Walkable area now covers %.0f x %.0f x %.0f m around %s"),
		Size.X / 100.0, Size.Y / 100.0, Size.Z / 100.0, *(CoveredArea.GetCenter() / 100.0).ToCompactString());
}

// Required by Unreal: lets the profiler measure how long this takes each frame
TStatId URuntimeNavigationSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(URuntimeNavigationSubsystem, STATGROUP_Tickables);
}

bool URuntimeNavigationSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}
