// Fill out your copyright notice in the Description page of Project Settings.


#include "ThroughputTrigger.h"
#include "ThroughputAgentProxy.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/World.h"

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

void AThroughputTrigger::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	ApplyPlaneSize();
	ApplyShowPlaneInGame();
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

void AThroughputTrigger::ApplyPlaneSize()
{
	PlaneSize = PlaneSize.ComponentMax(FVector2D(10.0, 10.0));
	Plane->SetBoxExtent(FVector(PlaneHalfThickness, 0.5 * PlaneSize.X, 0.5 * PlaneSize.Y));

	// The arrow's and label's locations are still in the scaled space of the plane, so world distances are divided by the scale
	const FVector Scale = Plane->GetComponentScale().GetAbs().ComponentMax(FVector(UE_KINDA_SMALL_NUMBER));

	// The arrow sits on the side agents come from and ends at the plane
	Direction->SetRelativeLocation(FVector(-Direction->ArrowLength * Direction->ArrowSize / Scale.X, 0.0, 0.0));

	// The label faces the arrow's side
	Label->SetRelativeLocation(FVector(0.0, 0.0, 0.5 * PlaneSize.Y + LabelGap / Scale.Z));
	Label->SetRelativeRotation(FRotator(0.0, 180.0, 0.0));
	Label->SetWorldSize(FMath::Clamp(LabelSizePerWidth * PlaneSize.X * Scale.Y, MinLabelSize, MaxLabelSize));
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
	ResetCounts();
	EnteredFromBehind.Reset();
	PendingCrossings.Reset();
	Plane->OnComponentBeginOverlap.AddDynamic(this, &AThroughputTrigger::OnPlaneBeginOverlap);
	Plane->OnComponentEndOverlap.AddDynamic(this, &AThroughputTrigger::OnPlaneEndOverlap);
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
