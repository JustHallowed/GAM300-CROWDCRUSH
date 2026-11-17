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
	constexpr int32 MaxGridDim = 1024;

	// Below this density a cell is drawn fully transparent
	constexpr float EmptyDensity = 0.02f;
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

	// Decals project along their local X, so point X down. Decal Z then lines up with world X.
	Decal = CreateDefaultSubobject<UDecalComponent>(TEXT("Decal"));
	Decal->SetupAttachment(Area);
	Decal->SetRelativeRotation(FRotator(-90.f, 0.f, 0.f));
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

	InitGrid();

	if (!HeatmapMaterial)
	{
		HeatmapMaterial = LoadObject<UMaterialInterface>(nullptr, DefaultMaterialPath);
	}
	if (!HeatmapMaterial)
	{
		UE_LOG(LogTemp, Error, TEXT("DensityHeatmap: no HeatmapMaterial set and %s not found"), DefaultMaterialPath);
		return;
	}

	HeatmapMID = UMaterialInstanceDynamic::Create(HeatmapMaterial, this);
	HeatmapMID->SetTextureParameterValue(TextureParamName, HeatmapTexture);
	Decal->SetDecalMaterial(HeatmapMID);
	Decal->SetVisibility(true);

	UploadTexture();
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

void ADensityHeatmap::InitGrid()
{
	const FVector Size = 2.f * Area->GetUnscaledBoxExtent() * Area->GetComponentScale().GetAbs();

	GridX = FMath::Clamp(FMath::CeilToInt(Size.X / CellSize), 1, MaxGridDim);
	GridY = FMath::Clamp(FMath::CeilToInt(Size.Y / CellSize), 1, MaxGridDim);

	// Cells are stretched slightly so a whole number of them fills the area
	CellAreaM2 = (Size.X / GridX) * (Size.Y / GridY) / 10000.f;

	const int32 NumCells = GridX * GridY;
	Counts.Init(0.f, NumCells);
	LiveDensity.Init(0.f, NumCells);
	DensityTimeSum.Init(0.0, NumCells);
	SampledTime = 0.0;
	PeakDensity = 0.f;

	// Texture column = grid X, row = grid Y
	HeatmapTexture = UTexture2D::CreateTransient(GridX, GridY, PF_B8G8R8A8);
	HeatmapTexture->Filter = TF_Bilinear;
	HeatmapTexture->AddressX = TA_Clamp;
	HeatmapTexture->AddressY = TA_Clamp;
	HeatmapTexture->SRGB = true;
	HeatmapTexture->UpdateResource();
}

bool ADensityHeatmap::LocalToGrid(const FVector& WorldLocation, float& OutX, float& OutY) const
{
	const FVector Local = Area->GetComponentTransform().InverseTransformPosition(WorldLocation);
	const FVector Extent = Area->GetUnscaledBoxExtent();

	if (FMath::Abs(Local.X) > Extent.X || FMath::Abs(Local.Y) > Extent.Y || FMath::Abs(Local.Z) > Extent.Z)
	{
		return false;
	}

	// Continuous coordinates where integer values are cell centres
	OutX = (Local.X + Extent.X) / (2.f * Extent.X) * GridX - 0.5f;
	OutY = (Local.Y + Extent.Y) / (2.f * Extent.Y) * GridY - 0.5f;
	return true;
}

void ADensityHeatmap::Sample(float DeltaTime)
{
	if (Counts.IsEmpty())
	{
		return;
	}

	FMemory::Memzero(Counts.GetData(), Counts.Num() * sizeof(float));

	// Actor agents
	UClass* CountedClass = AgentClass ? AgentClass.Get() : APawn::StaticClass();
	for (TActorIterator<APawn> It(GetWorld(), CountedClass); It; ++It)
	{
		const APawn* Agent = *It;
		if (!Agent->IsPlayerControlled())
		{
			SplatToCounts(Agent->GetActorLocation());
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
				SplatToCounts(Transforms[i].GetTransform().GetLocation());
			}
		});
	}

	const float Alpha = SmoothingTime > 0.f ? 1.f - FMath::Exp(-DeltaTime / SmoothingTime) : 1.f;
	SampledTime += DeltaTime;

	for (int32 i = 0; i < Counts.Num(); ++i)
	{
		const float Density = Counts[i] / CellAreaM2;
		LiveDensity[i] += (Density - LiveDensity[i]) * Alpha;
		DensityTimeSum[i] += Density * DeltaTime;
	}

	RefreshDisplay();
}

void ADensityHeatmap::SplatToCounts(const FVector& Location)
{
	// Split each agent across the 4 nearest cells so the map doesn't jump as agents cross cell borders
	float GX, GY;
	if (!LocalToGrid(Location, GX, GY))
	{
		return;
	}

	const int32 X0 = FMath::FloorToInt(GX);
	const int32 Y0 = FMath::FloorToInt(GY);
	const float TX = GX - X0;
	const float TY = GY - Y0;

	auto Add = [this](int32 X, int32 Y, float Weight)
	{
		X = FMath::Clamp(X, 0, GridX - 1);
		Y = FMath::Clamp(Y, 0, GridY - 1);
		Counts[Y * GridX + X] += Weight;
	};
	Add(X0,     Y0,     (1.f - TX) * (1.f - TY));
	Add(X0 + 1, Y0,     TX         * (1.f - TY));
	Add(X0,     Y0 + 1, (1.f - TX) * TY);
	Add(X0 + 1, Y0 + 1, TX         * TY);
}

void ADensityHeatmap::AddRecordedSample(TConstArrayView<FVector> Positions, double Dt)
{
	if (Counts.IsEmpty())
	{
		return;
	}

	FMemory::Memzero(Counts.GetData(), Counts.Num() * sizeof(float));
	for (const FVector& Location : Positions)
	{
		SplatToCounts(Location);
	}

	SampledTime += Dt;
	for (int32 i = 0; i < Counts.Num(); ++i)
	{
		const float Density = Counts[i] / CellAreaM2;
		LiveDensity[i] = Density;
		DensityTimeSum[i] += Density * Dt;
	}
}

void ADensityHeatmap::RefreshDisplay()
{
	PeakDensity = 0.f;
	for (int32 i = 0; i < Counts.Num(); ++i)
	{
		PeakDensity = FMath::Max(PeakDensity, GetShownDensity(i));
	}
	UploadTexture();
}

void ADensityHeatmap::UploadTexture()
{
	if (!HeatmapTexture || Counts.IsEmpty())
	{
		return;
	}

	const int32 NumCells = GridX * GridY;
	FColor* Pixels = new FColor[NumCells];
	for (int32 i = 0; i < NumCells; ++i)
	{
		Pixels[i] = DensityToColor(GetShownDensity(i));
	}

	// Both buffers are freed on the render thread once the upload is done
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, GridX, GridY);
	HeatmapTexture->UpdateTextureRegions(0, 1, Region, GridX * sizeof(FColor), sizeof(FColor),
		reinterpret_cast<uint8*>(Pixels),
		[](uint8* SrcData, const FUpdateTextureRegion2D* Regions)
		{
			delete[] reinterpret_cast<FColor*>(SrcData);
			delete Regions;
		});
}

float ADensityHeatmap::GetShownDensity(int32 Cell) const
{
	if (Mode == EHeatmapMode::Live)
	{
		return LiveDensity[Cell];
	}
	return SampledTime > 0.0 ? float(DensityTimeSum[Cell] / SampledTime) : 0.f;
}

TCHAR ADensityHeatmap::GetFruinLevel(float Density)
{
	// Fruin walkway LOS thresholds in people/m^2
	if (Density < 0.31f) return TEXT('A');
	if (Density < 0.43f) return TEXT('B');
	if (Density < 0.72f) return TEXT('C');
	if (Density < 1.08f) return TEXT('D');
	if (Density < 2.17f) return TEXT('E');
	return TEXT('F');
}

FColor ADensityHeatmap::DensityToColor(float Value) const
{
	if (Value < EmptyDensity)
	{
		return FColor(0, 0, 0, 0);
	}

	if (ColorScale == EHeatmapColorScale::FruinLOS)
	{
		switch (GetFruinLevel(Value))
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
	Decal->SetVisibility(bVisible && HeatmapMID != nullptr);
}

float ADensityHeatmap::GetDensityAt(const FVector& WorldLocation) const
{
	float GX, GY;
	if (Counts.IsEmpty() || !LocalToGrid(WorldLocation, GX, GY))
	{
		return 0.f;
	}

	const int32 X = FMath::Clamp(FMath::RoundToInt(GX), 0, GridX - 1);
	const int32 Y = FMath::Clamp(FMath::RoundToInt(GY), 0, GridY - 1);
	return GetShownDensity(Y * GridX + X);
}

void ADensityHeatmap::ResetCumulative()
{
	for (double& Sum : DensityTimeSum)
	{
		Sum = 0.0;
	}
	SampledTime = 0.0;
}

void ADensityHeatmap::SetArea(const FVector& Center, const FVector& HalfSize) {
	SetActorLocation(Center);
	Area->SetBoxExtent(HalfSize);
	Decal->DecalSize = FVector(HalfSize.Z, HalfSize.Y, HalfSize.X);
	Decal->MarkRenderStateDirty();

	// The grid and its texture are sized to the area, so make them again
	if (HasActorBegunPlay()) {
		InitGrid();
		if (HeatmapMID) 
			HeatmapMID->SetTextureParameterValue(TextureParamName, HeatmapTexture);
		UploadTexture();
	}
}

void ADensityHeatmap::ResetDensity() {
	ResetCumulative();
	for (float& Density : LiveDensity) {
		Density = 0.f;
	}
	PeakDensity = 0.f;
	//UploadTexture is called so the heatmap texture is is updated immeidiately to reflect the reset densities
	//if not called the upload texture will take like a split second to update the heatmap texture on its own
	UploadTexture();
}