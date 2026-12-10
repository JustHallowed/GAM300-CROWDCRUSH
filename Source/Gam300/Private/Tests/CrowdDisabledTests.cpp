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
#include "CrowdRouteExplanation.h"
#include "EngineUtils.h"
#include "LayoutAgentTestHelpers.h"
#include "SpawnerWaypoint.h"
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

namespace DisabledTests {
	// A floor split by a partition at X = 0 with a standard gantry at Y = -180 and, if asked, an accessible one at Y = +180 (else wall there), both
	// carrying agents east; the navmesh built and the zones made
	struct FGantryPartition {
		CrowdCrushTests::FTestWorld TestWorld{ [](UWorld& World) { FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode); } };
		UWorld* World{ TestWorld.World };
		UNavigationSystemV1* NavSys{};
		UCrowdZoneSubsystem* Zones{};
		ACrowdGantry* Standard{};
		ACrowdGantry* Accessible{};
		// The floor's top (cm)
		double Top{};

		bool Build(FAutomationTestBase& Test, bool bAccessible) {
			ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
			Zones = World->GetSubsystem<UCrowdZoneSubsystem>();
			if (!Test.TestNotNull(TEXT("Layout editor"), Layout) || !Test.TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
			AActor* Floor = Layout->SpawnObject(Layout->FindObjectType(TEXT("Floor")), FVector(0, 0, 0), 0.f);
			if (!Test.TestNotNull(TEXT("Floor placed"), Floor)) return false;
			Floor->SetActorScale3D(FVector(4., 3., 0.4));
			FVector FloorOrigin, FloorExtent;
			Floor->GetActorBounds(true, FloorOrigin, FloorExtent);
			Top = FloorOrigin.Z + FloorExtent.Z;

			Standard = Cast<ACrowdGantry>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Gantry")), FVector(0., -180., Top), 0.f));
			if (!Test.TestNotNull(TEXT("Standard gantry placed"), Standard)) return false;
			// The partition's pieces (Y centre, length in m): the standard gantry's passage and cabinets fill -275..-85, the wide one's 60..300
			TArray<FVector2D> Pieces{ FVector2D(-887.5, 12.3), FVector2D(-12.5, 1.5), FVector2D(900., 12.1) };
			if (bAccessible) {
				Accessible = Cast<ACrowdGantry>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Gantry (accessible)")), FVector(0., 180., Top), 0.f));
				if (!Test.TestNotNull(TEXT("Accessible gantry placed"), Accessible)) return false;
			} else {
				Pieces.Add(FVector2D(180., 2.4));
			}
			for (const FVector2D Piece : Pieces) {
				AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(0., Piece.X, Top), 0.f);
				if (!Test.TestNotNull(TEXT("Partition placed"), Wall)) return false;
				Wall->SetActorScale3D(FVector(0.2, Piece.Y, 3.));
			}

			NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
			URuntimeNavigationSubsystem* RuntimeNavigation = World->GetSubsystem<URuntimeNavigationSubsystem>();
			if (!Test.TestNotNull(TEXT("Navigation system"), NavSys) || !Test.TestNotNull(TEXT("Runtime navigation"), RuntimeNavigation)) return false;
			const int32 ZoneCount{ bAccessible ? 2 : 1 };
			Standard->Tick(ACrowdLaneZone::SettleTime + 0.1f);
			if (Accessible) Accessible->Tick(ACrowdLaneZone::SettleTime + 0.1f);
			for (int32 Frame{}; Frame < 3000; ++Frame) {
				RuntimeNavigation->Tick(0.05f);
				NavSys->Tick(0.05f);
				Zones->Tick(0.05f);
				if (Frame > 40 && NavSys->GetDefaultNavDataInstance() && !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == ZoneCount) break;
				FPlatformProcess::Sleep(0.005f);
			}
			if (!Test.TestTrue(TEXT("Navmesh built, the gantries' zones made"), !NavSys->IsNavigationBuildInProgress() && Zones->GetNumZones() == ZoneCount)) return false;
			Zones->ApplyChanges();
			return true;
		}
	};
}

// Two gantries in a partition, a standard one at Y = -180 and an accessible one at Y = +180, both carrying agents east: an agent standing
// nearer the standard one goes through it, a disabled one through the accessible one
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushDisabledRoute, "CrowdCrush.Disabled.Route", CC_TEST_FLAGS)
bool FCrowdCrushDisabledRoute::RunTest(const FString& Parameters) {
	DisabledTests::FGantryPartition Partition;
	if (!Partition.Build(*this, /*bAccessible*/ true)) return false;
	UWorld* World = Partition.World;
	UNavigationSystemV1* NavSys = Partition.NavSys;
	UCrowdZoneSubsystem* Zones = Partition.Zones;
	const ACrowdGantry* Standard = Partition.Standard;
	const ACrowdGantry* Wide = Partition.Accessible;
	const double Top = Partition.Top;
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

// The route check the layout agent uses (explain_route, validate_layout): the path an agent's own search finds, the zones it runs along, and
// why there is none (here: a disabled agent, the only way through the partition a standard gantry), changing nothing
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushDisabledExplainPath, "CrowdCrush.Disabled.ExplainPath", CC_TEST_FLAGS)
bool FCrowdCrushDisabledExplainPath::RunTest(const FString& Parameters) {
	const FVector West(-800., -150., 0.), East(800., -150., 0.);
	const auto Explain = [](DisabledTests::FGantryPartition& Partition, bool bDisabled, const FVector& From, const FVector& To) {
		FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
		if (bDisabled) {
			Preference.bDisabled = true;
			Preference.BlockedZones = ECrowdZoneKind::StandardGate | ECrowdZoneKind::Escalator;
		}
		FCrowdRouteExplanation Out;
		const FVector Up(0., 0., Partition.Top);
		UBaseControllerProcessor::ExplainPath(*Partition.World, *Partition.NavSys, From + Up, To + Up, 40.f, 180.f, Preference, Out);
		return Out;
	};
	{
		DisabledTests::FGantryPartition Partition;
		if (!Partition.Build(*this, /*bAccessible*/ false)) return false;
		const FCrowdRouteExplanation Able = Explain(Partition, false, West, East);
		TestTrue(TEXT("Only a standard gantry: an able agent gets through"), Able.bReached && Able.Failure == ECrowdPathFailure::None);
		TestTrue(TEXT("... both ends on the navmesh, searched with its costs"), Able.bStartOnNavmesh && Able.bEndOnNavmesh && Able.bCostSearch);
		TestTrue(TEXT("... along the gantry's zone, with its flow, a standard gantry"), Able.ZoneRuns.Num() == 1 && Able.ZoneRuns[0].ZoneId == Partition.Standard->GetZoneId()
			&& !Able.ZoneRuns[0].bAgainstFlow && Able.ZoneRuns[0].Kinds == ECrowdZoneKind::StandardGate);
		TestTrue(TEXT("... a path that is long enough (about 16 m) and costs something"), Able.Length > 1500. && Able.Cost > 0. && Able.Points.Num() >= 2);
		TestFalse(TEXT("... no lift"), Able.Lift.IsValid());

		const FCrowdRouteExplanation Disabled = Explain(Partition, true, West, East);
		TestFalse(TEXT("A disabled agent doesn't get through"), Disabled.bReached);
		TestEqual(TEXT("... its path falls short"), FString(CrowdPathFailure::GetName(Disabled.Failure)), FString(CrowdPathFailure::GetName(ECrowdPathFailure::PartialPath)));
		TestTrue(TEXT("... and would without its blocked kinds of zone"), Disabled.bReachedWithoutBlockedZones);
		TestTrue(TEXT("... or ignoring the zones' rules"), Disabled.bReachedIgnoringZoneRules);
		TestTrue(TEXT("... and its path stops on the west side"), !Disabled.Points.IsEmpty() && Disabled.Points.Last().X < 0.);
		TestTrue(TEXT("Checking claims no lanes in the gantry"), Partition.Zones->GetLaneClaims().AgentsRoutedThrough(Partition.Standard->GetZoneId()).IsEmpty());

		const FCrowdRouteExplanation OffFloor = Explain(Partition, false, West, FVector(5000., 0., 0.));
		TestFalse(TEXT("A goal off the floor isn't reached"), OffFloor.bReached);
		TestFalse(TEXT("... and is said to be off the navmesh"), OffFloor.bEndOnNavmesh);

		// Smart pathing off: the plain search knows no zone rules, but routes still keep a disabled agent out of the gantry
		UCrowdLaneSettings* Settings = GetMutableDefault<UCrowdLaneSettings>();
		const bool bWasEnabled = Settings->RouteChoice.bEnabled;
		Settings->RouteChoice.bEnabled = false;
		const FCrowdRouteExplanation Plain = Explain(Partition, true, West, East);
		Settings->RouteChoice.bEnabled = bWasEnabled;
		TestFalse(TEXT("Smart pathing off: searched without its costs"), Plain.bCostSearch);
		TestFalse(TEXT("... and still not reached through the standard gantry"), Plain.bReached);
		TestEqual(TEXT("... the zone being closed to it"), FString(CrowdPathFailure::GetName(Plain.Failure)), FString(CrowdPathFailure::GetName(ECrowdPathFailure::ZoneClosed)));
		TestTrue(TEXT("... a kind it never uses"), Plain.bReachedWithoutBlockedZones);
	}
	{
		DisabledTests::FGantryPartition Partition;
		if (!Partition.Build(*this, /*bAccessible*/ true)) return false;
		const FCrowdRouteExplanation Disabled = Explain(Partition, true, West, East);
		TestTrue(TEXT("With an accessible gantry the disabled agent gets through"), Disabled.bReached);
		TestTrue(TEXT("... along the accessible gantry's zone only"), Disabled.ZoneRuns.Num() == 1 && Disabled.ZoneRuns[0].ZoneId == Partition.Accessible->GetZoneId()
			&& Disabled.ZoneRuns[0].Kinds == ECrowdZoneKind::None);

		// Smart pathing off: the plain shortest path goes through the nearer, standard gantry, but a route goes round it, through the accessible one
		UCrowdLaneSettings* Settings = GetMutableDefault<UCrowdLaneSettings>();
		const bool bWasEnabled = Settings->RouteChoice.bEnabled;
		Settings->RouteChoice.bEnabled = false;
		const FCrowdRouteExplanation Plain = Explain(Partition, true, West, East);
		Settings->RouteChoice.bEnabled = bWasEnabled;
		TestTrue(*FString::Printf(TEXT("Smart pathing off: the disabled agent is still reached (%s)"), CrowdPathFailure::GetName(Plain.Failure)), Plain.bReached);
		TestTrue(TEXT("... round the standard gantry, through the accessible one"), Plain.ZoneRuns.Num() == 1 && Plain.ZoneRuns[0].ZoneId == Partition.Accessible->GetZoneId());
	}
	return true;
}

// validate_layout checks each spawner's routes as its own personalities plan them: a disabled crowd whose only way is a standard gantry is a
// problem (a plain navmesh path would have passed), and an accessible gantry fixes it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushDisabledValidateLayout, "CrowdCrush.Disabled.ValidateLayout", CC_TEST_FLAGS)
bool FCrowdCrushDisabledValidateLayout::RunTest(const FString& Parameters) {
	// The problems validate_layout reports for a disabled spawner west of the partition walking to a waypoint east of it
	const auto Validate = [this](bool bAccessible, TArray<FString>& OutProblems) {
		DisabledTests::FGantryPartition Partition;
		if (!Partition.Build(*this, bAccessible)) return false;
		FMcpServer Server([&Partition]() { return Partition.World; });
		LayoutAgentTools::RegisterAll(Server);
		const auto Call = [&Server](const FString& Name, const FString& ArgsJson) { return LayoutAgentTests::CallTool(Server, Name, ArgsJson).Json; };
		const double Top = Partition.Top / 100.;
		Call(TEXT("place_objects"), FString::Printf(TEXT(R"json({"objects":[{"type":"Spawner","location":[-8,-1.5,%g],"name":"West"},{"type":"Waypoint","location":[8,-1.5,%g],"name":"East"}]})json"), Top, Top));
		Call(TEXT("configure_spawner"), TEXT(R"json({"id":"West","steps":[{"type":"walk","target":"East"},{"type":"end"}]})json"));
		// A personality whose agents are all disabled (the library's are the project's: a test makes its own)
		UCrowdPersonalityProfile* Wheelchair = NewObject<UCrowdPersonalityProfile>();
		Wheelchair->DisplayName = TEXT("Wheelchair");
		Wheelchair->DisabledChance = 1.f;
		for (TActorIterator<ASpawnerWaypoint> It(Partition.World); It; ++It) It->personality = Wheelchair;

		const TSharedPtr<FJsonObject> Validated = Call(TEXT("validate_layout"), TEXT("{}"));
		if (!TestNotNull(TEXT("validate_layout answers"), Validated.Get())) return false;
		for (const TSharedPtr<FJsonValue>& Problem : Validated->GetArrayField(TEXT("problems"))) OutProblems.Add(Problem->AsString());
		return true;
	};
	TArray<FString> Problems;
	if (!Validate(/*bAccessible*/ false, Problems)) return false;
	TestTrue(*FString::Printf(TEXT("Only a standard gantry: the disabled crowd can't get there (%s)"), *FString::Join(Problems, TEXT(" | "))),
		Problems.Num() == 1 && Problems[0].Contains(TEXT("Wheelchair agents can't get from 'West' to 'East'")) && Problems[0].Contains(TEXT("kind of zone it never uses")));
	Problems.Reset();
	if (!Validate(/*bAccessible*/ true, Problems)) return false;
	TestTrue(*FString::Printf(TEXT("With an accessible gantry: no problems (%s)"), *FString::Join(Problems, TEXT(" | "))), Problems.IsEmpty());
	return true;
}

// query_navmesh, and get_layout's live state of a gantry, on the partition (here, not with the other LayoutAgent tests, for FGantryPartition's
// navmesh and built zones): a point on the floor is on the navmesh and reachable from the west side, one inside the partition wall
// isn't on it (its nearest navmesh point is beside it), and one on the far side behind only a standard gantry is still reachable by the plain
// shortest path (query_navmesh knows no personalities: explain_route does)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLayoutAgentQueryNavmesh, "CrowdCrush.LayoutAgent.QueryNavmesh", CC_TEST_FLAGS)
bool FCrowdCrushLayoutAgentQueryNavmesh::RunTest(const FString& Parameters) {
	DisabledTests::FGantryPartition Partition;
	if (!Partition.Build(*this, /*bAccessible*/ false)) return false;
	FMcpServer Server([&Partition]() { return Partition.World; });
	LayoutAgentTools::RegisterAll(Server);
	const double Top = Partition.Top / 100.;
	const TSharedPtr<FJsonObject> Query = LayoutAgentTests::CallTool(Server, TEXT("query_navmesh"), FString::Printf(
		TEXT(R"json({"points":[[-5,-1.5,%g],[0,-8,%g],[5,-1.5,%g]],"from":[-8,-1.5,%g]})json"), Top, Top, Top, Top)).Json;
	if (!TestNotNull(TEXT("query_navmesh answers"), Query.Get())) return false;
	const TArray<TSharedPtr<FJsonValue>>& Points = Query->GetArrayField(TEXT("points"));
	if (!TestEqual(TEXT("One answer per point"), Points.Num(), 3)) return false;
	const TSharedPtr<FJsonObject> Floor = Points[0]->AsObject();
	TestTrue(TEXT("A point on the floor is on the navmesh, reachable"), Floor->GetBoolField(TEXT("on_navmesh")) && Floor->GetBoolField(TEXT("reachable")));
	TestEqual(TEXT("... in the default nav area"), Floor->GetStringField(TEXT("area")), FString(TEXT("Default")));
	const TSharedPtr<FJsonObject> InWall = Points[1]->AsObject();
	TestFalse(TEXT("A point inside the partition wall isn't on the navmesh"), InWall->GetBoolField(TEXT("on_navmesh")));
	TestTrue(TEXT("... but its nearest navmesh point is found beside the wall"), InWall->HasField(TEXT("nearest")) && InWall->GetNumberField(TEXT("distance")) > 0.1);
	TestTrue(TEXT("The far side is reachable by the plain shortest path, through the gantry"), Points[2]->AsObject()->GetBoolField(TEXT("reachable")));
	TestTrue(TEXT("A point given as [x, y] is refused"), LayoutAgentTests::FailedWithError(LayoutAgentTests::CallTool(Server, TEXT("query_navmesh"), TEXT(R"json({"points":[[0,0]]})json"))));
	TestTrue(TEXT("... and one with a word for a number"), LayoutAgentTests::FailedWithError(LayoutAgentTests::CallTool(Server, TEXT("query_navmesh"), TEXT(R"json({"points":[["a",0,0]]})json"))));

	// get_layout's live state of a gantry (here for the partition's built zone): nobody in it or queuing yet
	const TSharedPtr<FJsonObject> Gantry = LayoutAgentTests::FindInLayout(Server, LayoutAgentTests::GetObjectIdOf(*Partition.World, Partition.Standard));
	const TSharedPtr<FJsonObject>* Live = nullptr;
	TestTrue(TEXT("get_layout gives the gantry's live state: empty, nobody queuing"), Gantry && Gantry->TryGetObjectField(TEXT("live"), Live)
		&& (*Live)->GetIntegerField(TEXT("queued")) == 0 && (*Live)->GetIntegerField(TEXT("gate_load")) == 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
