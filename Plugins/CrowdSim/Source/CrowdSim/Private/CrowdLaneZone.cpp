#include "CrowdLaneZone.h"
#include "CrowdLaneSettings.h"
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
	// The way its lanes go now, at its floor: from its back along its forward, or (an alternating zone going the other way
	// for now) from its front back along it
	const FVector Unscaled{ Box->GetUnscaledBoxExtent() };
	const bool bBackwards{ CrowdZoneFlow::CanTurn(Flow) && ShownDirection < 0 };
	Arrow->SetRelativeLocation(FVector(bBackwards ? Unscaled.X : -Unscaled.X, 0., -Unscaled.Z));
	Arrow->SetRelativeRotation(FRotator(0., bBackwards ? 180. : 0., 0.));
	Arrow->SetVisibility(CrowdZoneFlow::IsDirectional(Flow));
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
	Settings.LaneCount = LaneCount;
	Settings.bFlowMandatory = bFlowMandatory;
	Settings.BeltCmPerSecond = BeltSpeed * 100.f;
	Settings.MaxHoldSeconds = MaxHoldSeconds;
	Settings.MaxAgentsInside = MaxAgentsInside;
	Settings.PassDepth = GetPassDepth();
	Settings.bAccessible = IsAccessible();
	return Settings;
}

float ACrowdLaneZone::GetPassDepth() const {
	return UCrowdLaneSettings::Get().Gates.DefaultPassDepth;
}

void ACrowdLaneZone::SetSettings(ECrowdLaneFlow InFlow, bool bInFlowMandatory, float InBeltMetresPerSecond, float InMaxHoldSeconds) {
	if (!IsFlowFixed()) Flow = InFlow;
	bFlowMandatory = bInFlowMandatory;
	BeltSpeed = FMath::Clamp(InBeltMetresPerSecond, 0.f, MaxBeltSpeedLimit);
	MaxHoldSeconds = FMath::Clamp(InMaxHoldSeconds, MinHoldLimit, MaxHoldLimit);
	UpdateArrow();
	// Tick sees the settings differ from the built ones and rebuilds once it has settled
	StillTime = 0.f;
}

void ACrowdLaneZone::SetLaneCount(int32 InLaneCount) {
	LaneCount = FMath::Clamp(InLaneCount, 0, MaxLaneCountLimit);
	StillTime = 0.f;
}

void ACrowdLaneZone::SetMaxAgentsInside(int32 InMaxAgentsInside) {
	MaxAgentsInside = FMath::Clamp(InMaxAgentsInside, 0, MaxAgentsInsideLimit);
	StillTime = 0.f;
}

int32 ACrowdLaneZone::GetEffectiveLaneCount() const {
	TArray<FVector> Line;
	float Width;
	GetCorridor(Line, Width);
	int32 Forward, Backward;
	UCrowdZoneSubsystem::LaneCounts(Width, Forward, Backward, Flow, LaneCount);
	return Forward + Backward;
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
	// An alternating zone's arrow turns with its lanes
	if (const UCrowdZoneSubsystem* Zones{ GetWorld()->GetSubsystem<UCrowdZoneSubsystem>() }) {
		const int32 Direction{ Zones->GetFlowDirection(ZoneId) };
		if (Direction != ShownDirection) {
			ShownDirection = Direction;
			UpdateArrow();
		}
	}

	const FTransform Now{ GetActorTransform() };
	// Still being dragged: wait until it settles
	if (!Now.Equals(LastTransform, 0.1)) {
		LastTransform = Now;
		StillTime = 0.f;
		return;
	}
	StillTime += DeltaSeconds;
	if (StillTime < SettleTime || (Now.Equals(BuiltTransform, 0.1) && GetSettings() == BuiltSettings && !bCorridorChanged)) return;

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
	bCorridorChanged = false;
	// No zone yet (none at BeginPlay if its line was too short then, e.g. scaled to nothing): made now
	if (ZoneId == INDEX_NONE) ZoneId = Zones->AddCorridor(Line, Width, BuiltSettings);
	else Zones->UpdateCorridor(ZoneId, Line, Width, BuiltSettings);
}

void ACrowdLaneZone::MarkCorridorChanged() {
	bCorridorChanged = true;
	StillTime = 0.f;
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
