// Fill out your copyright notice in the Description page of Project Settings.


#include "ThroughputTrigger.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"

TArray<AThroughputTrigger*> AThroughputTrigger::ActiveTriggers;

namespace
{
	constexpr float LabelInterval = 0.25f;

	// Gap between the top of the plane and the label, in cm
	constexpr double LabelGap = 40.0;

	// Text height grows with the plane's width so the label stays readable on big planes
	constexpr double LabelSizePerWidth = 0.1;
	constexpr double MinLabelSize = 40.0;
	constexpr double MaxLabelSize = 400.0;

	// Mass agents are located at their feet, which can be slightly below a plane standing on the floor
	constexpr double FloorTolerance = 20.0;

	// Rates are averaged over at least this many seconds so the first few crossings don't read as a spike
	constexpr double MinRateWindow = 10.0;
}

// Sets default values
AThroughputTrigger::AThroughputTrigger()
{
 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = true;

	Plane = CreateDefaultSubobject<UBoxComponent>(TEXT("Plane"));
	Plane->SetBoxExtent(FVector(0.f, 0.5f * PlaneSize.X, 0.5f * PlaneSize.Y));
	Plane->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	Plane->SetGenerateOverlapEvents(false);
	Plane->SetCanEverAffectNavigation(false);
	Plane->ShapeColor = FColor(25, 255, 50);
	RootComponent = Plane;

	Direction = CreateDefaultSubobject<UArrowComponent>(TEXT("Direction"));
	Direction->SetupAttachment(Plane);
	Direction->SetArrowColor(FLinearColor(0.1f, 1.f, 0.2f));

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

void AThroughputTrigger::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	Plane->SetBoxExtent(FVector(0.0, 0.5 * PlaneSize.X, 0.5 * PlaneSize.Y));

	// The label's location is still in the scaled space of the plane, so the gap is divided by the scale
	const FVector Scale = Plane->GetComponentScale().GetAbs();
	Label->SetRelativeLocation(FVector(0.0, 0.0, 0.5 * PlaneSize.Y + LabelGap / FMath::Max(Scale.Z, UE_KINDA_SMALL_NUMBER)));
	Label->SetWorldSize(FMath::Clamp(LabelSizePerWidth * PlaneSize.X * Scale.Y, MinLabelSize, MaxLabelSize));
	Label->SetVisibility(bShowLabel);
	UpdateLabel();
}

// Called when the game starts or when spawned
void AThroughputTrigger::BeginPlay()
{
	Super::BeginPlay();

	ResetCounts();
	TrackedAgents.Reset();
	UpdateCount = 0;
	ActiveTriggers.AddUnique(this);
}

void AThroughputTrigger::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ActiveTriggers.Remove(this);

	Super::EndPlay(EndPlayReason);
}

// Called every frame
void AThroughputTrigger::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	const double Cutoff = GetWorld()->GetTimeSeconds() - RateWindow;
	RecentCrossings.RemoveAll([Cutoff](const TPair<double, bool>& Crossing) { return Crossing.Key < Cutoff; });

	TimeSinceLabel += DeltaTime;
	if (TimeSinceLabel >= LabelInterval)
	{
		UpdateLabel();
		TimeSinceLabel = 0.f;
	}
}

void AThroughputTrigger::BeginAgentUpdate()
{
	const FTransform& PlaneTransform = Plane->GetComponentTransform();
	const FVector Scale = PlaneTransform.GetScale3D().GetAbs();
	UpdateFrame = FTransform(PlaneTransform.GetRotation(), PlaneTransform.GetLocation());
	UpdateHalfWidth = 0.5 * PlaneSize.X * Scale.Y;
	UpdateHalfHeight = 0.5 * PlaneSize.Y * Scale.Z;

	// Agents that could reach the plane within one step
	const double Margin = MaxStepDistance;
	const FBox LocalBounds(FVector(-Margin, -UpdateHalfWidth - Margin, -UpdateHalfHeight - Margin),
		FVector(Margin, UpdateHalfWidth + Margin, UpdateHalfHeight + Margin));
	UpdateBounds = LocalBounds.TransformBy(UpdateFrame);

	++UpdateCount;
}

void AThroughputTrigger::UpdateAgent(FMassEntityHandle Entity, const FVector& Location)
{
	if (!UpdateBounds.IsInsideOrOn(Location))
	{
		return;
	}

	const FVector Local = UpdateFrame.InverseTransformPosition(Location);
	const double Margin = MaxStepDistance;
	if (FMath::Abs(Local.X) > Margin || FMath::Abs(Local.Y) > UpdateHalfWidth + Margin
		|| FMath::Abs(Local.Z) > UpdateHalfHeight + Margin)
	{
		return;
	}

	FTrackedAgent* Tracked = TrackedAgents.Find(Entity);

	// Inside the tolerance the agent keeps the side it had
	if (FMath::Abs(Local.X) <= SideTolerance)
	{
		if (Tracked)
		{
			Tracked->LastLocal = Local;
			Tracked->SeenUpdate = UpdateCount;
		}
		return;
	}

	const int8 Side = Local.X < 0.0 ? -1 : 1;
	if (!Tracked)
	{
		TrackedAgents.Add(Entity, FTrackedAgent{ Side, Local, UpdateCount });
		return;
	}

	if (Tracked->Side != Side && FVector::DistSquared(Tracked->LastLocal, Local) <= FMath::Square(Margin))
	{
		// Where the agent went through the plane: on this step if it changed sign, otherwise earlier while it was
		// inside the tolerance, within SideTolerance of where it was last update
		FVector Hit = Tracked->LastLocal;
		if ((Tracked->LastLocal.X < 0.0) != (Local.X < 0.0))
		{
			const double Alpha = Tracked->LastLocal.X / (Tracked->LastLocal.X - Local.X);
			Hit = FMath::Lerp(Tracked->LastLocal, Local, Alpha);
		}
		if (FMath::Abs(Hit.Y) <= UpdateHalfWidth && Hit.Z >= -UpdateHalfHeight - FloorTolerance && Hit.Z <= UpdateHalfHeight)
		{
			PendingCrossings.Emplace(Entity, Side > 0);
		}
	}

	Tracked->Side = Side;
	Tracked->LastLocal = Local;
	Tracked->SeenUpdate = UpdateCount;
}

void AThroughputTrigger::EndAgentUpdate()
{
	// Forget agents that were destroyed or walked away
	for (auto It = TrackedAgents.CreateIterator(); It; ++It)
	{
		if (It->Value.SeenUpdate != UpdateCount)
		{
			It.RemoveCurrent();
		}
	}

	// Handlers may add or destroy triggers, so the events are fired from a copy
	TArray<TPair<FMassEntityHandle, bool>> Crossings = MoveTemp(PendingCrossings);
	PendingCrossings.Reset();

	const double Now = GetWorld()->GetTimeSeconds();
	for (const TPair<FMassEntityHandle, bool>& Crossing : Crossings)
	{
		const bool bIn = Crossing.Value;
		RecentCrossings.Emplace(Now, bIn);
		if (bIn)
		{
			++InCount;
		}
		else
		{
			++OutCount;
		}

		HandleCrossing(Crossing.Key, bIn);
		OnAgentCrossed.Broadcast(this, bIn);
	}
}

float AThroughputTrigger::ComputeRate(bool bCountIn, bool bCountOut) const
{
	const UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return 0.f;
	}

	const double Now = World->GetTimeSeconds();
	const double Window = FMath::Clamp(Now - StatsStartTime, FMath::Min(MinRateWindow, double(RateWindow)), double(RateWindow));

	int32 Count = 0;
	for (const TPair<double, bool>& Crossing : RecentCrossings)
	{
		Count += Crossing.Key >= Now - Window && (Crossing.Value ? bCountIn : bCountOut);
	}
	return float(Count * 60.0 / Window);
}

void AThroughputTrigger::ResetCounts()
{
	RecentCrossings.Reset();
	InCount = 0;
	OutCount = 0;
	StatsStartTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
}

FString AThroughputTrigger::GetLabelText() const
{
	return FString::Printf(TEXT("in %d   out %d   %.0f /min"), InCount, OutCount, GetFlowRate());
}

void AThroughputTrigger::UpdateLabel()
{
	if (bShowLabel)
	{
		Label->SetText(FText::FromString(GetLabelText()));
	}
}
