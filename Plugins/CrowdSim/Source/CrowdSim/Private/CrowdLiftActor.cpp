#include "CrowdLiftActor.h"

#include "BaseWaypoint.h"
#include "CrowdLaneSettings.h"
#include "CrowdLiftModel.h"
#include "Materials/MaterialInstanceDynamic.h"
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
	// The floor a lobby pad has beyond the waiting columns (cm)
	constexpr double PadSideMargin{ 50. };
	// The cabin is never drawn or counted smaller than this across (cm)
	constexpr double MinCabinSide{ 50. };
	// How high the door's arrow floats above the floor (cm)
	constexpr double DoorArrowHeightCm{ 100. };
	// Transforms and positions closer than this (cm) are the same
	constexpr double SameTolerance{ 0.01 };

	// The model's parts (cm): geometry, fixed like a floor's thickness. A cabin's parts, then a stop's
	enum ECabinPart { CabFloor, CabCeiling, CabLight, CabBack, CabPostL, CabPostR, CabRailL, CabRailR, CabRailBack, CabDoorL, CabDoorR, CabRearDoorL, CabRearDoorR };
	enum EStopPart { StopHeader, StopJambL, StopJambR, StopDoorL, StopDoorR, StopIndicator, StopArrowUp, StopArrowDown, StopCallPanel, StopCallButton, StopSill };
	constexpr double FloorSlab{ 6. }, CeilingSlab{ 8. }, PostSize{ 8. }, RailSize{ 4. }, RailHeight{ 95. }, DoorThickness{ 5. };
	constexpr double LandingDepth{ 8. }, HeaderHeight{ 14. }, DoorHeightMax{ 215. }, IndicatorHeight{ 20. }, ShaftPost{ 6. };
	constexpr double CallPanelHeight{ 105. };

	// The model's colours: brushed steel for the doors, dark frames, a lit ceiling, amber for what is lit
	const FLinearColor SteelColour(0.80f, 0.82f, 0.86f), WallColour(0.60f, 0.62f, 0.66f), ChromeColour(0.90f, 0.91f, 0.93f), DarkColour(0.10f, 0.10f, 0.12f);
	const FLinearColor FloorColour(0.14f, 0.14f, 0.15f), LightColour(1.f, 0.97f, 0.85f), AmberOn(1.f, 0.65f, 0.f), AmberOff(0.20f, 0.14f, 0.02f);

	FLinearColor CabinColour(int32 Part) {
		switch (Part) {
			case CabFloor: return FloorColour;
			case CabCeiling: return WallColour;
			case CabLight: return LightColour;
			case CabBack: return WallColour;
			case CabPostL: case CabPostR: return DarkColour;
			case CabRailL: case CabRailR: case CabRailBack: return ChromeColour;
			default: return SteelColour;
		}
	}

	// A model part no agent meets: seen only, nothing for the navmesh
	void MakeVisualOnly(UStaticMeshComponent& Part) {
		Part.SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part.SetCanEverAffectNavigation(false);
	}

	UMaterialInstanceDynamic* Tint(UStaticMeshComponent& Part, const FLinearColor& Colour) {
		UMaterialInstanceDynamic* Material{ Part.CreateDynamicMaterialInstance(0) };
		if (Material) Material->SetVectorParameterValue(TEXT("Color"), Colour);
		return Material;
	}
}

namespace {
	FLinearColor StopColour(int32 Part) {
		switch (Part) {
			case StopDoorL: case StopDoorR: return SteelColour;
			case StopArrowUp: case StopArrowDown: case StopCallButton: return AmberOff;
			case StopSill: return ChromeColour;
			default: return DarkColour;
		}
	}

	// Where the model stands: the shaft's middle on the ground, turned to face the door, and its size
	struct FModelFrame {
		FVector Origin;
		FQuat Rotation;
		FVector Forward, Right;
		double Depth, Width, Height, DoorHeight;

		FVector At(double X, double Y, double Z) const { return Origin + Forward * X + Right * Y + FVector(0., 0., Z); }
	};

	void Place(UStaticMeshComponent& Part, UStaticMesh* Mesh, const FModelFrame& Frame, double X, double Y, double Z, const FVector& Size) {
		CrowdZoneParts::FitPart(Part, Mesh, Frame.At(X, Y, Z), Frame.Rotation, Size);
	}

	// The cabin's doors, two panels at each end sliding into the corner posts as they open (the rear ones shut: a wall, unless the cabin is at a stop that opens
	// at the back)
	void FitCabinDoors(const FModelFrame& Frame, const TArray<TObjectPtr<UStaticMeshComponent>>& Parts, UStaticMesh* Mesh, double FloorZ, float FrontOpen, float RearOpen) {
		const float Opening{ float(Frame.Width - 2. * PostSize) };
		for (const int32 Side : { -1, 1 }) {
			const CrowdLiftModel::FDoorPanel Front{ CrowdLiftModel::DoorPanel(FrontOpen, Opening, Side) };
			Place(*Parts[Side < 0 ? CabDoorL : CabDoorR], Mesh, Frame, Frame.Depth * 0.5 - DoorThickness * 0.6, Front.CentreY, FloorZ + Frame.DoorHeight * 0.5,
				FVector(DoorThickness, Front.Width, Frame.DoorHeight));
			const CrowdLiftModel::FDoorPanel Rear{ CrowdLiftModel::DoorPanel(RearOpen, Opening, Side) };
			Place(*Parts[Side < 0 ? CabRearDoorL : CabRearDoorR], Mesh, Frame, -Frame.Depth * 0.5 + DoorThickness * 0.6, Rear.CentreY, FloorZ + Frame.DoorHeight * 0.5,
				FVector(DoorThickness, Rear.Width, Frame.DoorHeight));
		}
	}

	// The same frame seen from the back: for a stop whose door is at the back
	FModelFrame Reversed(const FModelFrame& Frame) {
		FModelFrame Back{ Frame };
		Back.Rotation = Frame.Rotation * FQuat(FVector::UpVector, UE_DOUBLE_PI);
		Back.Forward = -Frame.Forward;
		Back.Right = -Frame.Right;
		return Back;
	}

	// The cabin: a floor, a ceiling and its light, a back wall, corner posts, rails (open at the sides, so those inside are seen), and the doors
	void FitCabin(const FModelFrame& Frame, const TArray<TObjectPtr<UStaticMeshComponent>>& Parts, UStaticMesh* Mesh, double FloorZ, float FrontOpen, float RearOpen) {
		const double D{ Frame.Depth }, W{ Frame.Width }, H{ Frame.Height }, Inside{ H - CeilingSlab };
		Place(*Parts[CabFloor], Mesh, Frame, 0., 0., FloorZ - FloorSlab * 0.5, FVector(D, W, FloorSlab));
		Place(*Parts[CabCeiling], Mesh, Frame, 0., 0., FloorZ + H - CeilingSlab * 0.5, FVector(D, W, CeilingSlab));
		Place(*Parts[CabLight], Mesh, Frame, 0., 0., FloorZ + Inside - 1., FVector(D * 0.6, W * 0.6, 2.));
		Place(*Parts[CabBack], Mesh, Frame, -D * 0.5 + 3., 0., FloorZ + Inside * 0.5, FVector(6., W, Inside));
		Place(*Parts[CabPostL], Mesh, Frame, D * 0.5 - PostSize * 0.5, -(W * 0.5 - PostSize * 0.5), FloorZ + Inside * 0.5, FVector(PostSize, PostSize, Inside));
		Place(*Parts[CabPostR], Mesh, Frame, D * 0.5 - PostSize * 0.5, W * 0.5 - PostSize * 0.5, FloorZ + Inside * 0.5, FVector(PostSize, PostSize, Inside));
		Place(*Parts[CabRailL], Mesh, Frame, 0., -(W * 0.5 - RailSize * 0.5), FloorZ + RailHeight, FVector(D - 2. * PostSize, RailSize, RailSize));
		Place(*Parts[CabRailR], Mesh, Frame, 0., W * 0.5 - RailSize * 0.5, FloorZ + RailHeight, FVector(D - 2. * PostSize, RailSize, RailSize));
		Place(*Parts[CabRailBack], Mesh, Frame, -D * 0.5 + 6. + RailSize * 0.5, 0., FloorZ + RailHeight, FVector(RailSize, W - 2. * PostSize, RailSize));
		FitCabinDoors(Frame, Parts, Mesh, FloorZ, FrontOpen, RearOpen);
	}

	// A stop's landing doors: shut unless the cabin is there with its doors open
	void FitLandingDoors(const FModelFrame& Frame, const TArray<TObjectPtr<UStaticMeshComponent>>& Parts, int32 Stop, UStaticMesh* Mesh, double StopZ, float Open) {
		const int32 Base{ Stop * ACrowdLift::StopPartCount };
		const double JambWidth{ 10. };
		const float Opening{ float(Frame.Width - 2. * JambWidth) };
		for (const int32 Side : { -1, 1 }) {
			const CrowdLiftModel::FDoorPanel Panel{ CrowdLiftModel::DoorPanel(Open, Opening, Side) };
			Place(*Parts[Base + (Side < 0 ? StopDoorL : StopDoorR)], Mesh, Frame, Frame.Depth * 0.5 + DoorThickness * 0.5, Panel.CentreY, StopZ + Frame.DoorHeight * 0.5,
				FVector(DoorThickness, Panel.Width, Frame.DoorHeight));
		}
	}

	// A stop's frame round its doors, the indicator with its two arrows above them, the call panel beside them, and the sill
	void FitLanding(const FModelFrame& Frame, const TArray<TObjectPtr<UStaticMeshComponent>>& Parts, int32 Stop, UStaticMesh* Mesh, UStaticMesh* Cone, double StopZ, float Open) {
		const int32 Base{ Stop * ACrowdLift::StopPartCount };
		const double D{ Frame.Depth }, W{ Frame.Width }, Door{ Frame.DoorHeight }, Front{ D * 0.5 };
		const double JambWidth{ 10. }, Frame_{ Door + HeaderHeight };
		Place(*Parts[Base + StopHeader], Mesh, Frame, Front + LandingDepth * 0.5, 0., StopZ + Door + HeaderHeight * 0.5, FVector(LandingDepth, W, HeaderHeight));
		Place(*Parts[Base + StopJambL], Mesh, Frame, Front + LandingDepth * 0.5, -(W * 0.5 - JambWidth * 0.5), StopZ + Frame_ * 0.5, FVector(LandingDepth, JambWidth, Frame_));
		Place(*Parts[Base + StopJambR], Mesh, Frame, Front + LandingDepth * 0.5, W * 0.5 - JambWidth * 0.5, StopZ + Frame_ * 0.5, FVector(LandingDepth, JambWidth, Frame_));
		FitLandingDoors(Frame, Parts, Stop, Mesh, StopZ, Open);
		const double IndicatorZ{ StopZ + Frame_ + IndicatorHeight * 0.5 + 2. };
		Place(*Parts[Base + StopIndicator], Mesh, Frame, Front + 3., 0., IndicatorZ, FVector(6., 46., IndicatorHeight));
		// An up arrow and a down arrow, lit for the way the cabin goes
		Place(*Parts[Base + StopArrowUp], Cone, Frame, Front + 7., -10., IndicatorZ, FVector(12., 12., 15.));
		const FQuat Flipped{ Frame.Rotation * FQuat(FVector::ForwardVector, UE_DOUBLE_PI) };
		CrowdZoneParts::FitPart(*Parts[Base + StopArrowDown], Cone, Frame.At(Front + 7., 10., IndicatorZ), Flipped, FVector(12., 12., 15.));
		Place(*Parts[Base + StopCallPanel], Mesh, Frame, Front + 3., W * 0.5 + 16., StopZ + CallPanelHeight, FVector(5., 16., 36.));
		Place(*Parts[Base + StopCallButton], Mesh, Frame, Front + 6., W * 0.5 + 16., StopZ + CallPanelHeight, FVector(3., 8., 8.));
		Place(*Parts[Base + StopSill], Mesh, Frame, Front + 7., 0., StopZ + 1., FVector(14., W, 2.));
	}

	void FitShaft(const FModelFrame& Frame, const TArray<TObjectPtr<UStaticMeshComponent>>& Posts, UStaticMesh* Mesh, double BaseZ, double Total) {
		int32 Post{ 0 };
		for (const int32 Forward : { -1, 1 }) {
			for (const int32 Side : { -1, 1 }) {
				if (!Posts.IsValidIndex(Post)) return;
				Place(*Posts[Post++], Mesh, Frame, double(Forward) * (Frame.Depth * 0.5 + ShaftPost * 0.5), double(Side) * (Frame.Width * 0.5 + ShaftPost * 0.5), BaseZ + Total * 0.5,
					FVector(ShaftPost, ShaftPost, Total));
			}
		}
	}
}

static_assert(CabRearDoorR + 1 == ACrowdLift::CabinPartCount, "The cabin's parts and their count agree");
static_assert(StopSill + 1 == ACrowdLift::StopPartCount, "A stop's parts and their count agree");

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

	// The cabin's pick volume is not drawn: the model below is
	Cabin->SetVisibility(false);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cone(TEXT("/Engine/BasicShapes/Cone.Cone"));
	ConeMesh = Cone.Object;
	for (int32 Part{}; Part < CabinPartCount; ++Part) {
		UStaticMeshComponent* Model{ CrowdZoneParts::MakePart(*this, Foot, *FString::Printf(TEXT("CabinPart%d"), Part)) };
		Model->SetStaticMesh(PartMesh);
		MakeVisualOnly(*Model);
		CabinModel.Add(Model);
	}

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
	if (!GetActorTransform().Equals(PartsTransform, SameTolerance) || PartsStopCount != StopCount || PartsRearDoors != RearDoorStops || !FMath::IsNearlyEqual(PartsSpacing, StopSpacingMetres)) {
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
	AnimateModel();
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
	// In front of the door at the end this stop opens on
	const FVector Forward{ FRotator(0., GetActorRotation().Yaw, 0.).Vector() * (HasRearDoor(Stop) ? -1. : 1.) };
	return GetStopFloor(Stop) + Forward * (Size.X * 0.5 + double(UCrowdLaneSettings::Get().Lift.LobbyDepthCm) * 0.5);
}

void ACrowdLift::SetRearDoorStops(int32 Mask) {
	RearDoorStops = Mask & ((1 << StopCount) - 1);
	UpdateParts();
}

void ACrowdLift::SetRearDoor(int32 Stop, bool bRear) {
	if (Stop < 0 || Stop >= StopCount) return;
	SetRearDoorStops(bRear ? (RearDoorStops | (1 << Stop)) : (RearDoorStops & ~(1 << Stop)));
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
	// The lobbies are in front of the door (the actor's +X at a front stop, -X at a rear one): the way in is back along it
	Setup.Inward = -FRotator(0., GetActorRotation().Yaw, 0.).Vector();
	Setup.RearDoorStops = RearDoorStops & ((1 << StopCount) - 1);
	return Setup;
}

void ACrowdLift::UpdateParts() {
	PartsTransform = GetActorTransform();
	PartsStopCount = StopCount;
	PartsRearDoors = RearDoorStops;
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
		// As wide as the cabin and the two columns of those waiting beside its doorway (and a margin), so there is floor to stand on
		CrowdZoneParts::FitPart(*Pads[Index], PartMesh, Centre, Rotation, FVector(LobbyDepth, Size.Y + 2. * (double(Settings.Lift.WaitingSideCm) + PadSideMargin), PadThickness));
	}

	// The model: the stops' landings and the shaft's posts for the stops there are, every part where it goes
	BuildStopModel();
	FitModel();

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

const UStaticMeshComponent* ACrowdLift::GetCabinDoor() const {
	return CabinModel.IsValidIndex(CabDoorL) ? CabinModel[CabDoorL].Get() : nullptr;
}

const UStaticMeshComponent* ACrowdLift::GetLandingDoor(int32 Stop) const {
	const int32 Index{ Stop * StopPartCount + StopDoorL };
	return Stop >= 0 && StopModel.IsValidIndex(Index) ? StopModel[Index].Get() : nullptr;
}

double ACrowdLift::GetCabinFloorZ() const {
	double FloorZ{ GetStopFloor(0).Z };
	if (LiftId != INDEX_NONE) {
		if (const UCrowdLiftSubsystem* Lifts{ GetWorld()->GetSubsystem<UCrowdLiftSubsystem>() }) {
			if (const CrowdLift::FCabin* State{ Lifts->GetCabin(LiftId) }) FloorZ = double(State->HeightCm);
		}
	}
	return FloorZ;
}

void ACrowdLift::PlaceCabin() {
	const FVector2D Size{ GetCabinSize() };
	const double CabinHeight{ double(UCrowdLaneSettings::Get().Lift.CabinHeightCm) };
	const FQuat Rotation{ FRotator(0., GetActorRotation().Yaw, 0.).Quaternion() };
	const double FloorZ{ GetCabinFloorZ() };
	const FVector Centre(GetActorLocation().X, GetActorLocation().Y, FloorZ + CabinHeight * 0.5);
	CrowdZoneParts::FitPart(*Cabin, PartMesh, Centre, Rotation, FVector(Size.X, Size.Y, CabinHeight));
}

void ACrowdLift::BuildStopModel() {
	const auto NewPart = [this](UStaticMesh* Mesh) {
		// A name of its own each time (see the pads)
		UStaticMeshComponent* Part{ NewObject<UStaticMeshComponent>(this, MakeUniqueObjectName(this, UStaticMeshComponent::StaticClass(), TEXT("Model"))) };
		Part->SetUsingAbsoluteLocation(true);
		Part->SetUsingAbsoluteRotation(true);
		Part->SetUsingAbsoluteScale(true);
		Part->SetMobility(EComponentMobility::Movable);
		// Seen only, and before it is registered, so the navmesh never takes it in
		MakeVisualOnly(*Part);
		Part->SetStaticMesh(Mesh);
		Part->SetupAttachment(GetRootComponent());
		AddInstanceComponent(Part);
		Part->RegisterComponent();
		return Part;
	};
	const auto Resize = [&](TArray<TObjectPtr<UStaticMeshComponent>>& Parts, int32 Wanted, auto MeshOf) {
		while (Parts.Num() > Wanted) {
			if (UStaticMeshComponent* Extra{ Parts.Pop() }) Extra->DestroyComponent();
		}
		while (Parts.Num() < Wanted) Parts.Add(NewPart(MeshOf(Parts.Num())));
	};
	const int32 Stops{ StopCount };
	const bool bSame{ StopModel.Num() == Stops * StopPartCount && ShaftModel.Num() == ShaftPostCount && StopLights.Num() == Stops * 3 };
	Resize(StopModel, Stops * StopPartCount, [this](int32 Index) {
		const int32 Part{ Index % StopPartCount };
		return Part == StopArrowUp || Part == StopArrowDown ? ConeMesh.Get() : PartMesh.Get();
	});
	Resize(ShaftModel, ShaftPostCount, [this](int32) { return PartMesh.Get(); });

	// The shaft's footprint at each stop, in the navmesh as a hole (a part of the lift made as the pads are, its mesh before it is registered)
	while (ShaftBlocks.Num() > Stops) {
		if (UStaticMeshComponent* Extra{ ShaftBlocks.Pop() }) Extra->DestroyComponent();
	}
	while (ShaftBlocks.Num() < Stops) {
		UStaticMeshComponent* Block{ NewObject<UStaticMeshComponent>(this, MakeUniqueObjectName(this, UStaticMeshComponent::StaticClass(), TEXT("ShaftBlock"))) };
		Block->SetUsingAbsoluteLocation(true);
		Block->SetUsingAbsoluteRotation(true);
		Block->SetUsingAbsoluteScale(true);
		Block->SetMobility(EComponentMobility::Movable);
		Block->SetStaticMesh(PartMesh);
		Block->SetVisibility(false);
		Block->SetHiddenInGame(true);
		Block->SetCollisionResponseToAllChannels(ECR_Ignore);
		Block->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		// A box standing on the floor is hollow to Recast: it would leave a navmesh island inside (the same as any box-built geometry)
		Block->bFillCollisionUnderneathForNavmesh = true;
		Block->SetupAttachment(GetRootComponent());
		AddInstanceComponent(Block);
		Block->RegisterComponent();
		ShaftBlocks.Add(Block);
	}
	if (bSame) return;

	// New parts: their colours, and the lit ones' materials kept to change (up arrow, down arrow, call button of each stop)
	StopLights.Reset();
	for (int32 Stop{}; Stop < Stops; ++Stop) {
		for (int32 Part{}; Part < StopPartCount; ++Part) {
			UMaterialInstanceDynamic* Material{ Tint(*StopModel[Stop * StopPartCount + Part], StopColour(Part)) };
			if (Part == StopArrowUp || Part == StopArrowDown || Part == StopCallButton) StopLights.Add(Material);
		}
	}
	for (UStaticMeshComponent* Post : ShaftModel) Tint(*Post, DarkColour);
	// Everything lit is drawn again
	ModelStop = -1;
	ModelDirection = -2;
	ModelCalls = ~0u;
	ModelDoors = -1.f;
}

void ACrowdLift::FitModel() {
	if (CabinModel.Num() != CabinPartCount || !PartMesh || StopModel.Num() != StopCount * StopPartCount) return;
	if (!bModelTinted) {
		for (int32 Part{}; Part < CabinPartCount; ++Part) Tint(*CabinModel[Part], CabinColour(Part));
		bModelTinted = true;
	}
	const FVector2D Size{ GetCabinSize() };
	const double Height{ double(UCrowdLaneSettings::Get().Lift.CabinHeightCm) };
	const FQuat Rotation{ FRotator(0., GetActorRotation().Yaw, 0.).Quaternion() };
	const FModelFrame Frame{ FVector(GetActorLocation().X, GetActorLocation().Y, 0.), Rotation, Rotation.GetForwardVector(), Rotation.GetRightVector(),
		Size.X, Size.Y, Height, FMath::Min(Height - CeilingSlab - 2., DoorHeightMax) };
	const double FloorZ{ GetCabinFloorZ() };
	const float Doors{ FMath::Max(ModelDoors, 0.f) };
	// The cabin's doors open at the end the stop it is at opens on; a stop that opens at the back has its landing seen from the back
	const bool bRearHere{ HasRearDoor(ModelStop) };
	FitCabin(Frame, CabinModel, PartMesh, FloorZ, bRearHere ? 0.f : Doors, bRearHere ? Doors : 0.f);
	const FModelFrame RearFrame{ Reversed(Frame) };
	for (int32 Stop{}; Stop < StopCount; ++Stop) FitLanding(HasRearDoor(Stop) ? RearFrame : Frame, StopModel, Stop, PartMesh, ConeMesh, GetStopFloor(Stop).Z, Stop == ModelStop ? Doors : 0.f);
	// With doors at the back too the back is doors, not a wall
	if (CabinModel.IsValidIndex(CabBack)) CabinModel[CabBack]->SetVisibility(RearDoorStops == 0);
	if (CabinModel.IsValidIndex(CabRailBack)) CabinModel[CabRailBack]->SetVisibility(RearDoorStops == 0);
	FitShaft(Frame, ShaftModel, PartMesh, GetStopFloor(0).Z, GetStopFloor(StopCount - 1).Z - GetStopFloor(0).Z + Height);
	for (int32 Stop{}; Stop < ShaftBlocks.Num(); ++Stop) Place(*ShaftBlocks[Stop], PartMesh, Frame, 0., 0., GetStopFloor(Stop).Z + Height * 0.5, FVector(Size.X, Size.Y, Height));
	ModelFloor = FloorZ;
}

void ACrowdLift::AnimateModel() {
	if (CabinModel.Num() != CabinPartCount || !PartMesh || StopModel.Num() != StopCount * StopPartCount) return;
	// What the cabin is doing: where it is, how open its doors are, which way it goes and where it is called
	const UCrowdLaneSettings& Settings{ UCrowdLaneSettings::Get() };
	double FloorZ{ GetStopFloor(0).Z };
	float Doors{ 0.f };
	int32 Stop{ 0 }, Direction{ 0 };
	uint32 Calls{ 0 };
	if (LiftId != INDEX_NONE) {
		if (const UCrowdLiftSubsystem* Lifts{ GetWorld()->GetSubsystem<UCrowdLiftSubsystem>() }) {
			if (const CrowdLift::FCabin* State{ Lifts->GetCabin(LiftId) }) {
				FloorZ = double(State->HeightCm);
				Stop = State->Stop;
				Doors = CrowdLiftModel::DoorOpenFraction(State->Phase, State->PhaseSeconds, Settings.Lift.DoorOpenSeconds, Settings.Lift.DoorCloseSeconds);
				Direction = State->Phase == CrowdLift::EPhase::Idle ? 0 : State->Direction;
				for (int32 Index{}; Index < State->Calls.Num() && Index < 32; ++Index) Calls |= State->Calls[Index] ? (1u << Index) : 0u;
			}
		}
	}
	const bool bFloor{ !FMath::IsNearlyEqual(FloorZ, ModelFloor, 0.05) };
	const bool bDoors{ !FMath::IsNearlyEqual(Doors, ModelDoors, 0.002f) || Stop != ModelStop };
	if (bFloor || bDoors) {
		const FVector2D Size{ GetCabinSize() };
		const double Height{ double(Settings.Lift.CabinHeightCm) };
		const FQuat Rotation{ FRotator(0., GetActorRotation().Yaw, 0.).Quaternion() };
		const FModelFrame Frame{ FVector(GetActorLocation().X, GetActorLocation().Y, 0.), Rotation, Rotation.GetForwardVector(), Rotation.GetRightVector(),
			Size.X, Size.Y, Height, FMath::Min(Height - CeilingSlab - 2., DoorHeightMax) };
		const bool bRearHere{ HasRearDoor(Stop) };
		const float FrontOpen{ bRearHere ? 0.f : Doors }, RearOpen{ bRearHere ? Doors : 0.f };
		if (bFloor) FitCabin(Frame, CabinModel, PartMesh, FloorZ, FrontOpen, RearOpen);
		else FitCabinDoors(Frame, CabinModel, PartMesh, FloorZ, FrontOpen, RearOpen);
		// The landing doors of the stop it was at (shut now) and of the one it is at, each seen from the end its door is at
		const FModelFrame RearFrame{ Reversed(Frame) };
		if (bDoors) {
			if (StopModel.Num() >= (ModelStop + 1) * StopPartCount && ModelStop >= 0) FitLandingDoors(HasRearDoor(ModelStop) ? RearFrame : Frame, StopModel, ModelStop, PartMesh, GetStopFloor(ModelStop).Z, 0.f);
			if (Stop < StopCount) FitLandingDoors(HasRearDoor(Stop) ? RearFrame : Frame, StopModel, Stop, PartMesh, GetStopFloor(Stop).Z, Doors);
		}
		ModelFloor = FloorZ;
		ModelDoors = Doors;
		ModelStop = Stop;
	}
	// The arrows light for the way it goes (none while it rests), the call button while the stop is called
	if (Direction != ModelDirection) {
		ModelDirection = Direction;
		for (int32 Index{}; Index < StopLights.Num(); Index += 3) {
			if (StopLights[Index]) StopLights[Index]->SetVectorParameterValue(TEXT("Color"), Direction > 0 ? AmberOn : AmberOff);
			if (StopLights[Index + 1]) StopLights[Index + 1]->SetVectorParameterValue(TEXT("Color"), Direction < 0 ? AmberOn : AmberOff);
		}
	}
	if (Calls != ModelCalls) {
		ModelCalls = Calls;
		for (int32 Index{}; Index < StopLights.Num() / 3; ++Index) {
			if (StopLights[Index * 3 + 2]) StopLights[Index * 3 + 2]->SetVectorParameterValue(TEXT("Color"), Index < 32 && (Calls & (1u << Index)) ? AmberOn : AmberOff);
		}
	}
}
