// Automation tests for what a lift looks like: the door rules (how far open, where each panel is) and the object's model, built for a lift to be told at a
// glance: its parts, that nothing in it is solid or in the navmesh, and that the doors open and shut with the cabin

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "CrowdLaneSettings.h"
#include "CrowdLiftActor.h"
#include "CrowdLiftModel.h"
#include "CrowdLiftSubsystem.h"
#include "LayoutEditorSystem.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "NavigationSystem.h"

// How far open the doors are in each phase, and where the panels are
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftModelDoors, "CrowdCrush.Lift.ModelDoors", CC_TEST_FLAGS)
bool FCrowdCrushLiftModelDoors::RunTest(const FString& Parameters) {
	using CrowdLift::EPhase;
	TestEqual(TEXT("Idle: shut"), CrowdLiftModel::DoorOpenFraction(EPhase::Idle, 0.f, 1.5f, 1.5f), 0.f);
	TestEqual(TEXT("Travelling: shut"), CrowdLiftModel::DoorOpenFraction(EPhase::Travelling, 4.f, 1.5f, 1.5f), 0.f);
	TestEqual(TEXT("Opening, just started: still shut"), CrowdLiftModel::DoorOpenFraction(EPhase::DoorsOpening, 0.f, 1.5f, 1.5f), 0.f);
	TestTrue(TEXT("Opening, halfway: half open"), FMath::IsNearlyEqual(CrowdLiftModel::DoorOpenFraction(EPhase::DoorsOpening, 0.75f, 1.5f, 1.5f), 0.5f));
	TestEqual(TEXT("Open: open, however long"), CrowdLiftModel::DoorOpenFraction(EPhase::DoorsOpen, 9.f, 1.5f, 1.5f), 1.f);
	TestTrue(TEXT("Closing, halfway: half open"), FMath::IsNearlyEqual(CrowdLiftModel::DoorOpenFraction(EPhase::DoorsClosing, 0.75f, 1.5f, 1.5f), 0.5f));
	TestEqual(TEXT("Closing, done: shut"), CrowdLiftModel::DoorOpenFraction(EPhase::DoorsClosing, 1.5f, 1.5f, 1.5f), 0.f);
	TestEqual(TEXT("A phase longer than its time never goes past open"), CrowdLiftModel::DoorOpenFraction(EPhase::DoorsOpening, 9.f, 1.5f, 1.5f), 1.f);

	// Shut: two panels meeting in the middle, each half the opening
	const CrowdLiftModel::FDoorPanel ShutL{ CrowdLiftModel::DoorPanel(0.f, 100.f, -1) }, ShutR{ CrowdLiftModel::DoorPanel(0.f, 100.f, 1) };
	TestTrue(TEXT("Shut: each panel is half the opening"), FMath::IsNearlyEqual(ShutL.Width, 50.f) && FMath::IsNearlyEqual(ShutR.Width, 50.f));
	TestTrue(TEXT("... and they meet in the middle"), FMath::IsNearlyEqual(ShutL.CentreY + ShutL.Width * 0.5f, ShutR.CentreY - ShutR.Width * 0.5f) && ShutL.CentreY < 0.f && ShutR.CentreY > 0.f);
	// Open: slid into the sides, never outside the opening
	const CrowdLiftModel::FDoorPanel OpenL{ CrowdLiftModel::DoorPanel(1.f, 100.f, -1) }, OpenR{ CrowdLiftModel::DoorPanel(1.f, 100.f, 1) };
	TestTrue(TEXT("Open: each panel is a narrow stack at its own edge"), OpenL.Width < 12.f && FMath::IsNearlyEqual(OpenL.CentreY - OpenL.Width * 0.5f, -50.f, 0.01f)
		&& FMath::IsNearlyEqual(OpenR.CentreY + OpenR.Width * 0.5f, 50.f, 0.01f));
	TestTrue(TEXT("Halfway: between the two"), CrowdLiftModel::DoorPanel(0.5f, 100.f, 1).Width < ShutR.Width && CrowdLiftModel::DoorPanel(0.5f, 100.f, 1).Width > OpenR.Width);
	return true;
}

// The object: a model of parts nobody can bump into and the navmesh never sees, whose doors open and shut with the cabin
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftModelObject, "CrowdCrush.Lift.ModelObject", CC_TEST_FLAGS)
bool FCrowdCrushLiftModelObject::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode);
	});
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdLiftSubsystem* Lifts = World->GetSubsystem<UCrowdLiftSubsystem>();
	if (!TestNotNull(TEXT("Layout editor"), Layout) || !TestNotNull(TEXT("Lift subsystem"), Lifts)) return false;
	ACrowdLift* Lift = Cast<ACrowdLift>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Lift")), FVector(0., 0., 0.), 0.f));
	if (!TestNotNull(TEXT("A lift placed"), Lift)) return false;
	Lift->SetStops(2, 4.5f);

	TArray<UStaticMeshComponent*> Cabin, Landing;
	TInlineComponentArray<UStaticMeshComponent*> Meshes(Lift);
	for (UStaticMeshComponent* Mesh : Meshes) {
		const FString Name{ Mesh->GetName() };
		if (Name.StartsWith(TEXT("CabinPart"))) Cabin.Add(Mesh);
		if (Name.StartsWith(TEXT("Model"))) Landing.Add(Mesh);
	}
	const UStaticMeshComponent* CabinDoorL{ Lift->GetCabinDoor() };
	const UStaticMeshComponent* LowerDoorL{ Lift->GetLandingDoor(0) };
	const UStaticMeshComponent* UpperDoorL{ Lift->GetLandingDoor(1) };
	TestEqual(TEXT("The cabin's parts"), Cabin.Num(), int32(ACrowdLift::CabinPartCount));
	TestEqual(TEXT("A stop's parts for each of two stops, and the shaft's posts"), Landing.Num(), 2 * int32(ACrowdLift::StopPartCount) + int32(ACrowdLift::ShaftPostCount));
	if (!TestTrue(TEXT("The doors were found"), CabinDoorL && LowerDoorL && UpperDoorL)) return false;

	// Seen only: nothing to bump into, nothing for the navmesh
	bool bVisualOnly{ true };
	for (const UStaticMeshComponent* Part : Cabin) bVisualOnly &= Part->GetCollisionEnabled() == ECollisionEnabled::NoCollision && !Part->IsNavigationRelevant();
	for (const UStaticMeshComponent* Part : Landing) bVisualOnly &= Part->GetCollisionEnabled() == ECollisionEnabled::NoCollision && !Part->IsNavigationRelevant();
	TestTrue(TEXT("No part of the model is solid or in the navmesh"), bVisualOnly);

	// Shut at rest: the doors are wide panels. Called, they open (the cabin's and the landing's at the stop it is at) and shut again
	const auto Width = [](const UStaticMeshComponent* Door) { return Door->GetComponentScale().Y * Door->GetStaticMesh()->GetBounds().BoxExtent.Y * 2.; };
	const double Shut{ Width(CabinDoorL) };
	TestTrue(TEXT("At rest the doors are shut: wide panels"), Shut > 50. && FMath::IsNearlyEqual(Width(LowerDoorL), Width(UpperDoorL), 1.));
	const int32 Id = Lift->GetLiftId();
	Lifts->Call(Id, 0);
	double Narrowest{ Shut }, LowerNarrowest{ Shut }, UpperNarrowest{ Shut };
	bool bWasOpen{ false }, bShutAgain{ false };
	for (int32 i{}; i < 400 && !bShutAgain; ++i) {
		Lifts->Tick(0.05f);
		Lift->Tick(0.05f);
		Narrowest = FMath::Min(Narrowest, Width(CabinDoorL));
		LowerNarrowest = FMath::Min(LowerNarrowest, Width(LowerDoorL));
		UpperNarrowest = FMath::Min(UpperNarrowest, Width(UpperDoorL));
		bWasOpen |= Lifts->GetCabin(Id)->AreDoorsOpen();
		bShutAgain = bWasOpen && Lifts->GetCabin(Id)->Phase == CrowdLift::EPhase::Idle;
	}
	TestTrue(TEXT("The cabin's doors opened"), Narrowest < 15.);
	TestTrue(TEXT("The landing doors opened at the stop the cabin was at"), LowerNarrowest < 15.);
	TestTrue(TEXT("The landing doors at the other stop stayed shut"), UpperNarrowest > 50.);
	Lift->Tick(0.05f);
	TestTrue(TEXT("They shut again"), bShutAgain && Width(CabinDoorL) > 50. && Width(LowerDoorL) > 50.);
	return true;
}

// A floor whose door is at the back: its lobby is on the other side of the cabin, the way in from it is the other way, the cabin's back is doors not a wall,
// and those queued there stand on that side
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRearDoor, "CrowdCrush.Lift.RearDoor", CC_TEST_FLAGS)
bool FCrowdCrushLiftRearDoor::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode);
	});
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdLiftSubsystem* Lifts = World->GetSubsystem<UCrowdLiftSubsystem>();
	if (!TestNotNull(TEXT("Layout editor"), Layout) || !TestNotNull(TEXT("Lift subsystem"), Lifts)) return false;
	ACrowdLift* Lift = Cast<ACrowdLift>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Lift")), FVector(0., 0., 0.), 0.f));
	if (!TestNotNull(TEXT("A lift placed"), Lift)) return false;
	Lift->SetStops(2, 4.5f);
	const int32 Id = Lift->GetLiftId();
	const double Depth{ double(UCrowdLaneSettings::Get().Lift.LobbyDepthCm) };

	// Both floors at the front: the lobbies are one above the other, on the +X side
	TestTrue(TEXT("All doors at the front: both lobbies on the +X side"), Lift->GetLobbyLocation(0).X > 100. && Lift->GetLobbyLocation(1).X > 100.);
	TestFalse(TEXT("... no door at the back"), Lift->HasRearDoor(0) || Lift->HasRearDoor(1));

	// The upper floor's door at the back
	Lift->SetRearDoor(1, true);
	TestTrue(TEXT("The upper floor's door is at the back"), Lift->HasRearDoor(1) && !Lift->HasRearDoor(0) && Lift->RearDoorStops == 2);
	TestTrue(TEXT("Its lobby is on the -X side of the cabin, the first floor's still on the +X side"),
		FMath::IsNearlyEqual(Lift->GetLobbyLocation(1).X, -(100. + Depth * 0.5), 0.5) && FMath::IsNearlyEqual(Lift->GetLobbyLocation(0).X, 100. + Depth * 0.5, 0.5));
	const FCrowdLiftSetup* Setup = Lifts->GetSetup(Id);
	if (!TestNotNull(TEXT("The subsystem has the lift"), Setup)) return false;
	TestTrue(TEXT("The subsystem knows which floor opens at the back, and the way in from each lobby"),
		Setup->RearDoorStops == 2 && Setup->InwardAt(0).Equals(FVector(-1., 0., 0.)) && Setup->InwardAt(1).Equals(FVector(1., 0., 0.)));
	TestTrue(TEXT("Its lobbies are where the object has them"), Setup->Lobbies[1].Equals(Lift->GetLobbyLocation(1), 0.5));

	// The back of the cabin is doors, not a wall
	bool bBackWallHidden{ false };
	TInlineComponentArray<UStaticMeshComponent*> Meshes(Lift);
	for (UStaticMeshComponent* Mesh : Meshes) {
		if (Mesh->GetName() == TEXT("CabinPart3")) bBackWallHidden = !Mesh->IsVisible();
	}
	TestTrue(TEXT("With a door at the back the cabin's back wall is not drawn"), bBackWallHidden);

	// Those waiting at the upper floor stand on its side, in order
	UMassEntitySubsystem* Mass = World->GetSubsystem<UMassEntitySubsystem>();
	FMassEntityManager& Entities = Mass->GetMutableEntityManager();
	const FMassArchetypeHandle Archetype = Entities.CreateArchetype(TArray<const UScriptStruct*>{ FTransformFragment::StaticStruct() });
	const FMassEntityHandle A = Entities.CreateEntity(Archetype), B = Entities.CreateEntity(Archetype);
	FCrowdQueueSpot Spot;
	FCrowdQueueAsk Ask;
	Ask.PersonalSpace = 30.f;
	Ask.Speed = 100.f;
	Ask.Along = -100.;
	Ask.Seed = 1;
	Lifts->AskToBoard(Id, 1, A, Ask, Spot);
	Ask.Seed = 2;
	Ask.Along = -300.;
	Lifts->AskToBoard(Id, 1, B, Ask, Spot);
	FVector PlaceA, PlaceB, Inward;
	if (TestTrue(TEXT("Both queued at the upper floor"), Lifts->GetQueuePlace(Id, 1, A, PlaceA, Inward) && Lifts->GetQueuePlace(Id, 1, B, PlaceB, Inward))) {
		TestTrue(TEXT("They stand out from the upper lobby on the back side (the way in is +X, so they are at smaller X than the lobby)"),
			Inward.Equals(FVector(1., 0., 0.)) && PlaceA.X < Lift->GetLobbyLocation(1).X + 1. && PlaceB.X < Lift->GetLobbyLocation(1).X + 1. && PlaceA.X < -100. && PlaceB.X < -100.);
	}

	// Turned back: the lobby is where it was
	Lift->SetRearDoor(1, false);
	TestTrue(TEXT("Back at the front: the lobby is on the +X side again"), Lift->GetLobbyLocation(1).X > 100. && Lift->RearDoorStops == 0);
	return true;
}

#endif
