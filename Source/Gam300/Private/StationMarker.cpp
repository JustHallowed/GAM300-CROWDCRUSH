// Fill out your copyright notice in the Description page of Project Settings.


#include "StationMarker.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/TextRenderComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "OsmMapActor.h"
#include "ProceduralMeshComponent.h"
#include "StationBrowserSubsystem.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY_STATIC(LogStationMarker, Log, All);

namespace
{
	// M_ThroughputTint's parameters: colour, and opacity separately. Marker-prefixed because the unity build puts
	// this file together with ThroughputTrigger.cpp, which has its own TintColorParam/LabelGap.
	const FName MarkerColorParam(TEXT("Color"));
	const FName MarkerOpacityParam(TEXT("Opacity"));

	// Gap between the top of the highlight and the label, in cm
	constexpr double MarkerLabelGap = 1000.0;
}

AStationMarker::AStationMarker()
{
	PrimaryActorTick.bCanEverTick = true;

	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	Highlight = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Highlight"));
	Highlight->SetupAttachment(RootComponent);
	// Only the mouse-cursor trace (Visibility) hits it, so it can be hovered and clicked; nothing collides with it
	Highlight->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Highlight->SetCollisionResponseToAllChannels(ECR_Ignore);
	Highlight->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	Highlight->SetCanEverAffectNavigation(false);
	Highlight->SetCastShadow(false);

	Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Label"));
	Label->SetupAttachment(RootComponent);
	Label->SetHorizontalAlignment(EHTA_Center);
	Label->SetVerticalAlignment(EVRTA_TextBottom);
	Label->SetTextRenderColor(FColor::White);

	static ConstructorHelpers::FObjectFinder<UMaterialInterface> TintMaterialFinder(TEXT("/Game/CrowdCrush/M_ThroughputTint.M_ThroughputTint"));
	TintMaterial = TintMaterialFinder.Object;
}

void AStationMarker::BeginPlay()
{
	Super::BeginPlay();

	BuildHighlight();
	UpdateTint();

	const FString Hint = HasSimulation() ? TEXT("Click to open simulation") : TEXT("No simulation yet");
	Label->SetText(FText::FromString(FString::Printf(TEXT("%s\n%s"), *StationName, *Hint)));
	Label->SetWorldSize(LabelSizeCm);
}

// The station's OSM footprint, extruded to HighlightHeightCm. The marker is moved to the footprint's centre.
void AStationMarker::BuildHighlight()
{
	if (!Map)
	{
		for (TActorIterator<AOsmMapActor> It(GetWorld()); It; ++It)
		{
			Map = *It;
			break;
		}
	}

	TArray<FVector> Footprint;
	if (!Map || !Map->GetBuildingFootprint(OsmBuildingId, Footprint))
	{
		UE_LOG(LogStationMarker, Warning, TEXT("StationMarker %s: footprint of OSM building %lld not found"), *StationName, OsmBuildingId);
		return;
	}

	FVector Centre = FVector::ZeroVector;
	for (const FVector& Point : Footprint) Centre += Point;
	Centre /= Footprint.Num();
	SetActorLocation(Centre);

	// Footprint in actor space; it sits at street level, so the actor's Z is the ground
	for (FVector& Point : Footprint)
	{
		Point = GetActorTransform().InverseTransformPosition(Point);
	}

	FOsmMeshSection Section;
	Section.AddPrism(Footprint, 0.0, HighlightHeightCm);
	Highlight->CreateMeshSection(0, Section.Vertices, Section.Triangles, Section.Normals,
		TArray<FVector2D>(), TArray<FColor>(), TArray<FProcMeshTangent>(), true);

	if (TintMaterial)
	{
		TintMID = UMaterialInstanceDynamic::Create(TintMaterial, this);
		Highlight->SetMaterial(0, TintMID);
	}

	Label->SetRelativeLocation(FVector(0.0, 0.0, HighlightHeightCm + MarkerLabelGap));
}

void AStationMarker::UpdateTint()
{
	if (!TintMID) return;

	const FLinearColor& Tint = !HasSimulation() ? NoSimulationColor : (bHovered ? HoverColor : Color);
	TintMID->SetVectorParameterValue(MarkerColorParam, FLinearColor(Tint.R, Tint.G, Tint.B, 1.f));
	TintMID->SetScalarParameterValue(MarkerOpacityParam, FMath::Clamp(Tint.A, 0.f, 1.f));
}

// Keep the label facing the camera
void AStationMarker::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (PC && PC->PlayerCameraManager)
	{
		const FVector ToCamera = PC->PlayerCameraManager->GetCameraLocation() - Label->GetComponentLocation();
		Label->SetWorldRotation(ToCamera.Rotation());
	}
}

void AStationMarker::SetHovered(bool bInHovered)
{
	bHovered = bInHovered;
	UpdateTint();
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->CurrentMouseCursor = bHovered ? EMouseCursor::Hand : EMouseCursor::Default;
	}
}

void AStationMarker::NotifyActorOnClicked(FKey ButtonPressed)
{
	Super::NotifyActorOnClicked(ButtonPressed);
	if (ButtonPressed == EKeys::LeftMouseButton)
	{
		OpenSimulation();
	}
}

void AStationMarker::OpenSimulation()
{
	if (!HasSimulation()) return;

	// The subsystem exists in every Game/PIE world, the only worlds where a station can be clicked
	if (UStationBrowserSubsystem* Browser = GetWorld()->GetSubsystem<UStationBrowserSubsystem>())
	{
		Browser->OpenStation(TargetStation);
	}
}
