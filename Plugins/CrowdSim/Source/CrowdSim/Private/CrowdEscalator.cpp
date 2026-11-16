#include "CrowdEscalator.h"
#include "CrowdLaneSettings.h"
#include "CrowdZoneSubsystem.h"
#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "UObject/ConstructorHelpers.h"

namespace {
	// An escalator part: kept where UpdateParts puts it in the world, solid for agents and the navmesh, movable with the
	// gizmo
	UStaticMeshComponent* MakeEscalatorPart(AActor& Owner, USceneComponent* Parent, const TCHAR* Name) {
		UStaticMeshComponent* Part{ Owner.CreateDefaultSubobject<UStaticMeshComponent>(Name) };
		Part->SetupAttachment(Parent);
		Part->SetUsingAbsoluteLocation(true);
		Part->SetUsingAbsoluteRotation(true);
		Part->SetUsingAbsoluteScale(true);
		Part->SetMobility(EComponentMobility::Movable);
		return Part;
	}

	// Mesh stretched to Size (cm) whatever its own size, its bounds' middle at Centre, turned by Rotation
	void FitEscalatorPart(UStaticMeshComponent& Part, UStaticMesh* Mesh, const FVector& Centre, const FQuat& Rotation, const FVector& Size) {
		if (Part.GetStaticMesh() != Mesh) Part.SetStaticMesh(Mesh);
		if (!Mesh) return;
		const FBoxSphereBounds Bounds{ Mesh->GetBounds() };
		const FVector Scale{ Size / (Bounds.BoxExtent * 2.).ComponentMax(FVector(1.)) };
		Part.SetWorldTransform(FTransform(Rotation, Centre - Rotation.RotateVector(Bounds.Origin * Scale), Scale));
	}
}

ACrowdEscalator::ACrowdEscalator() {
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	StepMesh = Cube.Object;
	SideMesh = Cube.Object;
	LandingMesh = Cube.Object;

	// The root is its foot and carries its size: run, width, rise in metres. The zone's box (1 m before scaling) sits in
	// front of and above it, so scaling about the pivot grows it from its foot
	Foot = CreateDefaultSubobject<USceneComponent>(TEXT("Foot"));
	Foot->SetMobility(EComponentMobility::Movable);
	RootComponent = Foot;
	Foot->SetRelativeScale3D(FVector(8.5f, 2.f, 4.5f));
	Box->SetupAttachment(Foot);
	Box->SetRelativeScale3D(FVector(1.f));
	Box->SetRelativeLocation(Box->GetUnscaledBoxExtent() * FVector(1., 0., 1.));
	Flow = ECrowdLaneFlow::OneWay;
	LaneCount = 2;
	BeltSpeed = 0.5f;

	Slab = MakeEscalatorPart(*this, Foot, TEXT("Slab"));
	// Nothing walkable under the ramp (the slab dips below the floor at its foot: hollow to Recast otherwise). Only the slab:
	// Recast fills down to the bottom of the navmesh, so it also clears the floors below an escalator on an upper floor
	Slab->bFillCollisionUnderneathForNavmesh = true;
	BottomLanding = MakeEscalatorPart(*this, Foot, TEXT("BottomLanding"));
	TopLanding = MakeEscalatorPart(*this, Foot, TEXT("TopLanding"));
	// The walls are seen, not in the navmesh (which would end the agent radius short of them, narrowing the walkway); the
	// nav edges are in it, not seen: a cube each whatever SideMesh is (a balustrade model could leave gaps in the navmesh)
	LeftSide = MakeEscalatorPart(*this, Foot, TEXT("LeftSide"));
	RightSide = MakeEscalatorPart(*this, Foot, TEXT("RightSide"));
	LeftNavEdge = MakeEscalatorPart(*this, Foot, TEXT("LeftNavEdge"));
	RightNavEdge = MakeEscalatorPart(*this, Foot, TEXT("RightNavEdge"));
	for (UStaticMeshComponent* Wall : { LeftSide.Get(), RightSide.Get() }) Wall->SetCanEverAffectNavigation(false);
	for (UStaticMeshComponent* Edge : { LeftNavEdge.Get(), RightNavEdge.Get() }) {
		Edge->SetStaticMesh(Cube.Object);
		Edge->SetVisibility(false);
		Edge->SetHiddenInGame(true);
		// Blocking only what makes it count for the navmesh (Pawn: UPrimitiveComponent::IsNavigationRelevant) and static
		// traces: not clicks (selecting it beside its walls), view traces, or physics
		Edge->SetCollisionResponseToAllChannels(ECR_Ignore);
		Edge->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Edge->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
	}
	// On the ramp: placed in the world like the parts
	Arrow->SetUsingAbsoluteLocation(true);
	Arrow->SetUsingAbsoluteRotation(true);
}

void ACrowdEscalator::OnConstruction(const FTransform& Transform) {
	// Always one-way (an edit in the Details panel can't make it otherwise)
	Flow = ECrowdLaneFlow::OneWay;
	Super::OnConstruction(Transform);
	KeepMinWidth();
	UpdateParts();
}

void ACrowdEscalator::BeginPlay() {
	KeepMinWidth();
	UpdateParts();
	Super::BeginPlay();
}

void ACrowdEscalator::Destroyed() {
	Super::Destroyed();
	RefitNeighbours();
}

void ACrowdEscalator::Tick(float DeltaSeconds) {
	// Narrowed past what its lanes need (the gizmo, the size fields, more lanes): back to that
	KeepMinWidth();
	// Moved, turned or scaled: the ramp follows at once; its lanes once it has settled (the zone's tick)
	if (!GetActorTransform().Equals(PartsTransform, 0.01)) UpdateParts();
	Super::Tick(DeltaSeconds);
}

float ACrowdEscalator::GetMinWidth() const {
	return UCrowdZoneSubsystem::MinWidthFor(LaneCount);
}

void ACrowdEscalator::KeepMinWidth() {
	const FVector Scale{ GetActorScale3D() };
	// The box is 1 m before scaling: its scale Y in metres is its width
	const double MinScale{ GetMinWidth() / (2. * Box->GetUnscaledBoxExtent().Y) };
	if (FMath::Abs(Scale.Y) >= MinScale - UE_KINDA_SMALL_NUMBER) return;
	SetActorScale3D(FVector(Scale.X, Scale.Y < 0. ? -MinScale : MinScale, Scale.Z));
}

FVector ACrowdEscalator::GetSize() const {
	return (Box->GetScaledBoxExtent() * 2.).GetAbs();
}

void ACrowdEscalator::GetRampEnds(FVector& OutBottom, FVector& OutTop) const {
	const FVector Size{ GetSize() };
	OutBottom = GetActorLocation();
	OutTop = OutBottom + GetActorForwardVector() * Size.X + GetActorUpVector() * Size.Z;
}

void ACrowdEscalator::GetCorridor(TArray<FVector>& OutCentreLine, float& OutWidth) const {
	FVector Bottom, Top;
	GetRampEnds(Bottom, Top);
	OutCentreLine = bRunsDown ? TArray<FVector>{ Top, Bottom } : TArray<FVector>{ Bottom, Top };
	OutWidth = float(GetSize().Y);
}

void ACrowdEscalator::SetRunsDown(bool bInRunsDown) {
	if (bRunsDown == bInRunsDown) return;
	bRunsDown = bInRunsDown;
	UpdateArrow();
	MarkCorridorChanged();
}

void ACrowdEscalator::UpdateParts(bool bNeighboursToo) {
	PartsTransform = GetActorTransform();
	FVector Bottom, Top;
	GetRampEnds(Bottom, Top);
	const FVector Along{ Top - Bottom };
	const double Length{ Along.Size() };
	if (Length < 1.) return;
	const FVector Forward{ GetActorForwardVector() };
	const FVector Right{ GetActorRightVector() };
	const FVector Up{ GetActorUpVector() };
	const FVector Direction{ Along / Length };
	// Up off the ramp's surface
	const FVector Normal{ FVector::CrossProduct(Direction, Right).GetSafeNormal() };
	const FQuat Rotation{ FRotationMatrix::MakeFromXZ(Direction, Normal).ToQuat() };
	const FVector Middle{ (Bottom + Top) * 0.5 };
	const double Width{ GetSize().Y };

	// Out from the walkway's edges: the wall on each side, then the deck, then the nav edge
	LeftEdgeGap = GetNavEdgeGap(false);
	RightEdgeGap = GetNavEdgeGap(true);
	const double WallOffset{ Width * 0.5 + SideThickness * 0.5 };
	const double LeftEdgeOffset{ Width * 0.5 + LeftEdgeGap + SideThickness * 0.5 };
	const double RightEdgeOffset{ Width * 0.5 + RightEdgeGap + SideThickness * 0.5 };

	// The slab's top on the diagonal, out to the nav edges' outer faces, which stand on it: the deck between walls and edges
	// walkable (a bare edge there would end the navmesh short of the walls again)
	const double SlabLeft{ LeftEdgeOffset + SideThickness * 0.5 };
	const double SlabRight{ RightEdgeOffset + SideThickness * 0.5 };
	FitEscalatorPart(*Slab, StepMesh, Middle - Normal * (SlabThickness * 0.5) + Right * ((SlabRight - SlabLeft) * 0.5), Rotation,
		FVector(Length, SlabLeft + SlabRight, SlabThickness));
	// The landings flat, their tops level with the ramp's ends: one before the foot, one after the top, as wide as walkway
	// and walls (they only join the walkway to the floors; wider, the top one would stick out over the floor's opening)
	const bool bLandings{ LandingLength > 0.f };
	BottomLanding->SetVisibility(bLandings);
	TopLanding->SetVisibility(bLandings);
	BottomLanding->SetCollisionEnabled(bLandings ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
	TopLanding->SetCollisionEnabled(bLandings ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
	if (bLandings) {
		const FQuat Flat{ GetActorQuat() };
		const FVector LandingSize{ LandingLength, Width + 2. * SideThickness, SlabThickness };
		const FVector Down{ Up * (SlabThickness * 0.5) };
		FitEscalatorPart(*BottomLanding, LandingMesh, Bottom - Forward * (LandingLength * 0.5) - Down, Flat, LandingSize);
		FitEscalatorPart(*TopLanding, LandingMesh, Top + Forward * (LandingLength * 0.5) - Down, Flat, LandingSize);
	}
	// The walls and the nav edges standing on it (the edges keep the cube set in the constructor)
	const FVector Standing{ Middle + Normal * (SideHeight * 0.5) };
	const FVector SideSize{ Length, SideThickness, SideHeight };
	FitEscalatorPart(*LeftSide, SideMesh, Standing - Right * WallOffset, Rotation, SideSize);
	FitEscalatorPart(*RightSide, SideMesh, Standing + Right * WallOffset, Rotation, SideSize);
	FitEscalatorPart(*LeftNavEdge, LeftNavEdge->GetStaticMesh(), Standing - Right * LeftEdgeOffset, Rotation, SideSize);
	FitEscalatorPart(*RightNavEdge, RightNavEdge->GetStaticMesh(), Standing + Right * RightEdgeOffset, Rotation, SideSize);
	UpdateArrow();
	if (bNeighboursToo) RefitNeighbours();
}

double ACrowdEscalator::GetNavEdgeGap(bool bRight) const {
	// Two escalators this nearly parallel (either way round) are side by side: the space between them barely changes along
	// the run, so one edge halfway fits all of it
	constexpr double ParallelCos{ 0.99985 };	// 1 degree
	double Gap{ UCrowdLaneSettings::Get().Belts.EscalatorNavEdgeGap };
	const UWorld* World{ GetWorld() };
	if (!World) return FMath::Max(Gap, double(SideThickness));
	const double FloorTolerance{ UCrowdLaneSettings::Get().Layout.FloorTolerance };
	const double Side{ bRight ? 1. : -1. };
	const FVector Size{ GetSize() };
	FVector Bottom, Top;
	GetRampEnds(Bottom, Top);
	const FVector Forward{ GetActorForwardVector() };
	const FVector Right{ GetActorRightVector() };
	// The ramp's height (slab top) this far along its run from its foot
	const auto HeightAt = [](const FVector& From, const FVector& To, double FromAlong, double ToAlong, double Along) {
		const double Run{ ToAlong - FromAlong };
		return FMath::Abs(Run) < 1. ? From.Z : FMath::Lerp(From.Z, To.Z, (Along - FromAlong) / Run);
	};
	for (const ACrowdEscalator* Other : TActorRange<ACrowdEscalator>(World)) {
		if (Other == this || Other->IsActorBeingDestroyed()) continue;
		if (FMath::Abs(FVector::DotProduct(Other->GetActorForwardVector(), Forward)) < ParallelCos) continue;
		FVector OtherBottom, OtherTop;
		Other->GetRampEnds(OtherBottom, OtherTop);
		// Beside its run
		const double AlongBottom{ FVector::DotProduct(OtherBottom - Bottom, Forward) };
		const double AlongTop{ FVector::DotProduct(OtherTop - Bottom, Forward) };
		const double OverlapFrom{ FMath::Max(0., FMath::Min(AlongBottom, AlongTop)) };
		const double OverlapTo{ FMath::Min(Size.X, FMath::Max(AlongBottom, AlongTop)) };
		if (OverlapTo <= OverlapFrom) continue;
		// At about its height where they're side by side (one a floor up, its foot beside this one's top, isn't)
		const double Along{ (OverlapFrom + OverlapTo) * 0.5 };
		if (FMath::Abs(HeightAt(OtherBottom, OtherTop, AlongBottom, AlongTop, Along) - HeightAt(Bottom, Top, 0., Size.X, Along))
			> FloorTolerance) continue;
		// On this side: the nearer of its two ends
		const double Across{ FMath::Min(FVector::DotProduct(OtherBottom - Bottom, Right) * Side, FVector::DotProduct(OtherTop - Bottom, Right) * Side) };
		if (Across <= 0.) continue;
		// The edge in the middle of the space between the two walkways
		const double Between{ Across - (Size.Y + Other->GetSize().Y) * 0.5 };
		Gap = FMath::Min(Gap, (Between - SideThickness) * 0.5);
	}
	return FMath::Max(Gap, double(SideThickness));
}

void ACrowdEscalator::RefitIfEdgesMoved() {
	if (!FMath::IsNearlyEqual(GetNavEdgeGap(false), LeftEdgeGap, 0.5) || !FMath::IsNearlyEqual(GetNavEdgeGap(true), RightEdgeGap, 0.5)) {
		UpdateParts(false);
	}
}

void ACrowdEscalator::RefitNeighbours() {
	const UWorld* World{ GetWorld() };
	if (!World) return;
	for (ACrowdEscalator* Other : TActorRange<ACrowdEscalator>(World)) {
		if (Other != this && !Other->IsActorBeingDestroyed()) Other->RefitIfEdgesMoved();
	}
}

void ACrowdEscalator::UpdateArrow() {
	FVector Bottom, Top;
	GetRampEnds(Bottom, Top);
	const FVector From{ bRunsDown ? Top : Bottom };
	const FVector To{ bRunsDown ? Bottom : Top };
	Arrow->SetWorldLocationAndRotation(From, (To - From).Rotation());
	Arrow->SetVisibility(true);
}

ACrowdSingleLaneEscalator::ACrowdSingleLaneEscalator() {
	LaneCount = 1;
	// About the narrowest one lane allows (GetMinWidth: a 45 cm lane, 40 cm clearance each side)
	Foot->SetRelativeScale3D(FVector(8.5f, 1.3f, 4.5f));
}
