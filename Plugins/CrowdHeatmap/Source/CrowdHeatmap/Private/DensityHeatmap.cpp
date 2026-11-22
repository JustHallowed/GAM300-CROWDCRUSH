// Fill out your copyright notice in the Description page of Project Settings.


#include "DensityHeatmap.h"
#include "Components/BoxComponent.h"
#include "Components/DecalComponent.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MassEntitySubsystem.h"
#include "MassEntityManager.h"
#include "MassEntityQuery.h"
#include "MassExecutionContext.h"
#include "Mass/EntityFragments.h"

namespace
{
	const TCHAR* DefaultMaterialPath = TEXT("/Game/Heatmap/M_DensityHeatmap.M_DensityHeatmap");
	const FName TextureParamName = TEXT("HeatmapTex");

	// Below this density a cell is drawn fully transparent
	constexpr float EmptyDensity = 0.02f;

	// Decals project along their local X: pointing it down lines decal Z up with world X
	const FRotator DecalRotation(-90.f, 0.f, 0.f);

	UTexture2D* MakeLayerTexture(int32 GridX, int32 GridY)
	{
		// Texture column = grid X, row = grid Y
		UTexture2D* Texture = UTexture2D::CreateTransient(GridX, GridY, PF_B8G8R8A8);
		Texture->Filter = TF_Bilinear;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		Texture->SRGB = true;
		Texture->UpdateResource();
		return Texture;
	}
}

// Sets default values
ADensityHeatmap::ADensityHeatmap()
{
 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = true;

	// Mass processes agents in the PrePhysics..PostPhysics tick groups. Sampling after them means Mass is idle
	// while we read agent transforms, and we see this frame's final positions.
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	Area = CreateDefaultSubobject<UBoxComponent>(TEXT("Area"));
	Area->SetBoxExtent(FVector(2500.f, 2200.f, 500.f));
	Area->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Area->SetCanEverAffectNavigation(false);
	Area->ShapeColor = FColor::Orange;
	RootComponent = Area;

	// The lowest level's decal (the others are made in RebuildLayers). Decal Z lines up with world X (DecalRotation).
	Decal = CreateDefaultSubobject<UDecalComponent>(TEXT("Decal"));
	Decal->SetupAttachment(Area);
	Decal->SetRelativeRotation(DecalRotation);
	Decal->SetVisibleFlag(false);

	AgentClass = ACharacter::StaticClass();
}

void ADensityHeatmap::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	const FVector Extent = Area->GetUnscaledBoxExtent();
	Decal->DecalSize = FVector(Extent.Z, Extent.Y, Extent.X);
}

// Called when the game starts or when spawned
void ADensityHeatmap::BeginPlay()
{
	Super::BeginPlay();

	if (!HeatmapMaterial)
	{
		HeatmapMaterial = LoadObject<UMaterialInterface>(nullptr, DefaultMaterialPath);
	}
	if (!HeatmapMaterial)
	{
		UE_LOG(LogTemp, Error, TEXT("DensityHeatmap: no HeatmapMaterial set and %s not found"), DefaultMaterialPath);
	}

	Scales.MakeValid();
	RebuildLayers(/*bClear*/ true);
}

// Called every frame
void ADensityHeatmap::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	TimeSinceSample += DeltaTime;
	if (TimeSinceSample >= UpdateInterval)
	{
		Sample(TimeSinceSample);
		TimeSinceSample = 0.f;
	}
}

void ADensityHeatmap::RebuildLayers(bool bClear)
{
	TArray<FDensityLevelProbe> LevelProbes = FDensityProbe::FromHeatmapLevels(*this);

	// Fewer levels: the extra ones' decals go (the first level's is the Decal component, kept)
	while (LevelLayers.Num() > LevelProbes.Num())
	{
		if (UDecalComponent* ExtraDecal = LevelLayers.Last().Decal; ExtraDecal && ExtraDecal != Decal)
		{
			ExtraDecal->DestroyComponent();
		}
		LevelLayers.Pop();
	}
	LevelLayers.SetNum(LevelProbes.Num());

	for (int32 Index = 0; Index < LevelLayers.Num(); ++Index)
	{
		FDensityHeatmapLayer& Layer = LevelLayers[Index];
		const bool bSameCells = Layer.Probe.GetGridX() == LevelProbes[Index].Probe.GetGridX()
			&& Layer.Probe.GetGridY() == LevelProbes[Index].Probe.GetGridY();
		Layer.Probe = MoveTemp(LevelProbes[Index].Probe);
		Layer.Band = LevelProbes[Index].Band;

		const int32 NumCells = Layer.Probe.GetGridX() * Layer.Probe.GetGridY();
		if (bClear || !bSameCells || Layer.LiveDensity.Num() != NumCells)
		{
			Layer.LiveDensity.Init(0.f, NumCells);
			Layer.DensityTimeSum.Init(0.0, NumCells);
		}
		if (!bSameCells || !Layer.Texture)
		{
			Layer.Texture = MakeLayerTexture(Layer.Probe.GetGridX(), Layer.Probe.GetGridY());
		}
		SetUpLayerDecal(Layer, Index);
	}
	if (bClear)
	{
		SampledTime = 0.0;
	}

	BuiltAreaTransform = Area->GetComponentTransform();
	BuiltExtent = Area->GetUnscaledBoxExtent();
	BuiltCellSize = FMath::Max(CellSize, 1.f);
	++SetupRevision;

	UpdateDecalVisibility();
	RefreshDisplay();
}

void ADensityHeatmap::SetUpLayerDecal(FDensityHeatmapLayer& Layer, int32 LayerIndex)
{
	if (!Layer.Decal)
	{
		if (LayerIndex == 0)
		{
			Layer.Decal = Decal;
		}
		else
		{
			Layer.Decal = NewObject<UDecalComponent>(this, NAME_None, RF_Transient);
			Layer.Decal->SetupAttachment(Area);
			Layer.Decal->SetRelativeRotation(DecalRotation);
			Layer.Decal->RegisterComponent();
		}
	}

	// Over the level's band only, in the area's unscaled space (the decal is attached to it): it colours the level's floor,
	// and the half of an escalator in its band, not the floors above or below
	const FVector Extent = Area->GetUnscaledBoxExtent();
	const double ScaleZ = FMath::Max(FMath::Abs(Area->GetComponentScale().Z), UE_SMALL_NUMBER);
	const double AreaZ = Area->GetComponentLocation().Z;
	const double LocalCentreZ = (0.5 * (Layer.Band.Bottom + Layer.Band.Top) - AreaZ) / ScaleZ;
	const double LocalHalfHeight = FMath::Max(0.5 * (Layer.Band.Top - Layer.Band.Bottom) / ScaleZ, 1.0);
	Layer.Decal->SetRelativeLocation(FVector(0.0, 0.0, LocalCentreZ));
	Layer.Decal->DecalSize = FVector(LocalHalfHeight, Extent.Y, Extent.X);
	Layer.Decal->MarkRenderStateDirty();

	if (HeatmapMaterial)
	{
		if (!Layer.MID)
		{
			Layer.MID = UMaterialInstanceDynamic::Create(HeatmapMaterial, this);
			Layer.Decal->SetDecalMaterial(Layer.MID);
		}
		Layer.MID->SetTextureParameterValue(TextureParamName, Layer.Texture);
	}
}

void ADensityHeatmap::UpdateDecalVisibility()
{
	for (const FDensityHeatmapLayer& Layer : LevelLayers)
	{
		if (!Layer.Decal)
		{
			continue;
		}
		const bool bLevelShown = !Levels.IsValidIndex(Layer.Band.LevelIndex) || Levels[Layer.Band.LevelIndex].bVisible;
		Layer.Decal->SetVisibility(bHeatmapVisible && bLevelShown && Layer.MID != nullptr);
	}
}

void ADensityHeatmap::SyncLayersWithArea()
{
	constexpr float Tolerance = 0.01f;
	if (BuiltAreaTransform.Equals(Area->GetComponentTransform(), Tolerance)
		&& BuiltExtent.Equals(Area->GetUnscaledBoxExtent(), Tolerance)
		&& FMath::IsNearlyEqual(BuiltCellSize, FMath::Max(CellSize, 1.f), Tolerance))
	{
		return;
	}
	// Levels whose cells only moved or turned keep their densities; resized ones start empty
	RebuildLayers(/*bClear*/ false);
}

void ADensityHeatmap::ResetCounts()
{
	for (FDensityHeatmapLayer& Layer : LevelLayers)
	{
		Layer.Probe.ResetCounts();
	}
}

void ADensityHeatmap::AddPosition(const FVector& WorldLocation)
{
	// Each level's probe takes only the positions in its band
	for (FDensityHeatmapLayer& Layer : LevelLayers)
	{
		Layer.Probe.AddPosition(WorldLocation);
	}
}

void ADensityHeatmap::AccumulateCounts(float Alpha, double Dt)
{
	SampledTime += Dt;
	for (FDensityHeatmapLayer& Layer : LevelLayers)
	{
		const TConstArrayView<float> Counts = Layer.Probe.GetCounts();
		const float CellAreaM2 = Layer.Probe.GetCellAreaM2();
		for (int32 i = 0; i < Counts.Num(); ++i)
		{
			const float Density = Counts[i] / CellAreaM2;
			Layer.LiveDensity[i] += (Density - Layer.LiveDensity[i]) * Alpha;
			Layer.DensityTimeSum[i] += Density * Dt;
		}
	}
}

void ADensityHeatmap::Sample(float DeltaTime)
{
	if (LevelLayers.IsEmpty())
	{
		return;
	}

	SyncLayersWithArea();
	ResetCounts();

	// Actor agents
	UClass* CountedClass = AgentClass ? AgentClass.Get() : APawn::StaticClass();
	for (TActorIterator<APawn> It(GetWorld(), CountedClass); It; ++It)
	{
		const APawn* Agent = *It;
		if (!Agent->IsPlayerControlled())
		{
			AddPosition(Agent->GetActorLocation());
		}
	}

	// Mass agents
	UMassEntitySubsystem* EntitySubsystem = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
	if (EntitySubsystem && !EntitySubsystem->GetEntityManager().IsProcessing())
	{
		FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();

		if (!bAgentQueryReady)
		{
			AgentQuery.Initialize(EntityManager.AsShared());
			AgentQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
			bAgentQueryReady = true;
		}

		FMassExecutionContext Context = EntityManager.CreateExecutionContext(0.f);
		AgentQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& ChunkContext)
		{
			const TConstArrayView<FTransformFragment> Transforms = ChunkContext.GetFragmentView<FTransformFragment>();
			for (int32 i = 0; i < ChunkContext.GetNumEntities(); ++i)
			{
				AddPosition(Transforms[i].GetTransform().GetLocation());
			}
		});
	}

	const float Alpha = SmoothingTime > 0.f ? 1.f - FMath::Exp(-DeltaTime / SmoothingTime) : 1.f;
	AccumulateCounts(Alpha, DeltaTime);
	RefreshDisplay();
}

void ADensityHeatmap::AddRecordedSample(TConstArrayView<FVector> Positions, double Dt)
{
	if (LevelLayers.IsEmpty())
	{
		return;
	}

	SyncLayersWithArea();
	ResetCounts();
	for (const FVector& Location : Positions)
	{
		AddPosition(Location);
	}
	AccumulateCounts(/*Alpha: unsmoothed*/ 1.f, Dt);
}

void ADensityHeatmap::RefreshDisplay()
{
	PeakDensity = 0.f;
	for (FDensityHeatmapLayer& Layer : LevelLayers)
	{
		Layer.PeakDensity = Layer.WorstLevelValue = Layer.WorstDensity = 0.f;
		Layer.WorstAreaType = EFruinAreaType::Walkway;
		for (int32 i = 0; i < Layer.LiveDensity.Num(); ++i)
		{
			const float Density = GetShownDensity(Layer, i);
			Layer.PeakDensity = FMath::Max(Layer.PeakDensity, Density);
			const EFruinAreaType AreaType = Layer.Probe.GetAreaType(i);
			const float LevelValue = Scales.Get(AreaType).GetLevelValue(Density);
			if (LevelValue > Layer.WorstLevelValue)
			{
				Layer.WorstLevelValue = LevelValue;
				Layer.WorstDensity = Density;
				Layer.WorstAreaType = AreaType;
			}
		}
		PeakDensity = FMath::Max(PeakDensity, Layer.PeakDensity);
	}
	UploadTextures();
}

void ADensityHeatmap::UploadTextures()
{
	for (const FDensityHeatmapLayer& Layer : LevelLayers)
	{
		if (!Layer.Texture || !Layer.Probe.IsConfigured())
		{
			continue;
		}

		const int32 GridX = Layer.Probe.GetGridX();
		const int32 GridY = Layer.Probe.GetGridY();
		const int32 NumCells = GridX * GridY;
		FColor* Pixels = new FColor[NumCells];
		for (int32 i = 0; i < NumCells; ++i)
		{
			Pixels[i] = DensityToColor(GetShownDensity(Layer, i), Layer.Probe.GetAreaType(i));
		}

		// Both buffers are freed on the render thread once the upload is done
		FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, GridX, GridY);
		Layer.Texture->UpdateTextureRegions(0, 1, Region, GridX * sizeof(FColor), sizeof(FColor),
			reinterpret_cast<uint8*>(Pixels),
			[](uint8* SrcData, const FUpdateTextureRegion2D* Regions)
			{
				delete[] reinterpret_cast<FColor*>(SrcData);
				delete Regions;
			});
	}
}

float ADensityHeatmap::GetShownDensity(const FDensityHeatmapLayer& Layer, int32 Cell) const
{
	if (Mode == EHeatmapMode::Live)
	{
		return Layer.LiveDensity[Cell];
	}
	return SampledTime > 0.0 ? float(Layer.DensityTimeSum[Cell] / SampledTime) : 0.f;
}

FColor ADensityHeatmap::DensityToColor(float Value, EFruinAreaType AreaType) const
{
	if (Value < EmptyDensity)
	{
		return FColor(0, 0, 0, 0);
	}

	if (ColorScale == EHeatmapColorScale::FruinLOS)
	{
		switch (Scales.Get(AreaType).GetLevel(Value))
		{
		case TEXT('A'): return FColor(  0, 170,  60, 110);
		case TEXT('B'): return FColor(120, 200,  40, 140);
		case TEXT('C'): return FColor(240, 220,   0, 170);
		case TEXT('D'): return FColor(255, 140,   0, 190);
		case TEXT('E'): return FColor(230,  30,  20, 210);
		default:        return FColor(150,   0, 120, 230); // F
		}
	}

	static const FLinearColor Stops[] = {
		FLinearColor(0.f, 0.2f, 1.f),
		FLinearColor(0.f, 0.8f, 0.2f),
		FLinearColor(1.f, 0.9f, 0.f),
		FLinearColor(1.f, 0.f, 0.f),
	};
	const float T = FMath::Clamp(Value / MaxDensity, 0.f, 1.f) * (UE_ARRAY_COUNT(Stops) - 1);
	const int32 Index = FMath::Min(FMath::FloorToInt(T), int32(UE_ARRAY_COUNT(Stops)) - 2);
	FLinearColor Color = FMath::Lerp(Stops[Index], Stops[Index + 1], T - Index);
	Color.A = FMath::Lerp(0.35f, 0.85f, T / (UE_ARRAY_COUNT(Stops) - 1));
	return Color.ToFColor(true);
}

void ADensityHeatmap::SetHeatmapVisible(bool bVisible)
{
	bHeatmapVisible = bVisible;
	UpdateDecalVisibility();
}

FDensityHeatmapSettings ADensityHeatmap::GetSettings() const
{
	FDensityHeatmapSettings Settings;
	Settings.Scales = Scales;
	Settings.Levels = Levels;
	Settings.ColorScale = ColorScale;
	Settings.MaxDensity = MaxDensity;
	Settings.Mode = Mode;
	Settings.SmoothingTime = SmoothingTime;
	Settings.CellSize = CellSize;
	return Settings;
}

void ADensityHeatmap::ApplySettings(const FDensityHeatmapSettings& InSettings)
{
	FDensityHeatmapSettings Settings = InSettings;
	Settings.MakeValid();

	const bool bScalesChanged = !(Scales == Settings.Scales);
	const bool bLevelsChanged = !(Levels == Settings.Levels);
	const bool bCellsChanged = CellSize != Settings.CellSize;

	Scales = Settings.Scales;
	ColorScale = Settings.ColorScale;
	MaxDensity = Settings.MaxDensity;
	Mode = Settings.Mode;
	SmoothingTime = Settings.SmoothingTime;
	CellSize = Settings.CellSize;

	// Only the heights make new grids: a level renamed or hidden keeps its densities
	const bool bBandsChanged = Levels.Num() != Settings.Levels.Num() || [&]() {
		for (int32 Index = 0; Index < Levels.Num(); ++Index)
		{
			if (Levels[Index].FloorZ != Settings.Levels[Index].FloorZ)
			{
				return true;
			}
		}
		return false;
	}();
	Levels = Settings.Levels;

	if (bScalesChanged || bLevelsChanged)
	{
		++SetupRevision;
	}
	if (!HasActorBegunPlay())
	{
		return;	// BeginPlay builds the grids with them
	}
	if (bBandsChanged || bCellsChanged)
	{
		RebuildLayers(/*bClear*/ true);
	}
	else
	{
		UpdateDecalVisibility();
		RefreshDisplay();
	}
}

void ADensityHeatmap::SetLevels(const TArray<FHeatmapLevel>& NewLevels)
{
	FDensityHeatmapSettings Settings = GetSettings();
	Settings.Levels = NewLevels;
	ApplySettings(Settings);
}

void ADensityHeatmap::SetAreaBoxes(TArray<FDensityAreaBox> Boxes)
{
	if (Boxes == AreaBoxes)
	{
		return;
	}
	AreaBoxes = MoveTemp(Boxes);
	++SetupRevision;
	for (FDensityHeatmapLayer& Layer : LevelLayers)
	{
		Layer.Probe.SetAreaTypes(AreaBoxes);
	}
	if (HasActorBegunPlay())
	{
		RefreshDisplay();
	}
}

TArray<FHeatmapLevelPeak> ADensityHeatmap::GetLevelPeaks() const
{
	TArray<FHeatmapLevelPeak> Peaks;
	for (const FDensityHeatmapLayer& Layer : LevelLayers)
	{
		FHeatmapLevelPeak& Peak = Peaks.AddDefaulted_GetRef();
		Peak.LevelIndex = Layer.Band.LevelIndex;
		Peak.PeakDensity = Layer.PeakDensity;
		Peak.WorstLevelValue = Layer.WorstLevelValue;
		Peak.WorstDensity = Layer.WorstDensity;
		Peak.WorstAreaType = Layer.WorstAreaType;
		Peak.WorstLevel = Scales.Get(Layer.WorstAreaType).GetLevel(Layer.WorstDensity);
	}
	return Peaks;
}

TCHAR ADensityHeatmap::GetWorstLevel() const
{
	const FDensityHeatmapLayer* Worst = nullptr;
	for (const FDensityHeatmapLayer& Layer : LevelLayers)
	{
		if (!Worst || Layer.WorstLevelValue > Worst->WorstLevelValue)
		{
			Worst = &Layer;
		}
	}
	return Worst ? Scales.Get(Worst->WorstAreaType).GetLevel(Worst->WorstDensity) : TEXT('A');
}

const FDensityHeatmapLayer* ADensityHeatmap::FindLayerAt(const FVector& WorldLocation, int32& OutCell) const
{
	for (const FDensityHeatmapLayer& Layer : LevelLayers)
	{
		const int32 Cell = Layer.Probe.GetCellIndex(WorldLocation);
		if (Layer.LiveDensity.IsValidIndex(Cell))
		{
			OutCell = Cell;
			return &Layer;
		}
	}
	OutCell = INDEX_NONE;
	return nullptr;
}

float ADensityHeatmap::GetDensityAt(const FVector& WorldLocation) const
{
	int32 Cell;
	const FDensityHeatmapLayer* Layer = FindLayerAt(WorldLocation, Cell);
	return Layer ? GetShownDensity(*Layer, Cell) : 0.f;
}

EFruinAreaType ADensityHeatmap::GetAreaTypeAt(const FVector& WorldLocation) const
{
	int32 Cell;
	const FDensityHeatmapLayer* Layer = FindLayerAt(WorldLocation, Cell);
	return Layer ? Layer->Probe.GetAreaType(Cell) : EFruinAreaType::Walkway;
}

TCHAR ADensityHeatmap::GetLevelOfServiceAt(const FVector& WorldLocation) const
{
	return Scales.Get(GetAreaTypeAt(WorldLocation)).GetLevel(GetDensityAt(WorldLocation));
}

void ADensityHeatmap::ResetCumulative()
{
	for (FDensityHeatmapLayer& Layer : LevelLayers)
	{
		for (double& Sum : Layer.DensityTimeSum)
		{
			Sum = 0.0;
		}
	}
	SampledTime = 0.0;
}

void ADensityHeatmap::SetArea(const FVector& Center, const FVector& HalfSize) {
	SetActorLocation(Center);
	Area->SetBoxExtent(HalfSize);
	Decal->DecalSize = FVector(HalfSize.Z, HalfSize.Y, HalfSize.X);
	Decal->MarkRenderStateDirty();

	// The grids and their textures are sized to the area, so make them again
	if (HasActorBegunPlay()) {
		RebuildLayers(/*bClear*/ true);
	}
}

void ADensityHeatmap::ResetDensity() {
	ResetCumulative();
	for (FDensityHeatmapLayer& Layer : LevelLayers) {
		for (float& Density : Layer.LiveDensity) {
			Density = 0.f;
		}
	}
	//RefreshDisplay so the heatmap textures are updated immediately to reflect the reset densities (and the peaks are 0);
	//otherwise they would only update at the next sample
	RefreshDisplay();
}
