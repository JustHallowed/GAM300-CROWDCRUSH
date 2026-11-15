// Fill out your copyright notice in the Description page of Project Settings.


#include "ThroughputTrigger.h"
#include "ThroughputAgentProxy.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NavigationSystem.h"
#include "UObject/ConstructorHelpers.h"

TArray<AThroughputTrigger*> AThroughputTrigger::ActiveTriggers;

namespace
{
	// Gap between the top of the plane and the label, in cm
	constexpr double LabelGap = 40.0;

	// Text height grows with the plane's width so the label stays readable on big planes
	constexpr double LabelSizePerWidth = 0.1;
	constexpr double MinLabelSize = 40.0;
	constexpr double MaxLabelSize = 400.0;

	// Half the plane's thickness, in cm. Overlaps need some volume.
	constexpr float PlaneHalfThickness = 1.f;

	// Rates are averaged over at least this many seconds so the first few crossings don't read as a spike
	constexpr double MinRateWindow = 10.0;

	// The engine's Plane mesh is 100 x 100 cm
	constexpr double TintMeshSize = 100.0;

	const FName TintColorParam(TEXT("Color"));
	const FName TintOpacityParam(TEXT("Opacity"));

	// Floor arrow size in cm. The shaft starts on the arrow's side of the plane and the head ends past it.
	constexpr double FloorArrowShaftLength = 100.0;
	constexpr double FloorArrowShaftWidth = 20.0;
	constexpr double FloorArrowHeadLength = 40.0;
	constexpr double FloorArrowHeadWidth = 60.0;
	constexpr double FloorArrowThickness = 4.0;
	// Where the shaft starts, measured from the plane (negative = the arrow's side)
	constexpr double FloorArrowStart = -90.0;
	// Just above the floor so it doesn't flicker against it
	constexpr double FloorArrowHeight = 1.0;

	// The engine's basic shapes are 100 cm across
	constexpr double BasicShapeSize = 100.0;

	// HasGapUnderneath: a bottom edge more than this above the navmesh starts missing the top of agents' proxy spheres
	// (centred 40 cm above their feet), and how far above and below the bottom edge the navmesh is looked for
	constexpr double MaxGapUnderneath = 40.0;
	const FVector FloorSearchExtent(50.0, 50.0, 300.0);

	/** Purely visual component: no collision, navmesh, shadows or heatmap decal. */
	void MakeVisualOnly(UStaticMeshComponent& Component)
	{
		Component.SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component.SetGenerateOverlapEvents(false);
		Component.SetCanEverAffectNavigation(false);
		Component.SetCastShadow(false);
		Component.bReceivesDecals = false;
	}

	/** Sets a M_ThroughputTint instance's colour and opacity (Color.A) */
	void SetTintParameters(UMaterialInstanceDynamic& MID, const FLinearColor& Color)
	{
		MID.SetVectorParameterValue(TintColorParam, FLinearColor(Color.R, Color.G, Color.B, 1.f));
		MID.SetScalarParameterValue(TintOpacityParam, FMath::Clamp(Color.A, 0.f, 1.f));
	}
}

// Sets default values
AThroughputTrigger::AThroughputTrigger()
{
	// Everything happens on overlaps
	PrimaryActorTick.bCanEverTick = false;

	Plane = CreateDefaultSubobject<UBoxComponent>(TEXT("Plane"));
	Plane->SetBoxExtent(FVector(PlaneHalfThickness, 0.5f * PlaneSize.X, 0.5f * PlaneSize.Y));
	// Only overlaps the agents' proxy spheres, which are Pawns
	Plane->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Plane->SetCollisionObjectType(ECC_WorldDynamic);
	Plane->SetCollisionResponseToAllChannels(ECR_Ignore);
	Plane->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	Plane->SetGenerateOverlapEvents(true);
	Plane->SetCanEverAffectNavigation(false);
	Plane->ShapeColor = FColor(25, 255, 50);
	Plane->SetLineThickness(2.f);
	RootComponent = Plane;

	Direction = CreateDefaultSubobject<UArrowComponent>(TEXT("Direction"));
	Direction->SetupAttachment(Plane);
	Direction->SetArrowColor(FLinearColor(0.1f, 1.f, 0.2f));
	// Scaling the plane never stretches the arrow
	Direction->SetUsingAbsoluteScale(true);

	// Loaded in the constructor so the mesh and material are always included in packaged builds
	static ConstructorHelpers::FObjectFinder<UStaticMesh> PlaneMesh(TEXT("/Engine/BasicShapes/Plane.Plane"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> ConeMesh(TEXT("/Engine/BasicShapes/Cone.Cone"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> TintMaterialFinder(TEXT("/Game/CrowdCrush/M_ThroughputTint.M_ThroughputTint"));
	TintMaterial = TintMaterialFinder.Object;

	Tint = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Tint"));
	Tint->SetupAttachment(Plane);
	Tint->SetStaticMesh(PlaneMesh.Object);
	// The Plane mesh lies flat facing +Z; pitching it up stands it in the trigger's YZ plane
	Tint->SetRelativeRotation(FRotator(90.0, 0.0, 0.0));
	// Purely visual: no collision (so clicks and traces go through), no navmesh, no shadow, no heatmap decal on it
	MakeVisualOnly(*Tint);

	FloorArrow = CreateDefaultSubobject<USceneComponent>(TEXT("FloorArrow"));
	FloorArrow->SetupAttachment(Plane);
	// Scaling the plane moves the arrow to its bottom edge but never stretches it
	FloorArrow->SetUsingAbsoluteScale(true);

	// Flat box from FloorArrowStart towards the plane
	FloorArrowShaft = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("FloorArrowShaft"));
	FloorArrowShaft->SetupAttachment(FloorArrow);
	FloorArrowShaft->SetStaticMesh(CubeMesh.Object);
	FloorArrowShaft->SetRelativeLocation(FVector(FloorArrowStart + 0.5 * FloorArrowShaftLength, 0.0, 0.5 * FloorArrowThickness));
	FloorArrowShaft->SetRelativeScale3D(FVector(FloorArrowShaftLength, FloorArrowShaftWidth, FloorArrowThickness) / BasicShapeSize);
	MakeVisualOnly(*FloorArrowShaft);

	// The Cone mesh points up (+Z) with its pivot at the centre; pitching it down by 90 degrees points it along +X.
	// Its own Z is then the arrow's length, X its thickness and Y its width.
	FloorArrowHead = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("FloorArrowHead"));
	FloorArrowHead->SetupAttachment(FloorArrow);
	FloorArrowHead->SetStaticMesh(ConeMesh.Object);
	FloorArrowHead->SetRelativeRotation(FRotator(-90.0, 0.0, 0.0));
	FloorArrowHead->SetRelativeLocation(FVector(FloorArrowStart + FloorArrowShaftLength + 0.5 * FloorArrowHeadLength, 0.0, 0.5 * FloorArrowThickness));
	FloorArrowHead->SetRelativeScale3D(FVector(FloorArrowThickness, FloorArrowHeadWidth, FloorArrowHeadLength) / BasicShapeSize);
	MakeVisualOnly(*FloorArrowHead);

	Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Label"));
	Label->SetupAttachment(Plane);
	// Scaling the plane moves the label but never stretches the text
	Label->SetUsingAbsoluteScale(true);
	Label->SetHorizontalAlignment(EHTA_Center);
	Label->SetWorldSize(MinLabelSize);
	Label->SetTextRenderColor(FColor::White);
}

void AThroughputTrigger::GetTriggers(const UWorld* World, TArray<AThroughputTrigger*>& OutTriggers)
{
	for (AThroughputTrigger* Trigger : ActiveTriggers)
	{
		if (Trigger->GetWorld() == World)
		{
			OutTriggers.Add(Trigger);
		}
	}
}

FBox AThroughputTrigger::GetPlaneBounds() const
{
	return Plane->Bounds.GetBox();
}

bool AThroughputTrigger::HasGapUnderneath() const
{
	const UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (!NavSys)
	{
		return false;
	}

	const FBox Bounds = GetPlaneBounds();
	const FVector Bottom(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Min.Z);
	FNavLocation Floor;
	return NavSys->ProjectPointToNavigation(Bottom, Floor, FloorSearchExtent)
		&& Bottom.Z - Floor.Location.Z > MaxGapUnderneath;
}

void AThroughputTrigger::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	ApplyPlaneSize();
	ApplyShowPlaneInGame();
	ApplyTint();
	ApplyFloorArrow();
	Label->SetVisibility(bShowLabel);
	UpdateLabel();
}

void AThroughputTrigger::SetPlaneSize(FVector2D NewSize)
{
	PlaneSize = NewSize;
	ApplyPlaneSize();
}

void AThroughputTrigger::SetShowPlaneInGame(bool bShow)
{
	bShowPlaneInGame = bShow;
	ApplyShowPlaneInGame();
}

void AThroughputTrigger::SetShowTint(bool bShow)
{
	bShowTint = bShow;
	ApplyTint();
}

void AThroughputTrigger::SetTintColor(FLinearColor NewColor)
{
	TintColor = NewColor;
	ApplyTint();
}

void AThroughputTrigger::ApplyTint()
{
	Tint->SetVisibility(bShowTint && TintMaterial);
	if (!TintMaterial)
	{
		return;
	}

	if (!TintMID)
	{
		TintMID = Tint->CreateDynamicMaterialInstance(0, TintMaterial);
	}
	SetTintParameters(*TintMID, TintColor);
}

void AThroughputTrigger::SetShowFloorArrow(bool bShow)
{
	bShowFloorArrow = bShow;
	ApplyFloorArrow();
}

void AThroughputTrigger::SetClickable(bool bClickable)
{
	// Still only overlaps Pawns (the agents' proxy spheres) otherwise, and never affects the navmesh
	Plane->SetCollisionResponseToChannel(ECC_Visibility, bClickable ? ECR_Block : ECR_Ignore);
}

void AThroughputTrigger::ApplyFloorArrow()
{
	// Hides the shaft and head with it
	FloorArrow->SetVisibility(bShowFloorArrow && TintMaterial, true);
	if (!TintMaterial)
	{
		return;
	}

	// Both parts share one material instance
	if (!FloorArrowMID)
	{
		FloorArrowMID = FloorArrowShaft->CreateDynamicMaterialInstance(0, TintMaterial);
		FloorArrowHead->SetMaterial(0, FloorArrowMID);
	}
	SetTintParameters(*FloorArrowMID, FloorArrowColor);
}

void AThroughputTrigger::ApplyPlaneSize()
{
	PlaneSize = PlaneSize.ComponentMax(FVector2D(10.0, 10.0));
	Plane->SetBoxExtent(FVector(PlaneHalfThickness, 0.5 * PlaneSize.X, 0.5 * PlaneSize.Y));

	// Pitched up, the Plane mesh's X runs along the trigger's Z (height) and its Y along the trigger's Y (width)
	Tint->SetRelativeScale3D(FVector(PlaneSize.Y / TintMeshSize, PlaneSize.X / TintMeshSize, 1.0));

	// The arrow's and label's locations are still in the scaled space of the plane, so world distances are divided by the scale
	const FVector Scale = GetSafePlaneScale();
	AppliedScale = Scale;

	// The arrow sits on the side agents come from and ends at the plane
	Direction->SetRelativeLocation(FVector(-Direction->ArrowLength * Direction->ArrowSize / Scale.X, 0.0, 0.0));

	// The floor arrow lies at the bottom edge of the plane
	FloorArrow->SetRelativeLocation(FVector(0.0, 0.0, -0.5 * PlaneSize.Y + FloorArrowHeight / Scale.Z));

	// The label faces the arrow's side
	Label->SetRelativeLocation(FVector(0.0, 0.0, 0.5 * PlaneSize.Y + LabelGap / Scale.Z));
	Label->SetRelativeRotation(FRotator(0.0, 180.0, 0.0));
	Label->SetWorldSize(FMath::Clamp(LabelSizePerWidth * PlaneSize.X * Scale.Y, MinLabelSize, MaxLabelSize));
}

FVector AThroughputTrigger::GetSafePlaneScale() const
{
	return Plane->GetComponentScale().GetAbs().ComponentMax(FVector(UE_KINDA_SMALL_NUMBER));
}

void AThroughputTrigger::OnPlaneTransformUpdated(USceneComponent* Component, EUpdateTransformFlags Flags, ETeleportType Teleport)
{
	// Only agents walking through count. The plane's overlaps are updated after this, so a sphere it is dragged
	// across can no longer end on the far side as a crossing; agents keep counting once the plane stops.
	// Updates that don't move it (e.g. the gizmo re-applying the same transform) must not drop crossings.
	const FVector Location = Plane->GetComponentLocation();
	const FQuat Rotation = Plane->GetComponentQuat();
	if (!Location.Equals(LastPlaneLocation) || !Rotation.Equals(LastPlaneRotation))
	{
		EnteredFromBehind.Reset();
		LastPlaneLocation = Location;
		LastPlaneRotation = Rotation;
	}

	if (!GetSafePlaneScale().Equals(AppliedScale))
	{
		ApplyPlaneSize();
	}
}

void AThroughputTrigger::ApplyShowPlaneInGame()
{
	Plane->SetHiddenInGame(!bShowPlaneInGame);
	Direction->SetHiddenInGame(!bShowPlaneInGame);
}

// Called when the game starts or when spawned
void AThroughputTrigger::BeginPlay()
{
	Super::BeginPlay();

	// Placed actors don't run OnConstruction in a packaged game, so the layout is applied here too
	ApplyPlaneSize();
	ApplyTint();
	ApplyFloorArrow();
	ResetCounts();
	EnteredFromBehind.Reset();
	PendingCrossings.Reset();
	Plane->OnComponentBeginOverlap.AddDynamic(this, &AThroughputTrigger::OnPlaneBeginOverlap);
	Plane->OnComponentEndOverlap.AddDynamic(this, &AThroughputTrigger::OnPlaneEndOverlap);
	LastPlaneLocation = Plane->GetComponentLocation();
	LastPlaneRotation = Plane->GetComponentQuat();
	Plane->TransformUpdated.AddUObject(this, &AThroughputTrigger::OnPlaneTransformUpdated);
	ActiveTriggers.AddUnique(this);
}

void AThroughputTrigger::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ActiveTriggers.Remove(this);

	Super::EndPlay(EndPlayReason);
}

int8 AThroughputTrigger::GetSide(const UPrimitiveComponent& Proxy) const
{
	const FVector Local = Plane->GetComponentTransform().InverseTransformPositionNoScale(Proxy.GetComponentLocation());
	return Local.X < 0.0 ? -1 : 1;
}

void AThroughputTrigger::OnPlaneBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
	// Only spheres coming from the arrow's side can cross in the counted direction
	const UThroughputAgentProxyComponent* Proxy = Cast<UThroughputAgentProxyComponent>(OtherComp);
	if (Proxy && Proxy->Entity.IsSet() && GetSide(*Proxy) < 0)
	{
		EnteredFromBehind.Add(TObjectKey<UPrimitiveComponent>(Proxy));
	}
}

void AThroughputTrigger::OnPlaneEndOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex)
{
	const UThroughputAgentProxyComponent* Proxy = Cast<UThroughputAgentProxyComponent>(OtherComp);
	if (!Proxy || EnteredFromBehind.Remove(TObjectKey<UPrimitiveComponent>(Proxy)) == 0)
	{
		return;
	}

	// A sphere taken back by the pool has no agent any more and never counts
	if (Proxy->Entity.IsSet() && GetSide(*Proxy) > 0)
	{
		PendingCrossings.Add(Proxy->Entity);
	}
}

void AThroughputTrigger::FlushCrossings()
{
	// Handlers may add or destroy triggers, so the events are fired from a copy
	TArray<FMassEntityHandle> Crossings = MoveTemp(PendingCrossings);
	PendingCrossings.Reset();

	const double Now = GetWorld()->GetTimeSeconds();
	const double Cutoff = Now - RateWindow;
	RecentCrossings.RemoveAll([Cutoff](double Time) { return Time < Cutoff; });

	for (const FMassEntityHandle& Entity : Crossings)
	{
		RecentCrossings.Add(Now);
		++Count;

		HandleCrossing(Entity);
		OnAgentCrossed.Broadcast(this);
	}

	UpdateLabel();
}

float AThroughputTrigger::GetFlowRate() const
{
	const UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return 0.f;
	}

	const double Now = World->GetTimeSeconds();
	const double Window = FMath::Clamp(Now - StatsStartTime, FMath::Min(MinRateWindow, double(RateWindow)), double(RateWindow));

	int32 NumInWindow = 0;
	for (const double Time : RecentCrossings)
	{
		NumInWindow += Time >= Now - Window;
	}
	return float(NumInWindow * 60.0 / Window);
}

void AThroughputTrigger::ResetCounts()
{
	RecentCrossings.Reset();
	Count = 0;
	StatsStartTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	UpdateLabel();
}

void AThroughputTrigger::RestoreCounts(int32 NewCount, TConstArrayView<double> CrossingTimes, double StatsStart)
{
	Count = FMath::Max(NewCount, 0);
	RecentCrossings = TArray<double>(CrossingTimes);
	StatsStartTime = StatsStart;
	EnteredFromBehind.Reset();
	PendingCrossings.Reset();
	UpdateLabel();
}

FString AThroughputTrigger::GetLabelText() const
{
	return FString::FromInt(Count);
}

void AThroughputTrigger::UpdateLabel()
{
	if (bShowLabel)
	{
		Label->SetText(FText::FromString(GetLabelText()));
	}
}
