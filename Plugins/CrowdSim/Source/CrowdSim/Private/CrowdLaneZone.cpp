#include "CrowdLaneZone.h"
#include "CrowdZoneSubsystem.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"

ACrowdLaneZone::ACrowdLaneZone() {
	PrimaryActorTick.bCanEverTick = true;
	// Keeps watching for moves while the simulation is paused (the layout editor still works then)
	PrimaryActorTick.bTickEvenWhenPaused = true;

	Box = CreateDefaultSubobject<UBoxComponent>(TEXT("Box"));
	Box->SetBoxExtent(FVector(50.f));
	// A 10 m by 3 m corridor to start with; the box is 1 m before scaling
	Box->SetRelativeScale3D(FVector(10.f, 3.f, 0.2f));
	// Marks out the zone only: no collision, no navmesh
	Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Box->SetCanEverAffectNavigation(false);
	Box->ShapeColor = FColor(40, 170, 255);
	Box->SetLineThickness(3.f);
	Box->SetHiddenInGame(false);
	RootComponent = Box;

	Arrow = CreateDefaultSubobject<UArrowComponent>(TEXT("Arrow"));
	Arrow->SetupAttachment(Box);
	Arrow->SetArrowColor(FLinearColor(0.15f, 0.65f, 1.f));
	Arrow->SetHiddenInGame(false);
	Arrow->SetCanEverAffectNavigation(false);
	// The box's scale would stretch it: kept a fixed size
	Arrow->SetUsingAbsoluteScale(true);
	Arrow->ArrowSize = 2.f;
}

void ACrowdLaneZone::OnConstruction(const FTransform& Transform) {
	Super::OnConstruction(Transform);
	UpdateArrow();
}

void ACrowdLaneZone::UpdateArrow() {
	// From the back of the box along its arrow, at its floor
	const FVector Unscaled{ Box->GetUnscaledBoxExtent() };
	Arrow->SetRelativeLocation(FVector(-Unscaled.X, 0., -Unscaled.Z));
	Arrow->SetVisibility(Flow != ECrowdLaneFlow::TwoWay);
}

void ACrowdLaneZone::GetCorridor(TArray<FVector>& OutCentreLine, float& OutWidth) const {
	const FVector Extent{ Box->GetScaledBoxExtent() };
	// Tilted with the box (an escalator's ramp): along its forward axis, at the bottom face
	const FVector Forward{ GetActorForwardVector() };
	const FVector Middle{ GetActorLocation() - GetActorUpVector() * Extent.Z };
	OutCentreLine = { Middle - Forward * Extent.X, Middle + Forward * Extent.X };
	OutWidth = float(2. * Extent.Y);
}

FCrowdZoneSettings ACrowdLaneZone::GetSettings() const {
	FCrowdZoneSettings Settings;
	Settings.Flow = Flow;
	Settings.BeltCmPerSecond = BeltSpeed * 100.f;
	Settings.MaxHoldSeconds = MaxHoldSeconds;
	return Settings;
}

void ACrowdLaneZone::SetSettings(ECrowdLaneFlow InFlow, float InBeltMetresPerSecond, float InMaxHoldSeconds) {
	Flow = InFlow;
	BeltSpeed = FMath::Clamp(InBeltMetresPerSecond, 0.f, MaxBeltSpeedLimit);
	MaxHoldSeconds = FMath::Clamp(InMaxHoldSeconds, MinHoldLimit, MaxHoldLimit);
	UpdateArrow();
	// Tick sees the settings differ from the built ones and rebuilds once it has settled
	StillTime = 0.f;
}

void ACrowdLaneZone::BeginPlay() {
	Super::BeginPlay();
	UpdateArrow();
	SubmitCorridor();
	BuiltTransform = LastTransform = GetActorTransform();
}

void ACrowdLaneZone::EndPlay(const EEndPlayReason::Type EndPlayReason) {
	if (UCrowdZoneSubsystem* Zones{ GetWorld()->GetSubsystem<UCrowdZoneSubsystem>() }) Zones->RemoveZone(ZoneId);
	ZoneId = INDEX_NONE;
	Super::EndPlay(EndPlayReason);
}

void ACrowdLaneZone::Tick(float DeltaSeconds) {
	Super::Tick(DeltaSeconds);
	const FTransform Now{ GetActorTransform() };
	// Still being dragged: wait until it settles
	if (!Now.Equals(LastTransform, 0.1)) {
		LastTransform = Now;
		StillTime = 0.f;
		return;
	}
	StillTime += DeltaSeconds;
	if (StillTime < SettleTime || (Now.Equals(BuiltTransform, 0.1) && GetSettings() == BuiltSettings)) return;

	BuiltTransform = Now;
	SubmitCorridor();
}

void ACrowdLaneZone::SubmitCorridor() {
	UCrowdZoneSubsystem* Zones{ GetWorld()->GetSubsystem<UCrowdZoneSubsystem>() };
	if (!Zones) return;
	TArray<FVector> Line;
	float Width;
	GetCorridor(Line, Width);
	BuiltSettings = GetSettings();
	// No zone yet (none at BeginPlay if its line was too short then, e.g. scaled to nothing): made now
	if (ZoneId == INDEX_NONE) ZoneId = Zones->AddCorridor(Line, Width, BuiltSettings);
	else Zones->UpdateCorridor(ZoneId, Line, Width, BuiltSettings);
}

void ACrowdLaneZone::SetClickable(bool bClickable) {
	Box->SetCollisionEnabled(bClickable ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
	Box->SetCollisionResponseToAllChannels(ECR_Ignore);
	if (bClickable) Box->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
}

double ACrowdLaneZone::GetHalfHeight() const {
	// The box is the root, so its relative scale is the actor's
	return Box->GetUnscaledBoxExtent().Z * Box->GetRelativeScale3D().Z;
}
