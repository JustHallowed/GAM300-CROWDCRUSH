// Automation tests for the navmesh refinement's allow zones (slopes the max slope never blocks). Finding and fitting the
// slope regions on a real navmesh, and forgetting the ones an allow zone leaves, are not covered here

#if WITH_DEV_AUTOMATION_TESTS

#include "CrowdCrushTestHelpers.h"
#include "CrowdEscalator.h"
#include "CrowdLaneSettings.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "NavBlockRegion.h"
#include "NavRefinementSubsystem.h"

namespace {
	FNavBlockBox MakeBox(const FVector& Centre, const FVector& HalfExtent, float YawDegrees = 0.f) {
		FNavBlockBox Box;
		Box.Transform = FTransform(FRotator(0., YawDegrees, 0.), Centre);
		Box.HalfExtent = HalfExtent;
		return Box;
	}

	/** A region of 50 cm boxes along X, one centred on each of the given X positions */
	FNavBlockRegion MakeRegion(std::initializer_list<double> CentresX) {
		FNavBlockRegion Region;
		Region.AngleDegrees = 60.f;
		for (const double X : CentresX) Region.Boxes.Add(MakeBox(FVector(X, 0., 0.), FVector(25.)));
		return Region;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushNavRefinementAllowRule, "CrowdCrush.NavRefinement.AllowRule", CC_TEST_FLAGS)
bool FCrowdCrushNavRefinementAllowRule::RunTest(const FString& Parameters) {
	// A region in an allow zone never blocks in Auto; the user's own choice still wins
	FNavBlockRegion Region = MakeRegion({ 0. });
	TestTrue(TEXT("Steeper than the cap: blocks"), Region.ShouldBlock(45.f));
	Region.bInAllowZone = true;
	TestFalse(TEXT("In an allow zone: doesn't"), Region.ShouldBlock(45.f));
	Region.Mode = ENavBlockMode::ForceBlock;
	TestTrue(TEXT("Forced: blocks all the same"), Region.ShouldBlock(45.f));

	// At least half of its boxes' centres in the zones (the zone reaches x = 100)
	const TArray<FNavBlockBox> Zones{ MakeBox(FVector::ZeroVector, FVector(100.)) };
	TestFalse(TEXT("No boxes: not in"), FNavBlockRegion().IsAtLeastHalfInZones(Zones));
	TestFalse(TEXT("No zones: not in"), MakeRegion({ 0. }).IsAtLeastHalfInZones({}));
	TestTrue(TEXT("Its one box in"), MakeRegion({ 0. }).IsAtLeastHalfInZones(Zones));
	TestFalse(TEXT("Its one box out"), MakeRegion({ 300. }).IsAtLeastHalfInZones(Zones));
	TestTrue(TEXT("Exactly half in"), MakeRegion({ 0., 300. }).IsAtLeastHalfInZones(Zones));
	TestTrue(TEXT("Two of three in"), MakeRegion({ 0., 50., 300. }).IsAtLeastHalfInZones(Zones));
	TestFalse(TEXT("One of three in"), MakeRegion({ 0., 300., 400. }).IsAtLeastHalfInZones(Zones));
	TestTrue(TEXT("A centre on the zone's face counts"), MakeRegion({ 100. }).IsAtLeastHalfInZones(Zones));
	TestFalse(TEXT("Only touching it (its box reaches in, its centre doesn't)"), MakeRegion({ 110. }).IsAtLeastHalfInZones(Zones));

	// A turned zone is judged in its own frame: (90, 90) is in the world-aligned box, but outside one turned by 45 degrees
	const TArray<FNavBlockBox> Turned{ MakeBox(FVector::ZeroVector, FVector(100.), 45.f) };
	FNavBlockRegion Corner;
	Corner.Boxes.Add(MakeBox(FVector(90., 90., 0.), FVector(25.)));
	TestFalse(TEXT("Outside a turned zone's corner"), Corner.IsAtLeastHalfInZones(Turned));
	TestTrue(TEXT("Inside the same zone unturned"), Corner.IsAtLeastHalfInZones(Zones));

	FVector Middle;
	TestFalse(TEXT("No boxes: no middle"), FNavBlockRegion().GetMiddleLocation(Middle));
	TestTrue(TEXT("The middle box"), MakeRegion({ 0., 100., 200. }).GetMiddleLocation(Middle) && Middle.Equals(FVector(100., 0., 0.)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushNavRefinementAllowZones, "CrowdCrush.NavRefinement.AllowZones", CC_TEST_FLAGS)
bool FCrowdCrushNavRefinementAllowZones::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld;
	UNavRefinementSubsystem* Refinement = TestWorld.World->GetSubsystem<UNavRefinementSubsystem>();
	if (!TestNotNull(TEXT("Refinement subsystem"), Refinement)) return false;
	TestEqual(TEXT("None to start with"), Refinement->GetAllowZoneCount(), 0);

	// A fixed box, by handle
	const FBox Box(FVector(0., 0., 0.), FVector(100., 100., 100.));
	const int32 Handle = Refinement->AddAllowZone(Box);
	TArray<FNavBlockBox> Zones = Refinement->GetAllowZoneBoxes();
	TestTrue(TEXT("The box is listed"), Zones.Num() == 1 && Zones[0].Transform.GetLocation().Equals(Box.GetCenter())
		&& Zones[0].HalfExtent.Equals(Box.GetExtent()));

	// An escalator adds itself in BeginPlay: its parts' box in its own frame, turned with it, grown by the margin
	const float Margin = UCrowdLaneSettings::Get().Belts.SlopeAllowZoneMargin;
	ACrowdEscalator* Escalator = TestWorld.World->SpawnActor<ACrowdEscalator>(FVector(5000., 0., 0.), FRotator(0., 30., 0.));
	if (!TestNotNull(TEXT("Escalator"), Escalator)) return false;
	TestEqual(TEXT("The escalator added itself"), Refinement->GetAllowZoneCount(), 2);
	const auto EscalatorZone = [&]() -> TOptional<FNavBlockBox> {
		for (const FNavBlockBox& Zone : Refinement->GetAllowZoneBoxes()) {
			if (!Zone.Transform.GetLocation().Equals(Box.GetCenter())) return Zone;
		}
		return {};
	};
	const FBox Local = Escalator->CalculateComponentsBoundingBoxInLocalSpace(false);
	const FVector PartsHalf = Local.GetExtent() * Escalator->GetActorScale3D().GetAbs();
	TOptional<FNavBlockBox> Zone = EscalatorZone();
	TestTrue(TEXT("Its zone is its parts and the margin"), Zone && Zone->HalfExtent.Equals(PartsHalf + FVector(Margin), 0.1));
	TestTrue(TEXT("Turned with it"), Zone && FMath::IsNearlyEqual(Zone->Transform.Rotator().Yaw, 30., 0.01));

	// Some of its parts catch up on its next tick, as in a game frame
	Escalator->SetActorLocation(FVector(-5000., 0., 0.));
	Escalator->Tick(0.f);
	Zone = EscalatorZone();
	TestTrue(TEXT("Moved: its zone went with it"), Zone
		&& Zone->Transform.GetLocation().Equals(Escalator->GetActorTransform().TransformPosition(Local.GetCenter()), 0.1)
		&& Zone->HalfExtent.Equals(PartsHalf + FVector(Margin), 0.1));

	// Adding the same actor again changes its margin only
	Refinement->AddAllowZone(Escalator, 0.f);
	Zone = EscalatorZone();
	TestEqual(TEXT("Added twice: still one zone for it"), Refinement->GetAllowZoneCount(), 2);
	TestTrue(TEXT("Its new margin"), Zone && Zone->HalfExtent.Equals(PartsHalf, 0.1));

	// Removed by actor; then destroyed, its EndPlay removes it (a dead entry would still be counted)
	TestTrue(TEXT("Removed by actor"), Refinement->RemoveAllowZone(Escalator));
	TestEqual(TEXT("Its zone went"), Refinement->GetAllowZoneCount(), 1);
	Refinement->AddAllowZone(Escalator, Margin);
	Escalator->Destroy();
	TestEqual(TEXT("Destroyed: its EndPlay removed its zone"), Refinement->GetAllowZoneCount(), 1);

	TestTrue(TEXT("The box removed by its handle"), Refinement->RemoveAllowZone(Handle));
	TestFalse(TEXT("Twice: nothing to remove"), Refinement->RemoveAllowZone(Handle));
	TestEqual(TEXT("None left"), Refinement->GetAllowZoneCount(), 0);
	return true;
}

#endif
