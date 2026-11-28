#include "CrowdGantry.h"
#include "CrowdLaneSettings.h"
#include "CrowdZoneParts.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

namespace {
	// How thick a hidden nav edge is (inside its cabinet)
	constexpr double NavEdgeThickness{ 5. };
}

ACrowdGantry::ACrowdGantry() {
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	CabinetMesh = Cube.Object;

	// The box (1 m before scaling) is the passage: 1.5 m long, 1 m wide
	Box->SetRelativeScale3D(FVector(1.5f, 1.f, 0.2f));
	Flow = ECrowdLaneFlow::OneWay;
	LaneCount = 1;
	MaxAgentsInside = 1;

	LeftCabinet = CrowdZoneParts::MakePart(*this, Box, TEXT("LeftCabinet"));
	RightCabinet = CrowdZoneParts::MakePart(*this, Box, TEXT("RightCabinet"));
	// Seen, not in the navmesh: in it, the navmesh would end 57 cm short of each and close the passage; the hidden nav edges
	// inside them keep agents out instead
	for (UStaticMeshComponent* Cabinet : { LeftCabinet.Get(), RightCabinet.Get() }) Cabinet->SetCanEverAffectNavigation(false);
	LeftNavEdge = CrowdZoneParts::MakeNavPart(*this, Box, TEXT("LeftNavEdge"), Cube.Object, /*bStaticTraces*/ false);
	RightNavEdge = CrowdZoneParts::MakeNavPart(*this, Box, TEXT("RightNavEdge"), Cube.Object, /*bStaticTraces*/ false);
}

void ACrowdGantry::OnConstruction(const FTransform& Transform) {
	Super::OnConstruction(Transform);
	UpdateParts();
}

void ACrowdGantry::BeginPlay() {
	UpdateParts();
	Super::BeginPlay();
}

void ACrowdGantry::Tick(float DeltaSeconds) {
	// Moved, turned or scaled: the cabinets follow at once; its lanes once it has settled (the zone's tick)
	if (!GetActorTransform().Equals(PartsTransform, 0.01)) UpdateParts();
	Super::Tick(DeltaSeconds);
}

void ACrowdGantry::UpdateParts() {
	PartsTransform = GetActorTransform();
	const FVector Extent{ Box->GetScaledBoxExtent().GetAbs() };
	const FQuat Rotation{ GetActorQuat() };
	const FVector Right{ GetActorRightVector() };
	const FVector Up{ GetActorUpVector() };
	// On its floor (the box's bottom face), as long as the passage
	const FVector Floor{ GetActorLocation() - Up * Extent.Z };
	const double HalfWidth{ Extent.Y };
	const double CabinetOffset{ HalfWidth + CabinetWidth * 0.5 };
	const FVector CabinetSize{ 2. * Extent.X, CabinetWidth, CabinetHeight };
	const FVector Standing{ Floor + Up * (CabinetHeight * 0.5) };
	CrowdZoneParts::FitPart(*LeftCabinet, CabinetMesh, Standing - Right * CabinetOffset, Rotation, CabinetSize);
	CrowdZoneParts::FitPart(*RightCabinet, CabinetMesh, Standing + Right * CabinetOffset, Rotation, CabinetSize);
	CrowdZoneParts::SetPartMaterial(*LeftCabinet, PartsMaterial);
	CrowdZoneParts::SetPartMaterial(*RightCabinet, PartsMaterial);
	// The nav edges NavEdgeGapFor the passage out from it: NavEdgeGap (the navmesh ending just inside the cabinets), or
	// further for a narrow passage, so it keeps a strip of navmesh. Never beyond a cabinet's outer face (a narrow cabinet), or a neighbour's edge would cut into the next passage
	const double Gap{ FMath::Clamp(UCrowdLaneSettings::Get().Layout.NavEdgeGapFor(2. * HalfWidth), 0., FMath::Max(0., CabinetWidth - NavEdgeThickness)) };
	const double EdgeOffset{ HalfWidth + Gap + NavEdgeThickness * 0.5 };
	const FVector EdgeSize{ 2. * Extent.X, NavEdgeThickness, CabinetHeight };
	CrowdZoneParts::FitPart(*LeftNavEdge, LeftNavEdge->GetStaticMesh(), Standing - Right * EdgeOffset, Rotation, EdgeSize);
	CrowdZoneParts::FitPart(*RightNavEdge, RightNavEdge->GetStaticMesh(), Standing + Right * EdgeOffset, Rotation, EdgeSize);
}

ACrowdAccessibleGantry::ACrowdAccessibleGantry() {
	Box->SetRelativeScale3D(FVector(1.5f, 1.5f, 0.2f));
	Flow = ECrowdLaneFlow::Alternating;
}
