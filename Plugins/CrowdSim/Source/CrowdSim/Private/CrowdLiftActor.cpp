#include "CrowdLiftActor.h"

#include "BaseWaypoint.h"
#include "CrowdLaneSettings.h"
#include "CrowdZoneParts.h"
#include "Components/ArrowComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "NavAreas/NavArea_Default.h"
#include "NavLinkComponent.h"
#include "NavigationSystem.h"
#include "UObject/ConstructorHelpers.h"

namespace {
	// A lobby pad's thickness (cm): its top is at the stop's floor. Fixed, like a floor's thickness: geometry, not something to tune
	constexpr double PadThickness{ 20. };
	// The cabin is never drawn or counted smaller than this across (cm)
	constexpr double MinCabinSide{ 50. };
	// How high the door's arrow floats above the floor (cm)
	constexpr double DoorArrowHeightCm{ 100. };
	// Transforms and positions closer than this (cm) are the same
	constexpr double SameTolerance{ 0.01 };
}

ACrowdLift::ACrowdLift() {
	PrimaryActorTick.bCanEverTick = true;
	// The layout editor keeps working while the game is paused
	PrimaryActorTick.bTickEvenWhenPaused = true;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	PartMesh = Cube.Object;

	// A 2 m by 2 m cabin
	Foot = CreateDefaultSubobject<USceneComponent>(TEXT("Foot"));
	SetRootComponent(Foot);
	Foot->SetRelativeScale3D(FVector(2.f, 2.f, 1.f));

	Cabin = CrowdZoneParts::MakePart(*this, Foot, TEXT("Cabin"));
	// Seen and clicked in the layout editor (Visibility traces), never in the navmesh and nothing walks into it
	Cabin->SetCanEverAffectNavigation(false);
	Cabin->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Cabin->SetCollisionResponseToAllChannels(ECR_Ignore);
	Cabin->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

	DoorArrow = CreateDefaultSubobject<UArrowComponent>(TEXT("DoorArrow"));
	DoorArrow->SetupAttachment(Foot);
	DoorArrow->SetUsingAbsoluteLocation(true);
	DoorArrow->SetUsingAbsoluteRotation(true);
	DoorArrow->SetUsingAbsoluteScale(true);
	DoorArrow->ArrowSize = 1.f;
	DoorArrow->SetCanEverAffectNavigation(false);
}

void ACrowdLift::OnConstruction(const FTransform& Transform) {
	Super::OnConstruction(Transform);
	UpdateParts();
}

void ACrowdLift::BeginPlay() {
	UpdateParts();
	Super::BeginPlay();
	if (UCrowdLiftSubsystem* Lifts{ GetWorld()->GetSubsystem<UCrowdLiftSubsystem>() }) {
		PushedSetup = MakeSetup();
		LiftId = Lifts->AddLift(PushedSetup);
	}
	// Its links at once, so the navmesh's first build has them (and none before play begins: nothing would take them away if it never did)
	UpdateLinks();
	bLinksDirty = false;
}

void ACrowdLift::DestroyLinks() {
	for (AActor* Host : LinkHosts) {
		if (IsValid(Host)) Host->Destroy();
	}
	LinkHosts.Reset();
}

void ACrowdLift::EndPlay(const EEndPlayReason::Type EndPlayReason) {
	DestroyLinks();
	if (LiftId != INDEX_NONE) {
		if (UCrowdLiftSubsystem* Lifts{ GetWorld() ? GetWorld()->GetSubsystem<UCrowdLiftSubsystem>() : nullptr }) Lifts->RemoveLift(LiftId);
		LiftId = INDEX_NONE;
	}
	Super::EndPlay(EndPlayReason);
}

void ACrowdLift::Tick(float DeltaSeconds) {
	Super::Tick(DeltaSeconds);
	// Moved, turned, scaled or edited: its parts follow at once, its links once it has stood still
	bool bMoved{ false };
	if (!GetActorTransform().Equals(PartsTransform, SameTolerance) || PartsStopCount != StopCount || !FMath::IsNearlyEqual(PartsSpacing, StopSpacingMetres)) {
		UpdateParts();
		bMoved = true;
	}
	if (bLinksDirty && !bMoved && HasActorBegunPlay()) {
		LinksStillSeconds += DeltaSeconds;
		if (LinksStillSeconds >= ABaseWaypoint::SettleTime) {
			bLinksDirty = false;
			UpdateLinks();
		}
	}
	PlaceCabin();
}

void ACrowdLift::SetStops(int32 InStopCount, float InSpacingMetres) {
	StopCount = FMath::Clamp(InStopCount, MinStops, MaxStops);
	StopSpacingMetres = FMath::Clamp(InSpacingMetres, MinSpacingMetres, MaxSpacingMetres);
	UpdateParts();
}

void ACrowdLift::SetSpeed(float InMetresPerSecond) {
	SpeedMetresPerSecond = FMath::Clamp(InMetresPerSecond, MinSpeedMetresPerSecond, MaxSpeedMetresPerSecond);
	UpdateParts();
}

FVector2D ACrowdLift::GetCabinSize() const {
	const FVector Scale{ GetActorScale3D() };
	return FVector2D(FMath::Max(double(FMath::Abs(Scale.X)) * 100., MinCabinSide), FMath::Max(double(FMath::Abs(Scale.Y)) * 100., MinCabinSide));
}

int32 ACrowdLift::GetCapacity() const {
	const FVector2D Size{ GetCabinSize() };
	const double AreaSquareMetres{ Size.X * Size.Y / 10000. };
	return FMath::Max(1, FMath::FloorToInt(float(AreaSquareMetres * double(UCrowdLaneSettings::Get().Lift.PeoplePerSquareMetre))));
}

FVector ACrowdLift::GetStopFloor(int32 Stop) const {
	return GetActorLocation() + FVector(0., 0., double(Stop) * double(StopSpacingMetres) * 100.);
}

FVector ACrowdLift::GetLobbyLocation(int32 Stop) const {
	const FVector2D Size{ GetCabinSize() };
	const FVector Forward{ FRotator(0., GetActorRotation().Yaw, 0.).Vector() };
	return GetStopFloor(Stop) + Forward * (Size.X * 0.5 + double(UCrowdLaneSettings::Get().Lift.LobbyDepthCm) * 0.5);
}

TArray<FVector> ACrowdLift::GetLobbies() const {
	TArray<FVector> Lobbies;
	for (int32 Stop{}; Stop < StopCount; ++Stop) Lobbies.Add(GetLobbyLocation(Stop));
	return Lobbies;
}

FCrowdLiftSetup ACrowdLift::MakeSetup() const {
	FCrowdLiftSetup Setup;
	for (int32 Stop{}; Stop < StopCount; ++Stop) Setup.StopHeightsCm.Add(float(GetStopFloor(Stop).Z));
	Setup.Lobbies = GetLobbies();
	Setup.SpeedCmPerSecond = SpeedMetresPerSecond * 100.f;
	Setup.Capacity = GetCapacity();
	Setup.CabinCentre = GetActorLocation();
	Setup.CabinSizeCm = GetCabinSize();
	// The lobbies are in front of the door (the actor's +X): the way in is back along it
	Setup.Inward = -FRotator(0., GetActorRotation().Yaw, 0.).Vector();
	return Setup;
}

void ACrowdLift::UpdateParts() {
	PartsTransform = GetActorTransform();
	PartsStopCount = StopCount;
	PartsSpacing = StopSpacingMetres;
	const UCrowdLaneSettings& Settings{ UCrowdLaneSettings::Get() };
	const FVector2D Size{ GetCabinSize() };
	const FQuat Rotation{ FRotator(0., GetActorRotation().Yaw, 0.).Quaternion() };
	const FVector Forward{ Rotation.GetForwardVector() };
	const double LobbyDepth{ double(Settings.Lift.LobbyDepthCm) };
	const TArray<FVector> Lobbies{ GetLobbies() };

	// The lobby pads: a slab of floor in front of the door at each stop above the first
	const int32 Wanted{ FMath::Max(StopCount - 1, 0) };
	while (Pads.Num() > Wanted) {
		if (UStaticMeshComponent* Extra{ Pads.Pop() }) Extra->DestroyComponent();
	}
	while (Pads.Num() < Wanted) {
		// A name of its own each time: one a destroyed pad had may still be held by it until it is collected
		UStaticMeshComponent* Pad{ NewObject<UStaticMeshComponent>(this, MakeUniqueObjectName(this, UStaticMeshComponent::StaticClass(), TEXT("Pad"))) };
		Pad->SetUsingAbsoluteLocation(true);
		Pad->SetUsingAbsoluteRotation(true);
		Pad->SetUsingAbsoluteScale(true);
		Pad->SetMobility(EComponentMobility::Movable);
		// Its mesh before it is registered, so the navmesh finds its geometry at once (set after, the navigation system never gathers it)
		Pad->SetStaticMesh(PartMesh);
		Pad->SetupAttachment(GetRootComponent());
		AddInstanceComponent(Pad);
		Pad->RegisterComponent();
		Pads.Add(Pad);
	}
	for (int32 Index{}; Index < Pads.Num(); ++Index) {
		// A pad's top is its stop's floor: its centre half a slab below the lobby
		const FVector Centre{ Lobbies[Index + 1] - FVector(0., 0., PadThickness * 0.5) };
		CrowdZoneParts::FitPart(*Pads[Index], PartMesh, Centre, Rotation, FVector(LobbyDepth, Size.Y, PadThickness));
	}

	// The door's arrow, on the cabin's front at the first floor
	DoorArrow->SetWorldLocation(GetStopFloor(0) + Forward * (Size.X * 0.5) + FVector(0., 0., DoorArrowHeightCm));
	DoorArrow->SetWorldRotation(Rotation);

	// Its links follow once it has stood still
	bLinksDirty = true;
	LinksStillSeconds = 0.f;

	PlaceCabin();

	// Told of any change (the cabin starts again only if its floors or speed changed)
	if (LiftId != INDEX_NONE) {
		const FCrowdLiftSetup Setup{ MakeSetup() };
		if (!(Setup == PushedSetup)) {
			PushedSetup = Setup;
			if (UCrowdLiftSubsystem* Lifts{ GetWorld()->GetSubsystem<UCrowdLiftSubsystem>() }) Lifts->UpdateLift(LiftId, Setup);
		}
	}
}

void ACrowdLift::UpdateLinks() {
	// A link between every two lobbies (both ways): from the lower one to the upper one, in its own component standing at the lower lobby
	// Only once play has begun: BeginPlay and EndPlay are what make and take away these actors
	if (!HasActorBegunPlay()) return;
	struct FWantedLink { FVector From; FVector Offset; };
	TArray<FWantedLink> Wanted;
	const TArray<FVector> Lobbies{ GetLobbies() };
	for (int32 From{}; From < StopCount; ++From) {
		for (int32 To{ From + 1 }; To < StopCount; ++To) Wanted.Add({ Lobbies[From], Lobbies[To] - Lobbies[From] });
	}
	// Nothing to do if they are where they were
	bool bSame{ LinkHosts.Num() == Wanted.Num() };
	for (int32 i{}; i < Wanted.Num() && bSame; ++i) {
		const UNavLinkComponent* Part{ IsValid(LinkHosts[i]) ? LinkHosts[i]->FindComponentByClass<UNavLinkComponent>() : nullptr };
		bSame = Part && Part->GetComponentLocation().Equals(Wanted[i].From, SameTolerance) && Part->Links.Num() == 1 && Part->Links[0].Right.Equals(Wanted[i].Offset, SameTolerance);
	}
	if (bSame) return;

	DestroyLinks();
	// Only in a running game: in the editor there is no navmesh to join
	UWorld* World{ GetWorld() };
	if (!World || !World->IsGameWorld()) return;
	FNavigationLink Template;
	Template.SetAreaClass(UNavArea_Default::StaticClass());
	for (const FWantedLink& Wants : Wanted) {
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Params.Owner = this;
		AActor* Host{ World->SpawnActor<AActor>(Wants.From, FRotator::ZeroRotator, Params) };
		if (!Host) continue;
		Host->SetActorTickEnabled(false);
		Host->SetActorHiddenInGame(true);
		USceneComponent* Root{ NewObject<USceneComponent>(Host, TEXT("Root")) };
		Host->SetRootComponent(Root);
		Root->RegisterComponent();
		Host->SetActorLocation(Wants.From);
		UNavLinkComponent* Part{ NewObject<UNavLinkComponent>(Host, TEXT("Link")) };
		FNavigationLink Link{ Template };
		Link.Left = FVector::ZeroVector;
		Link.Right = Wants.Offset;
		Link.Direction = ENavLinkDirection::BothWays;
		Part->Links.Reset();
		Part->Links.Add(Link);
		Part->SetupAttachment(Root);
		Part->RegisterComponent();
		LinkHosts.Add(Host);
	}
}

void ACrowdLift::PlaceCabin() {
	const FVector2D Size{ GetCabinSize() };
	const double CabinHeight{ double(UCrowdLaneSettings::Get().Lift.CabinHeightCm) };
	const FQuat Rotation{ FRotator(0., GetActorRotation().Yaw, 0.).Quaternion() };
	// Where the cabin's floor is: the subsystem's cabin once it has begun play, the first stop's until then
	double FloorZ{ GetStopFloor(0).Z };
	if (LiftId != INDEX_NONE) {
		if (const UCrowdLiftSubsystem* Lifts{ GetWorld()->GetSubsystem<UCrowdLiftSubsystem>() }) {
			if (const CrowdLift::FCabin* State{ Lifts->GetCabin(LiftId) }) FloorZ = double(State->HeightCm);
		}
	}
	const FVector Centre(GetActorLocation().X, GetActorLocation().Y, FloorZ + CabinHeight * 0.5);
	CrowdZoneParts::FitPart(*Cabin, PartMesh, Centre, Rotation, FVector(Size.X, Size.Y, CabinHeight));
}
