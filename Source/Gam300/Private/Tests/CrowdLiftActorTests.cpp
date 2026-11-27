// Automation tests for the lift object (ACrowdLift) and UCrowdLiftSubsystem: what it registers, how the cabin moves, and that its lobbies are
// joined by a navmesh link a path search follows

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "CrowdLaneSettings.h"
#include "CrowdLiftActor.h"
#include "CrowdLiftSubsystem.h"
#include "LayoutEditorSystem.h"
#include "NavLinkComponent.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "RuntimeNavigationSubsystem.h"

namespace {
	// The cabin mesh's world height (its floor), as drawn
	double CabinFloor(ACrowdLift& Lift) {
		TInlineComponentArray<UStaticMeshComponent*> Meshes(&Lift);
		for (UStaticMeshComponent* Mesh : Meshes) {
			if (Mesh->GetName() == TEXT("Cabin")) return Mesh->Bounds.Origin.Z - Mesh->Bounds.BoxExtent.Z;
		}
		return -1e9;
	}
}

// The subsystem: lifts come and go, their cabins move when asked, nothing moves for nobody
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftSubsystem, "CrowdCrush.Lift.Subsystem", CC_TEST_FLAGS)
bool FCrowdCrushLiftSubsystem::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts)) return false;
	TestEqual(TEXT("No lifts at first"), Lifts->GetNumLifts(), 0);

	FCrowdLiftSetup Setup;
	Setup.StopHeightsCm = { 20.f, 470.f };
	Setup.Lobbies = { FVector(200., 0., 20.), FVector(200., 0., 470.) };
	Setup.SpeedCmPerSecond = 100.f;
	Setup.Capacity = 12;
	const int32 Id = Lifts->AddLift(Setup);
	TestEqual(TEXT("One lift"), Lifts->GetNumLifts(), 1);
	const CrowdLift::FCabin* Cabin = Lifts->GetCabin(Id);
	if (!TestNotNull(TEXT("Its cabin"), Cabin)) return false;
	TestEqual(TEXT("The cabin starts at the first stop's height"), Cabin->HeightCm, 20.f);

	// Nobody wants it: it stays put, however long
	for (int32 i{}; i < 100; ++i) Lifts->Tick(0.1f);
	TestEqual(TEXT("Nobody called: still there"), Lifts->GetCabin(Id)->HeightCm, 20.f);

	TestTrue(TEXT("Called from the top"), Lifts->Call(Id, 1));
	TestFalse(TEXT("A call at a stop it doesn't have"), Lifts->Call(Id, 5));
	TestFalse(TEXT("A call to a lift that isn't there"), Lifts->Call(99, 0));
	for (int32 i{}; i < 40; ++i) Lifts->Tick(0.1f);
	const float Partway{ Lifts->GetCabin(Id)->HeightCm };
	TestTrue(*FString::Printf(TEXT("Four seconds on it is on its way up (%.0f cm)"), Partway), Partway > 20.f && Partway < 470.f);
	for (int32 i{}; i < 120; ++i) Lifts->Tick(0.1f);
	TestEqual(TEXT("... and arrives at the top"), Lifts->GetCabin(Id)->HeightCm, 470.f);

	CrowdLift::FView View;
	TestTrue(TEXT("What an agent sees of it"), Lifts->GetView(Id, View));
	TestTrue(TEXT("... its floors, its capacity and that it is in service"), View.NumStops() == 2 && View.Capacity == 12 && View.bInService);

	// A new setup with the same floors leaves the cabin where it is; other floors put it back
	Setup.Capacity = 6;
	Lifts->UpdateLift(Id, Setup);
	TestEqual(TEXT("A new capacity doesn't move the cabin"), Lifts->GetCabin(Id)->HeightCm, 470.f);
	Setup.StopHeightsCm = { 20.f, 920.f };
	Lifts->UpdateLift(Id, Setup);
	TestEqual(TEXT("Other floors put it back at the first"), Lifts->GetCabin(Id)->HeightCm, 20.f);

	Lifts->RemoveLift(Id);
	TestEqual(TEXT("A removed lift is gone"), Lifts->GetNumLifts(), 0);
	TestNull(TEXT("... its cabin too"), Lifts->GetCabin(Id));
	return true;
}

// The lift object in a layout: it registers, holds what its size says, its cabin is drawn where the subsystem has it, and a path search
// goes up through its link
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftObject, "CrowdCrush.Lift.Object", CC_TEST_FLAGS)
bool FCrowdCrushLiftObject::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode);
	});
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdLiftSubsystem* Lifts = World->GetSubsystem<UCrowdLiftSubsystem>();
	if (!TestNotNull(TEXT("Layout editor"), Layout) || !TestNotNull(TEXT("Lift subsystem"), Lifts)) return false;
	AActor* Floor = Layout->SpawnObject(Layout->FindObjectType(TEXT("Floor")), FVector(0, 0, 0), 0.f);
	if (!TestNotNull(TEXT("Floor placed"), Floor)) return false;
	Floor->SetActorScale3D(FVector(4., 3., 0.4));
	FVector Origin, Extent;
	Floor->GetActorBounds(true, Origin, Extent);
	const double Top{ Origin.Z + Extent.Z };

	// The upper floor, flush against the lobby pad (the pad stands at X 100..300, 4.5 m up): in a real layout the pad is the edge of a floor
	// like this one, not an island, and a 2 m island is too small for the navmesh to keep reliably
	AActor* UpperFloor = Layout->SpawnObject(Layout->FindObjectType(TEXT("Floor")), FVector(2300., 0., 450.), 0.f);
	if (!TestNotNull(TEXT("Upper floor placed"), UpperFloor)) return false;
	UpperFloor->SetActorScale3D(FVector(4., 3., 0.4));

	const int32 LiftType = Layout->FindObjectType(TEXT("Lift"));
	if (!TestTrue(TEXT("The layout editor has a Lift type"), LiftType != INDEX_NONE)) return false;
	ACrowdLift* Lift = Cast<ACrowdLift>(Layout->SpawnObject(LiftType, FVector(0., 0., Top), 0.f));
	if (!TestNotNull(TEXT("A lift placed"), Lift)) return false;
	TestTrue(TEXT("It has registered with the subsystem"), Lift->GetLiftId() != INDEX_NONE && Lifts->GetNumLifts() == 1);
	TestTrue(TEXT("It is accessible"), Lift->IsAccessible());
	Lift->SetStops(3, 4.5f);
	TestEqual(TEXT("Three stops"), Lift->StopCount, 3);

	// What its size says: 2 m by 2 m at 3 people per square metre
	TestEqual(TEXT("A 2 m by 2 m cabin holds 12"), Lift->GetCapacity(), 12);
	Lift->SetActorScale3D(FVector(1., 1., 1.));
	TestEqual(TEXT("1 m by 1 m holds 3"), Lift->GetCapacity(), 3);
	Lift->SetActorScale3D(FVector(2., 2., 1.));
	Lift->SetStops(2, 4.5f);

	// The lobbies: in front of the door (+X), at each stop's height
	const double ExpectedX{ 100. + double(UCrowdLaneSettings::Get().Lift.LobbyDepthCm) * 0.5 };
	TestTrue(TEXT("The first lobby is in front of the door, on the floor"), Lift->GetLobbyLocation(0).Equals(FVector(ExpectedX, 0., Top), 0.5));
	TestTrue(TEXT("The second is straight above it, 4.5 m up"), Lift->GetLobbyLocation(1).Equals(FVector(ExpectedX, 0., Top + 450.), 0.5));
	CrowdLift::FView View;
	TestTrue(TEXT("The subsystem has been told its floors"), Lifts->GetView(Lift->GetLiftId(), View) && View.NumStops() == 2 && FMath::IsNearlyEqual(View.StopHeightsCm[1], float(Top + 450.), 0.5f));

	// The cabin is drawn at the subsystem's height: called up, it rises
	TestTrue(TEXT("The cabin is drawn at the first floor"), FMath::IsNearlyEqual(CabinFloor(*Lift), Top, 1.));
	Lifts->Call(Lift->GetLiftId(), 1);
	for (int32 i{}; i < 150; ++i) {
		Lifts->Tick(0.1f);
		Lift->Tick(0.1f);
	}
	TestTrue(*FString::Printf(TEXT("Called to the top: the cabin is drawn there (%.1f)"), CabinFloor(*Lift)), FMath::IsNearlyEqual(CabinFloor(*Lift), Top + 450., 1.));

	// The navmesh: the lower floor, the upper lobby's pad, and a link between the lobbies
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	URuntimeNavigationSubsystem* RuntimeNavigation = World->GetSubsystem<URuntimeNavigationSubsystem>();
	if (!TestNotNull(TEXT("Navigation"), NavSys) || !TestNotNull(TEXT("Runtime navigation"), RuntimeNavigation)) return false;
	for (int32 Frame{}; Frame < 3000; ++Frame) {
		RuntimeNavigation->Tick(0.05f);
		NavSys->Tick(0.05f);
		if (Frame > 40 && NavSys->GetDefaultNavDataInstance() && !NavSys->IsNavigationBuildInProgress()) break;
		FPlatformProcess::Sleep(0.005f);
	}
	for (int32 Frame{}; Frame < 200; ++Frame) { NavSys->Tick(0.05f); FPlatformProcess::Sleep(0.005f); }
	ANavigationData* Data = NavSys->GetDefaultNavDataInstance();
	if (!TestNotNull(TEXT("Navmesh built"), Data)) return false;
	// The navmesh is made on other threads: wait (up to 20 s) until the upper lobby's pad has some, not just until the first build is over
	const FVector PadCentre(ExpectedX, 0., Top + 450.);
	for (int32 Frame{}; Frame < 4000; ++Frame) {
		FNavLocation OnPad;
		if (NavSys->ProjectPointToNavigation(PadCentre, OnPad, FVector(150., 150., 40.), Data)) break;
		NavSys->Tick(0.05f);
		FPlatformProcess::Sleep(0.005f);
	}
	const FVector Below(-1000., 0., Top);
	const FVector Pad(1500., 0., Top + 450.);
	const FPathFindingResult Up = NavSys->FindPathSync(FPathFindingQuery(nullptr, *Data, Below, Pad));
	TestTrue(TEXT("From the lower floor to the upper floor: a complete path (up through the lift's link)"), Up.IsSuccessful() && !Up.IsPartial());
	int32 LinkStarts{};
	if (Up.Path.IsValid()) {
		for (const FNavPathPoint& Point : Up.Path->GetPathPoints()) LinkStarts += (Point.Flags & 4) ? 1 : 0;
	}
	TestEqual(TEXT("... crossing one link"), LinkStarts, 1);
	const FPathFindingResult Down = NavSys->FindPathSync(FPathFindingQuery(nullptr, *Data, Pad, Below));
	TestTrue(TEXT("... and back down"), Down.IsSuccessful() && !Down.IsPartial());
	// The floor below the pad is still there (the pad does not fill underneath)
	const FPathFindingResult Under = NavSys->FindPathSync(FPathFindingQuery(nullptr, *Data, FVector(ExpectedX - 50., -400., Top), FVector(ExpectedX + 50., 400., Top)));
	TestTrue(TEXT("The floor under the upper lobby's pad still has navmesh"), Under.IsSuccessful() && !Under.IsPartial());

	// Taken away, it leaves the subsystem
	Lift->Destroy();
	TestEqual(TEXT("A destroyed lift is out of the subsystem"), Lifts->GetNumLifts(), 0);
	return true;
}

// The lift's parts as its floors change and as it is moved: pads don't clash when the floor count goes down and up, and its links are not
// made again on every frame of a drag, only once it has stood still
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftLinks, "CrowdCrush.Lift.Links", CC_TEST_FLAGS)
bool FCrowdCrushLiftLinks::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	if (!TestNotNull(TEXT("Layout editor"), Layout)) return false;
	ACrowdLift* Lift = Cast<ACrowdLift>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Lift")), FVector(0., 0., 20.), 0.f));
	if (!TestNotNull(TEXT("A lift placed"), Lift)) return false;

	const auto PadCount = [&] {
		int32 Pads{};
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Lift);
		for (const UStaticMeshComponent* Mesh : Meshes) Pads += Mesh->GetName().StartsWith(TEXT("Pad")) ? 1 : 0;
		return Pads;
	};
	// Typing a floor count in the panel sets it on every keystroke: down and up again must not ask for a name a destroyed pad still has
	Lift->SetStops(3, 4.5f);
	TestEqual(TEXT("Three floors: two pads"), PadCount(), 2);
	Lift->SetStops(2, 4.5f);
	TestEqual(TEXT("Two floors: one"), PadCount(), 1);
	Lift->SetStops(4, 4.5f);
	TestEqual(TEXT("Four floors: three"), PadCount(), 3);
	TSet<FName> Names;
	TInlineComponentArray<UStaticMeshComponent*> Meshes(Lift);
	for (const UStaticMeshComponent* Mesh : Meshes) Names.Add(Mesh->GetFName());
	TestEqual(TEXT("Every part has a name of its own"), Names.Num(), Meshes.Num());

	// The links: one for each pair of the four floors, at the lower lobby of each
	const auto LinkLocations = [&] {
		TArray<FVector> Locations;
		for (TObjectIterator<UNavLinkComponent> It; It; ++It) {
			const AActor* Owner = It->GetOwner();
			if (IsValid(*It) && Owner && IsValid(Owner) && !Owner->IsActorBeingDestroyed() && It->GetWorld() == World) Locations.Add(It->GetComponentLocation());
		}
		return Locations;
	};
	const auto CountActors = [&] {
		int32 Count{};
		for (TActorIterator<AActor> It(World); It; ++It) ++Count;
		return Count;
	};
	for (int32 i{}; i < 6; ++i) Lift->Tick(0.1f);
	TestEqual(TEXT("Four floors: a link for each of the six pairs"), LinkLocations().Num(), 6);

	// Dragging it: no actors come or go while it moves
	const int32 Before = CountActors();
	bool bSteady{ true };
	for (int32 i{}; i < 30; ++i) {
		Lift->SetActorLocation(Lift->GetActorLocation() + FVector(5., 0., 0.));
		Lift->Tick(0.016f);
		bSteady &= CountActors() == Before;
	}
	TestTrue(TEXT("While it is dragged its link actors are not made again"), bSteady);
	// ... and once it has stood still the links are where its lobbies now are
	Lift->Tick(0.5f);
	const TArray<FVector> Links = LinkLocations();
	TestEqual(TEXT("Still six links"), Links.Num(), 6);
	bool bAtLobbies{ true };
	for (int32 Stop{}; Stop < 3; ++Stop) {
		const FVector Lobby = Lift->GetLobbyLocation(Stop);
		bAtLobbies &= Links.ContainsByPredicate([&](const FVector& Location) { return Location.Equals(Lobby, 0.5); });
	}
	TestTrue(TEXT("Each lower lobby has its links at its new place"), bAtLobbies);

	// Taken away it leaves none behind
	Lift->Destroy();
	TestEqual(TEXT("A destroyed lift leaves no link actors"), LinkLocations().Num(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
