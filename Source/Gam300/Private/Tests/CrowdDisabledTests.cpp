// Automation tests for the disabled personality: the kinds of zone its profile blocks (BlockedZones: by default a standard gantry and an
// escalator) are no way for it, however it weighs the way round; it uses the accessible gantry, and the lift

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BaseControllerProcessor.h"
#include "CrowdGantry.h"
#include "CrowdLanePreference.h"
#include "CrowdLaneSettings.h"
#include "CrowdPersonality.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdRouteChoice.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneCostSnapshot.h"
#include "CrowdZoneFlow.h"
#include "CrowdZoneSubsystem.h"
#include "LayoutEditorSystem.h"
#include "MassNavMeshNavigationFragments.h"
#include "NavigationSystem.h"
#include "RuntimeNavigationSubsystem.h"

// The chance a profile gives, and that no chance draws nothing (so profiles made before it roll the same agents)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushDisabledRoll, "CrowdCrush.Disabled.Roll", CC_TEST_FLAGS)
bool FCrowdCrushDisabledRoll::RunTest(const FString& Parameters) {
	UCrowdPersonalityProfile* Profile = NewObject<UCrowdPersonalityProfile>();
	TestFalse(TEXT("No chance by default: nobody is disabled"), Profile->Roll(FRandomStream(1)).bDisabled);

	// No chance draws nothing: a chance draws exactly one more number, so the stream after it is one draw further on than without
	FRandomStream WithNone(7), WithChance(7);
	Profile->Roll(WithNone);
	Profile->DisabledChance = 1.f;
	Profile->Roll(WithChance);
	Profile->DisabledChance = 0.f;
	WithNone.FRand();
	TestEqual(TEXT("A chance draws one number more than none (so none changes nothing for existing profiles)"), WithChance.FRand(), WithNone.FRand());

	Profile->DisabledChance = 1.f;
	for (int32 Seed{}; Seed < 20; ++Seed) TestTrue(TEXT("Chance 1: always disabled"), Profile->Roll(FRandomStream(Seed)).bDisabled);

	// The shipped profile (Content/Mass/Config/Personalities/PP_Disabled): every agent it rolls is disabled, and slow, in a wheelchair's room
	if (const UCrowdPersonalityProfile* Shipped = LoadObject<UCrowdPersonalityProfile>(nullptr, TEXT("/Game/Mass/Config/Personalities/PP_Disabled.PP_Disabled"))) {
		const FCrowdPersonality Rolled = Shipped->Roll(FRandomStream(5));
		TestTrue(TEXT("PP_Disabled rolls disabled agents"), Rolled.bDisabled);
		TestTrue(TEXT("... walking slower than an average adult (under 1 m/s)"), Rolled.WalkSpeed > 0.f && Rolled.WalkSpeed < 100.f);
		TestTrue(TEXT("... keeping more room than the default body (over 30 cm)"), Rolled.PersonalSpace > 30.f);
	} else {
		AddError(TEXT("PP_Disabled is missing"));
	}

	Profile->DisabledChance = 0.3f;
	int32 Disabled{};
	constexpr int32 Rolls{ 2000 };
	FRandomStream Random(42);
	for (int32 i{}; i < Rolls; ++i) Disabled += Profile->Roll(Random).bDisabled ? 1 : 0;
	TestTrue(*FString::Printf(TEXT("Chance 0.3: about 30%% are disabled (%d of %d)"), Disabled, Rolls), Disabled > Rolls * 0.25 && Disabled < Rolls * 0.35);
	return true;
}

// What kind of zone a zone is, which kinds a profile keeps its disabled agents out of, and what that does to the cost model
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushDisabledClosedZones, "CrowdCrush.Disabled.ClosedZones", CC_TEST_FLAGS)
bool FCrowdCrushDisabledClosedZones::RunTest(const FString& Parameters) {
	constexpr double MinRise{ 40. };
	FCrowdZoneSettings Gantry;
	Gantry.Flow = ECrowdLaneFlow::OneWay;
	Gantry.MaxAgentsInside = 1;
	TestEqual(TEXT("A standard gantry is a StandardGate"), CrowdZoneFlow::KindsOf(Gantry, 0., MinRise), ECrowdZoneKind::StandardGate);
	FCrowdZoneSettings Wide = Gantry;
	Wide.bAccessible = true;
	TestEqual(TEXT("An accessible gantry is no kind"), CrowdZoneFlow::KindsOf(Wide, 0., MinRise), ECrowdZoneKind::None);

	FCrowdZoneSettings Belt;
	Belt.Flow = ECrowdLaneFlow::OneWay;
	Belt.BeltCmPerSecond = 50.f;
	TestEqual(TEXT("An escalator (a belt climbing 450 cm) is an Escalator"), CrowdZoneFlow::KindsOf(Belt, 450., MinRise), ECrowdZoneKind::Escalator);
	TestEqual(TEXT("... going down too"), CrowdZoneFlow::KindsOf(Belt, -450., MinRise), ECrowdZoneKind::Escalator);
	TestEqual(TEXT("A flat travelator is no kind"), CrowdZoneFlow::KindsOf(Belt, 0., MinRise), ECrowdZoneKind::None);
	Belt.bAccessible = true;
	TestEqual(TEXT("A belt built for everyone is no kind"), CrowdZoneFlow::KindsOf(Belt, 450., MinRise), ECrowdZoneKind::None);
	TestEqual(TEXT("A plain two-way corridor is no kind"), CrowdZoneFlow::KindsOf(FCrowdZoneSettings(), 0., MinRise), ECrowdZoneKind::None);
	FCrowdZoneSettings Both = Gantry;
	Both.BeltCmPerSecond = 50.f;
	TestEqual(TEXT("A gate with a climbing belt is both"), CrowdZoneFlow::KindsOf(Both, 450., MinRise), ECrowdZoneKind::StandardGate | ECrowdZoneKind::Escalator);

	// The zone objects: the accessible gantry says so, the standard one doesn't
	TestTrue(TEXT("ACrowdAccessibleGantry is accessible"), GetDefault<ACrowdAccessibleGantry>()->IsAccessible());
	TestFalse(TEXT("ACrowdGantry is not"), GetDefault<ACrowdGantry>()->IsAccessible());
	TestTrue(TEXT("... and the setting follows the class"), GetDefault<ACrowdAccessibleGantry>()->GetSettings().bAccessible);

	// The cost model: a kind an agent never goes through is no way at all for it, and any other kind is
	FCrowdZoneCost Zone;
	Zone.ZoneId = 1;
	Zone.CentreLine = { FVector::ZeroVector, FVector(150., 0., 0.) };
	Zone.Width = 100.f;
	Zone.LengthCm = 150.f;
	Zone.Kinds = ECrowdZoneKind::StandardGate;
	const FCrowdRouteChoiceTuning Tuning;
	const auto Forbidden = [&](ECrowdZoneKind Blocked, int32 Way) {
		FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
		Preference.BlockedZones = Blocked;
		return CrowdRouteChoice::JudgeZoneWay(Zone, Way, false, Preference, Tuning, 1., 1.).bForbidden;
	};
	TestFalse(TEXT("An agent that blocks nothing may go through a standard gate"), Forbidden(ECrowdZoneKind::None, 0));
	TestTrue(TEXT("One that blocks standard gates never does, either way"), Forbidden(ECrowdZoneKind::StandardGate, 0) && Forbidden(ECrowdZoneKind::StandardGate, 1));
	TestFalse(TEXT("One that blocks only escalators may (it is data, not a rule of being disabled)"), Forbidden(ECrowdZoneKind::Escalator, 0));
	TestTrue(TEXT("One that blocks both never does"), Forbidden(ECrowdZoneKind::StandardGate | ECrowdZoneKind::Escalator, 0));
	Zone.Kinds = ECrowdZoneKind::None;
	TestFalse(TEXT("A zone of no kind is open to all"), Forbidden(ECrowdZoneKind::StandardGate | ECrowdZoneKind::Escalator, 0));

	// The profile's tick boxes reach the agent, and the preferences carry them from its personality
	UCrowdPersonalityProfile* Profile = NewObject<UCrowdPersonalityProfile>();
	Profile->DisabledChance = 1.f;
	TestEqual(TEXT("A profile blocks standard gates and escalators by default"), Profile->Roll(FRandomStream(1)).GetBlockedZones(), ECrowdZoneKind::StandardGate | ECrowdZoneKind::Escalator);
	Profile->BlockedZones = uint8(ECrowdZoneKind::Escalator);
	const FCrowdPersonality Personality = Profile->Roll(FRandomStream(1));
	TestEqual(TEXT("Unticking standard gates: its disabled agents block only escalators"), Personality.GetBlockedZones(), ECrowdZoneKind::Escalator);
	Profile->DisabledChance = 0.f;
	TestEqual(TEXT("Agents who are not disabled are kept out of nothing"), Profile->Roll(FRandomStream(1)).GetBlockedZones(), ECrowdZoneKind::None);
	UCrowdLaneSettings* Settings = GetMutableDefault<UCrowdLaneSettings>();
	TestEqual(TEXT("The lane preference carries it"), FCrowdLanePreference::FromPersonality(Personality, Settings->Flow, Settings->Belts).BlockedZones, ECrowdZoneKind::Escalator);
	const FCrowdRoutePreference Route = FCrowdRoutePreference::FromPersonality(Personality, 100.f, 1, true, Settings->RouteChoice);
	TestTrue(TEXT("... and the route preference, with the flag"), Route.BlockedZones == ECrowdZoneKind::Escalator && Route.bDisabled);
	return true;
}

// Two gantries in a partition, a standard one at Y = -180 and an accessible one at Y = +180, both carrying agents east: an agent standing
// nearer the standard one goes through it, a disabled one through the accessible one
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushDisabledRoute, "CrowdCrush.Disabled.Route", CC_TEST_FLAGS)
bool FCrowdCrushDisabledRoute::RunTest(const FString& Parameters) {
	CrowdCrushTests::FTestWorld TestWorld([](UWorld& World) {
		FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode);
	});
	UWorld* World = TestWorld.World;
	ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
	UCrowdZoneSubsystem* Zones = World->GetSubsystem<UCrowdZoneSubsystem>();
	if (!TestNotNull(TEXT("Layout editor"), Layout) || !TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
	AActor* Floor = Layout->SpawnObject(Layout->FindObjectType(TEXT("Floor")), FVector(0, 0, 0), 0.f);
	if (!TestNotNull(TEXT("Floor placed"), Floor)) return false;
	Floor->SetActorScale3D(FVector(4., 3., 0.4));
	FVector FloorOrigin, FloorExtent;
	Floor->GetActorBounds(true, FloorOrigin, FloorExtent);
	const double Top{ FloorOrigin.Z + FloorExtent.Z };

	ACrowdGantry* Standard = Cast<ACrowdGantry>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Gantry")), FVector(0., -180., Top), 0.f));
	ACrowdGantry* Wide = Cast<ACrowdGantry>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Gantry (accessible)")), FVector(0., 180., Top), 0.f));
	if (!TestNotNull(TEXT("Gantries placed"), Standard) || !TestNotNull(TEXT("... both"), Wide)) return false;
	// The partition's pieces (Y centre, length in m): the standard gantry's passage and cabinets fill -275..-85, the wide one's 60..300
	for (const FVector2D Piece : { FVector2D(-887.5, 12.3), FVector2D(-12.5, 1.5), FVector2D(900., 12.1) }) {
		AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(0., Piece.X, Top), 0.f);
		if (!TestNotNull(TEXT("Partition placed"), Wall)) return false;
		Wall->SetActorScale3D(FVector(0.2, Piece.Y, 3.));
	}

	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	URuntimeNavigationSubsystem* RuntimeNavigation = World->GetSubsystem<URuntimeNavigationSubsystem>();
	if (!TestNotNull(TEXT("Navigation system"), NavSys) || !TestNotNull(TEXT("Runtime navigation"), RuntimeNavigation)) return false;
	Standard->Tick(ACrowdLaneZone::SettleTime + 0.1f);
	Wide->Tick(ACrowdLaneZone::SettleTime + 0.1f);
	for (int32 Frame{}; Frame < 3000; ++Frame) {
		RuntimeNavigation->Tick(0.05f);
		NavSys->Tick(0.05f);
		Zones->Tick(0.05f);
		if (Frame > 40 && NavSys->GetDefaultNavDataInstance() && !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == 2) break;
		FPlatformProcess::Sleep(0.005f);
	}
	if (!TestTrue(TEXT("Navmesh built, two gantry zones"), !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == 2)) return false;
	Zones->ApplyChanges();
	TestTrue(TEXT("The standard gantry's zone is a StandardGate, the accessible one's is no kind"),
		Zones->GetZoneCostSnapshot()->Zones.ContainsByPredicate([&](const FCrowdZoneCost& Cost) { return Cost.ZoneId == Standard->GetZoneId() && Cost.Kinds == ECrowdZoneKind::StandardGate; })
		&& Zones->GetZoneCostSnapshot()->Zones.ContainsByPredicate([&](const FCrowdZoneCost& Cost) { return Cost.ZoneId == Wide->GetZoneId() && Cost.Kinds == ECrowdZoneKind::None; }));

	// The gantry a route from From to To goes through (where it crosses the partition: the standard one is on the Y < 0 side)
	const auto GantryOf = [&](int32 Agent, ECrowdZoneKind Blocked, bool& bStandardOut, bool& bWideOut) {
		FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
		Preference.BlockedZones = Blocked;
		FCrowdLanePreference Lanes = FCrowdLanePreference::Default();
		Lanes.BlockedZones = Blocked;
		FMassNavMeshCachedPathFragment Cached;
		FMassNavMeshShortPathFragment Short;
		FMassMoveTargetFragment MoveTarget;
		const FMassEntityHandle Handle(Agent, 1);
		const bool bPath{ UBaseControllerProcessor::RequestPath(*World, *NavSys, FVector(-800., -150., Top), FVector(800., -150., Top), 40.f, 180.f, 150.f,
			Cached, Short, MoveTarget, Lanes, Handle, true, &Preference) };
		bStandardOut = bWideOut = false;
		for (const FCrowdLaneKey& Lane : Zones->GetLaneClaims().LanesOf(Handle)) {
			bStandardOut |= Lane.ZoneId == Standard->GetZoneId();
			bWideOut |= Lane.ZoneId == Wide->GetZoneId();
		}
		if (Cached.NavPath.IsValid()) {
			const TArray<FNavPathPoint>& Points = Cached.NavPath->GetPathPoints();
			for (int32 i{ 1 }; i < Points.Num(); ++i) {
				const FVector& A = Points[i - 1].Location;
				const FVector& B = Points[i].Location;
				if ((A.X < 0.) == (B.X < 0.)) continue;
				const double Y = FMath::Lerp(A.Y, B.Y, A.X / (A.X - B.X));
				bStandardOut |= Y < 0.;
				bWideOut |= Y > 0.;
			}
		}
		Zones->ReleaseLanes(Handle);
		return bPath;
	};

	bool bStandard{}, bWide{};
	if (!TestTrue(TEXT("Anyone: a path"), GantryOf(1, ECrowdZoneKind::None, bStandard, bWide))) return false;
	TestTrue(*FString::Printf(TEXT("Anyone takes the nearer, standard gantry (standard %d, accessible %d)"), bStandard, bWide), bStandard && !bWide);
	if (!TestTrue(TEXT("Disabled: a path"), GantryOf(2, ECrowdZoneKind::StandardGate | ECrowdZoneKind::Escalator, bStandard, bWide))) return false;
	TestTrue(*FString::Printf(TEXT("An agent that blocks standard gates takes the accessible gantry, though it is further (standard %d, accessible %d)"), bStandard, bWide), bWide && !bStandard);
	// What is blocked is the profile's to say: one that blocks only escalators still takes the nearer, standard gantry
	if (!TestTrue(TEXT("Escalators only: a path"), GantryOf(3, ECrowdZoneKind::Escalator, bStandard, bWide))) return false;
	TestTrue(*FString::Printf(TEXT("An agent that blocks only escalators takes the standard gantry (standard %d, accessible %d)"), bStandard, bWide), bStandard && !bWide);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
