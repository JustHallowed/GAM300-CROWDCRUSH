// Automation tests for routes that go by a lift: which lift a link belongs to, that no route crosses a lift's link when lifts aren't used (nobody is
// led off the edge of a floor) while a level's own links are left alone, and that an agent's path search chooses the lift whose cabin is near, up and
// down

#include "CrowdCrushTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BaseControllerProcessor.h"
#include "CrowdLaneSettings.h"
#include "CrowdLift.h"
#include "CrowdLiftActor.h"
#include "CrowdLiftSubsystem.h"
#include "CrowdLanePreference.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneSubsystem.h"
#include "LayoutEditorSystem.h"
#include "MassCommonFragments.h"
#include "MassEntitySubsystem.h"
#include "MassNavMeshNavigationFragments.h"
#include "Misc/ScopeExit.h"
#include "NavLinkComponent.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "RuntimeNavigationSubsystem.h"

namespace {
	// Two lifts stand this far either side of the middle of the floor (cm)
	constexpr double LiftOffsetY{ 400. };
	// How near a route's end must be to a lobby to be at it (cm): the navmesh stops a cell or two short of an edge
	constexpr double AtLobby{ 150. };
	// The route's end is on this side of the floor if its Y is within this of the lift's (cm)
	constexpr double OnLiftsSide{ 120. };
	// Frames (of 0.05 s) the navmesh is given to build, and ticks (of 0.1 s) a cabin is given to arrive
	constexpr int32 NavmeshFrames{ 4000 };
	constexpr int32 CabinTicks{ 1200 };

	// A lower floor, an upper floor flush against the lifts' pads, lifts along the pads' edge at the given Y, and if wanted a wall across the
	// lower floor with a plain navmesh link through it (a level's own link, nothing to do with a lift)
	struct FLiftWorld {
		CrowdCrushTests::FTestWorld TestWorld{ [](UWorld& World) { FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::GameMode); } };
		UWorld* World{};
		UCrowdLiftSubsystem* Lifts{};
		UCrowdZoneSubsystem* Zones{};
		UNavigationSystemV1* NavSys{};
		ANavigationData* Data{};
		TArray<ACrowdLift*> LiftActors;
		double Top{};
		// The wall across the lower floor and its link: the wall at X = -600, the link from X = -700 to X = -500
		static constexpr double WallX{ -600. };

		bool Build(FAutomationTestBase& Test, const TArray<double>& LiftYs, bool bWallWithLink = false) {
			World = TestWorld.World;
			ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
			Lifts = World->GetSubsystem<UCrowdLiftSubsystem>();
			Zones = World->GetSubsystem<UCrowdZoneSubsystem>();
			if (!Test.TestNotNull(TEXT("Layout editor"), Layout) || !Test.TestNotNull(TEXT("Lift subsystem"), Lifts) || !Test.TestNotNull(TEXT("Zone subsystem"), Zones)) return false;
			AActor* Floor = Layout->SpawnObject(Layout->FindObjectType(TEXT("Floor")), FVector(0, 0, 0), 0.f);
			Floor->SetActorScale3D(FVector(4., 3., 0.4));
			FVector Origin, Extent;
			Floor->GetActorBounds(true, Origin, Extent);
			Top = Origin.Z + Extent.Z;
			// The pads stand at X 100..300, 4.5 m up: the upper floor starts where they end
			AActor* Upper = Layout->SpawnObject(Layout->FindObjectType(TEXT("Floor")), FVector(2300., 0., 450.), 0.f);
			Upper->SetActorScale3D(FVector(4., 3., 0.4));
			for (const double Y : LiftYs) {
				ACrowdLift* Lift = Cast<ACrowdLift>(Layout->SpawnObject(Layout->FindObjectType(TEXT("Lift")), FVector(0., Y, Top), 0.f));
				if (!Test.TestNotNull(TEXT("A lift placed"), Lift)) return false;
				LiftActors.Add(Lift);
			}
			if (bWallWithLink) {
				// The wall (30 m long across Y, 3 m high) and a link across it on a plain actor, as a level's own link would be
				AActor* Wall = Layout->SpawnObject(Layout->FindObjectType(TEXT("Wall")), FVector(WallX, 0., Top), 0.f);
				Wall->SetActorScale3D(FVector(0.2, 30., 3.));
				AActor* Host = World->SpawnActor<AActor>(FVector(WallX - 100., 0., Top), FRotator::ZeroRotator);
				USceneComponent* Root = NewObject<USceneComponent>(Host, TEXT("Root"));
				Host->SetRootComponent(Root);
				Root->RegisterComponent();
				Host->SetActorLocation(FVector(WallX - 100., 0., Top));
				UNavLinkComponent* Link = NewObject<UNavLinkComponent>(Host, TEXT("Link"));
				FNavigationLink Point = Link->Links.Num() > 0 ? Link->Links[0] : FNavigationLink();
				Point.Left = FVector::ZeroVector;
				Point.Right = FVector(200., 0., 0.);
				Point.Direction = ENavLinkDirection::BothWays;
				Link->Links.Reset();
				Link->Links.Add(Point);
				Link->SetupAttachment(Root);
				Link->RegisterComponent();
			}
			NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
			URuntimeNavigationSubsystem* Runtime = World->GetSubsystem<URuntimeNavigationSubsystem>();
			if (!Test.TestNotNull(TEXT("Navigation"), NavSys) || !Test.TestNotNull(TEXT("Runtime navigation"), Runtime)) return false;
			for (int32 Frame{}; Frame < NavmeshFrames; ++Frame) {
				Runtime->Tick(0.05f);
				NavSys->Tick(0.05f);
				if (Frame > 40 && NavSys->GetDefaultNavDataInstance() && !NavSys->IsNavigationBuildInProgress()) break;
				FPlatformProcess::Sleep(0.005f);
			}
			Data = NavSys->GetDefaultNavDataInstance();
			// The navmesh is made on other threads: wait until each lift's upper lobby has some
			for (int32 Frame{}; Frame < NavmeshFrames; ++Frame) {
				bool bAll{ true };
				for (const ACrowdLift* Lift : LiftActors) {
					FNavLocation Loc;
					bAll &= NavSys->ProjectPointToNavigation(Lift->GetLobbyLocation(1), Loc, FVector(150., 150., 40.), Data)
						&& NavSys->ProjectPointToNavigation(Lift->GetLobbyLocation(0), Loc, FVector(150., 150., 40.), Data);
				}
				if (bAll) break;
				NavSys->Tick(0.05f);
				FPlatformProcess::Sleep(0.005f);
			}
			return Test.TestNotNull(TEXT("Navmesh built"), Data);
		}

		// A route as an agent asks for one: whether there is one; Leg and where it ends say what it is. The costs are made again first (the cabins
		// move without the zones seeing it)
		bool Request(const FVector& From, const FVector& To, bool bSmart, bool bDisabled, CrowdLift::FLeg& OutLeg, FVector& OutEnd) {
			Zones->InvalidateCostSnapshot();
			FCrowdRoutePreference Preference = FCrowdRoutePreference::Default();
			Preference.bDisabled = bDisabled;
			FMassNavMeshCachedPathFragment Cached;
			FMassNavMeshShortPathFragment Short;
			FMassMoveTargetFragment MoveTarget;
			OutLeg = CrowdLift::FLeg();
			const bool bOk{ UBaseControllerProcessor::RequestPath(*World, *NavSys, From, To, 40.f, 180.f, 150.f, Cached, Short, MoveTarget, FCrowdLanePreference::Default(),
				FMassEntityHandle(1, 1), bSmart, bSmart ? &Preference : nullptr, &OutLeg) };
			OutEnd = Cached.NavPath.IsValid() && Cached.NavPath->GetPathPoints().Num() ? Cached.NavPath->GetPathPoints().Last().Location : FVector::ZeroVector;
			return bOk;
		}

		// What a smart path search costs between two points, as of the costs now
		double PathCost(const FVector& From, const FVector& To) {
			Zones->InvalidateCostSnapshot();
			const FSharedConstNavQueryFilter Filter = Zones->MakeAgentQueryFilter(*Data, FCrowdRoutePreference::Default(), FMassEntityHandle(1, 1), From);
			const FPathFindingResult Result = NavSys->FindPathSync(FPathFindingQuery(nullptr, *Data, From, To, Filter));
			return Result.IsSuccessful() && Result.Path.IsValid() ? Result.Path->GetCost() : -1.;
		}

		// Runs the lifts until lift Id's cabin rests at Stop. False if it never gets there
		bool SendCabin(int32 LiftId, int32 Stop) {
			Lifts->Call(LiftId, Stop);
			for (int32 i{}; i < CabinTicks; ++i) {
				Lifts->Tick(0.1f);
				const CrowdLift::FCabin* Cabin = Lifts->GetCabin(LiftId);
				if (Cabin && Cabin->Phase == CrowdLift::EPhase::Idle && Cabin->Stop == Stop) return true;
			}
			return false;
		}
	};
}

// Which lift's link a pair of points is: the best fit, one rule for the path search's cost and for the lift a route rides
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftLobbyMatch, "CrowdCrush.Lift.LobbyMatch", CC_TEST_FLAGS)
bool FCrowdCrushLiftLobbyMatch::RunTest(const FString& Parameters) {
	const FVector Low(0., 0., 20.), High(0., 0., 470.);
	bool bAIsLow{};
	// The navmesh's ends are a little above the floor: a good fit
	const double Fit = CrowdLift::MatchLink(FVector(10., 0., 30.), FVector(10., 0., 480.), Low, High, bAIsLow);
	TestTrue(TEXT("Ends at the lobbies fit, A at the lower one"), Fit >= 0. && bAIsLow);
	TestTrue(TEXT("The other way round, A at the upper lobby"), CrowdLift::MatchLink(FVector(10., 0., 480.), FVector(10., 0., 30.), Low, High, bAIsLow) >= 0. && !bAIsLow);
	TestTrue(TEXT("An end 3 m from its lobby is not at it"), CrowdLift::MatchLink(FVector(300., 0., 30.), FVector(0., 0., 480.), Low, High, bAIsLow) < 0.);
	TestTrue(TEXT("An end on the wrong floor is not at it"), CrowdLift::MatchLink(FVector(0., 0., 30.), FVector(0., 0., 300.), Low, High, bAIsLow) < 0.);
	TestTrue(TEXT("A closer fit scores lower"), CrowdLift::MatchLink(FVector(2., 0., 22.), FVector(2., 0., 472.), Low, High, bAIsLow) < Fit);

	// Two lifts a metre apart both fit within reach: the better fit wins (and the same one for the lift a route rides)
	CrowdCrushTests::FTestWorld TestWorld;
	UCrowdLiftSubsystem* Lifts = TestWorld.World->GetSubsystem<UCrowdLiftSubsystem>();
	if (!TestNotNull(TEXT("Lift subsystem"), Lifts)) return false;
	FCrowdLiftSetup First;
	First.StopHeightsCm = { 20.f, 470.f };
	First.Lobbies = { FVector(0., 0., 20.), FVector(0., 0., 470.) };
	FCrowdLiftSetup Second = First;
	Second.Lobbies = { FVector(100., 0., 20.), FVector(100., 0., 470.) };
	const int32 FirstId = Lifts->AddLift(First), SecondId = Lifts->AddLift(Second);
	CrowdLift::FLeg Leg;
	TestTrue(TEXT("A route's ends by the second lift's lobbies"), Lifts->FindLeg(FVector(95., 0., 30.), FVector(95., 0., 480.), Leg) && Leg.LiftId == SecondId);
	TestTrue(TEXT("... by the first's"), Lifts->FindLeg(FVector(5., 0., 30.), FVector(5., 0., 480.), Leg) && Leg.LiftId == FirstId);
	TestTrue(TEXT("Coming down: from the upper lobby to the lower"), Lifts->FindLeg(FVector(5., 0., 480.), FVector(5., 0., 30.), Leg) && Leg.FromStop == 1 && Leg.ToStop == 0);
	TestFalse(TEXT("Points that are at no lobby are no lift's"), Lifts->FindLeg(FVector(900., 0., 30.), FVector(900., 0., 480.), Leg));
	return true;
}

// Lifts aren't used by routes by default: a lift's link is no way, whatever asks (a smart path search, a plain one), so nobody walks to a lobby
// and off the floor's edge; a route that stays on its floor is not touched
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRouteGuard, "CrowdCrush.Lift.RouteGuard", CC_TEST_FLAGS)
bool FCrowdCrushLiftRouteGuard::RunTest(const FString& Parameters) {
	FLiftWorld W;
	if (!W.Build(*this, { 0. })) return false;
	UCrowdLaneSettings* Settings = GetMutableDefault<UCrowdLaneSettings>();
	const bool bOld = Settings->Lift.bRoutesUseLifts;
	Settings->Lift.bRoutesUseLifts = false;
	ON_SCOPE_EXIT { Settings->Lift.bRoutesUseLifts = bOld; };

	const FVector Lower(-1000., 0., W.Top), Upper(1500., 0., W.Top + 450.);
	CrowdLift::FLeg Leg;
	FVector End;
	// A smart search never takes the link: with the upper floor out of reach it walks as near as it can, on its own floor (an agent that can't get
	// where it is going does that without a lift too)
	TestTrue(TEXT("A smart path search makes a route, never over the link"), W.Request(Lower, Upper, true, false, Leg, End) && !Leg.IsValid() && End.Z < W.Top + 100.);
	TestTrue(TEXT("... the same for a disabled agent"), W.Request(Lower, Upper, true, true, Leg, End) && !Leg.IsValid() && End.Z < W.Top + 100.);
	// A plain one (no costs of its own: it would take the link) is refused: no route at all
	TestFalse(TEXT("A plain path search, which would take the link, finds no route"), W.Request(Lower, Upper, false, false, Leg, End));
	TestTrue(TEXT("A route on one floor is still made"), W.Request(Lower, FVector(-300., 600., W.Top), true, false, Leg, End));
	TestFalse(TEXT("... and rides no lift"), Leg.IsValid());
	return true;
}

// A level's own nav link is left as it always was, with lifts used or not: a route over it is made, and it rides no lift
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRouteOtherLinks, "CrowdCrush.Lift.RouteOtherLinks", CC_TEST_FLAGS)
bool FCrowdCrushLiftRouteOtherLinks::RunTest(const FString& Parameters) {
	FLiftWorld W;
	if (!W.Build(*this, { 0. }, /*bWallWithLink*/ true)) return false;
	UCrowdLaneSettings* Settings = GetMutableDefault<UCrowdLaneSettings>();
	const bool bOld = Settings->Lift.bRoutesUseLifts;
	ON_SCOPE_EXIT { Settings->Lift.bRoutesUseLifts = bOld; };

	// From the far side of the wall to the lift's side: the only way is the wall's own link
	const FVector Far(-1000., 0., W.Top), Near(-300., 0., W.Top);
	CrowdLift::FLeg Leg;
	FVector End;
	for (const bool bLiftsUsed : { false, true }) {
		Settings->Lift.bRoutesUseLifts = bLiftsUsed;
		for (const bool bSmart : { true, false }) {
			const bool bOk = W.Request(Far, Near, bSmart, false, Leg, End);
			TestTrue(*FString::Printf(TEXT("A route over the level's link is made (lifts used %d, smart %d)"), bLiftsUsed, bSmart), bOk && !Leg.IsValid() && FVector::Dist2D(End, Near) < AtLobby);
		}
	}
	return true;
}

// Routes use lifts: the path search charges a lift's link what the trip costs, so an agent goes by the lift whose cabin is near, up and down, and the
// route is to the lobby, with the ride (which lift, from where to where, and where it comes out) beside it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftRouteChoice, "CrowdCrush.Lift.RouteChoice", CC_TEST_FLAGS)
bool FCrowdCrushLiftRouteChoice::RunTest(const FString& Parameters) {
	FLiftWorld W;
	if (!W.Build(*this, { -LiftOffsetY, LiftOffsetY })) return false;
	UCrowdLaneSettings* Settings = GetMutableDefault<UCrowdLaneSettings>();
	const FCrowdLiftTuning OldLift = Settings->Lift;
	Settings->Lift.bRoutesUseLifts = true;
	// A slow, ponderous cabin (the old defaults): a far cabin is a clearly longer wait than a near one, more than the little each agent misjudges a lift
	// by (this tests the choice, not the timings)
	Settings->Lift.DoorOpenSeconds = 2.5f;
	Settings->Lift.DoorCloseSeconds = 2.5f;
	Settings->Lift.MinDwellSeconds = 5.f;
	Settings->Lift.AccelerationSeconds = 3.f;
	ON_SCOPE_EXIT { Settings->Lift = OldLift; };
	for (ACrowdLift* Lift : W.LiftActors) Lift->SetSpeed(1.f);
	const int32 A{ W.LiftActors[0]->GetLiftId() }, B{ W.LiftActors[1]->GetLiftId() };
	if (!TestTrue(TEXT("Two lifts"), A != INDEX_NONE && B != INDEX_NONE && A != B)) return false;
	const FVector Lower(-1000., 0., W.Top), Upper(1500., 0., W.Top + 450.);
	CrowdLift::FLeg Leg;
	FVector End;

	// B's cabin is at the top: A is the quicker way up
	if (!TestTrue(TEXT("B's cabin goes to the top"), W.SendCabin(B, 1))) return false;
	if (!TestTrue(TEXT("A route up"), W.Request(Lower, Upper, true, false, Leg, End))) return false;
	TestTrue(*FString::Printf(TEXT("It goes by the lift whose cabin is here (lift %d, not %d: it is %d)"), A, B, Leg.LiftId), Leg.LiftId == A);
	TestTrue(TEXT("... from the first floor to the second"), Leg.FromStop == 0 && Leg.ToStop == 1);
	TestTrue(TEXT("The route ends at that lift's lobby (on its side of the floor)"), FMath::Abs(End.Y + LiftOffsetY) < OnLiftsSide && FVector::Dist2D(End, W.LiftActors[0]->GetLobbyLocation(0)) < AtLobby);
	TestTrue(TEXT("... and the lift lets it out on the upper floor, at that lift's lobby"), FVector::Dist2D(Leg.Exit, W.LiftActors[0]->GetLobbyLocation(1)) < AtLobby && Leg.Exit.Z > W.Top + 400.);

	// What it costs follows the cabin: the same search costs more when the nearer lift's cabin is far (it has to come down)
	const double Near = W.PathCost(Lower, Upper);
	if (!TestTrue(TEXT("A's cabin goes to the top"), W.SendCabin(A, 1))) return false;
	const double Far = W.PathCost(Lower, Upper);
	TestTrue(*FString::Printf(TEXT("With every cabin at the top the way up costs more (%.0f against %.0f)"), Far, Near), Near > 0. && Far > Near);

	// Coming down: A's cabin is at the top with the agent, B's comes up to meet it too, then B's goes down: A is the quicker way down
	if (!TestTrue(TEXT("B's cabin goes down"), W.SendCabin(B, 0))) return false;
	TestTrue(TEXT("A's cabin is here at the top, B's below: down by lift A"), W.Request(Upper, Lower, true, false, Leg, End) && Leg.LiftId == A);
	TestTrue(TEXT("... from the second floor to the first"), Leg.FromStop == 1 && Leg.ToStop == 0);
	TestTrue(TEXT("... the route ends at A's upper lobby"), FVector::Dist2D(End, W.LiftActors[0]->GetLobbyLocation(1)) < AtLobby && End.Z > W.Top + 400.);
	TestTrue(TEXT("... and it comes out on the lower floor"), FVector::Dist2D(Leg.Exit, W.LiftActors[0]->GetLobbyLocation(0)) < AtLobby && Leg.Exit.Z < W.Top + 100.);
	// B's cabin up and A's down: B is the quicker way down
	if (!TestTrue(TEXT("A's cabin goes down"), W.SendCabin(A, 0)) || !TestTrue(TEXT("B's cabin goes up"), W.SendCabin(B, 1))) return false;
	TestTrue(TEXT("B's cabin at the top: down by lift B"), W.Request(Upper, Lower, true, false, Leg, End) && Leg.LiftId == B);

	// Up again: A's cabin is down here, B's is up: A
	TestTrue(TEXT("A's cabin down, B's up: up by lift A"), W.Request(Lower, Upper, true, false, Leg, End) && Leg.LiftId == A);
	// And the other way round
	if (!TestTrue(TEXT("B's cabin comes down"), W.SendCabin(B, 0)) || !TestTrue(TEXT("A's cabin goes up"), W.SendCabin(A, 1))) return false;
	TestTrue(TEXT("A's cabin up, B's down: up by lift B"), W.Request(Lower, Upper, true, false, Leg, End) && Leg.LiftId == B);
	TestTrue(TEXT("... its lobby is on the other side of the floor"), FMath::Abs(End.Y - LiftOffsetY) < OnLiftsSide);

	// A disabled agent has no other way and goes by a lift too (nothing blocks the lift for it)
	TestTrue(TEXT("A disabled agent's route goes by a lift"), W.Request(Lower, Upper, true, true, Leg, End) && Leg.IsValid());
	return true;
}

// The shaft is solid for the navmesh on every floor: where the cabin's walls would be there is no navmesh (nobody walks through them when the cabin is
// elsewhere), while the lobby in front of the door is as walkable as ever
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrowdCrushLiftShaftBlocked, "CrowdCrush.Lift.ShaftBlocked", CC_TEST_FLAGS)
bool FCrowdCrushLiftShaftBlocked::RunTest(const FString& Parameters) {
	FLiftWorld W;
	if (!W.Build(*this, { 0. })) return false;
	const ACrowdLift& Lift = *W.LiftActors[0];
	FNavLocation Loc;
	const FVector Extent(30., 30., 60.);
	const auto OnNavmesh = [&](const FVector& Point) { return W.NavSys->ProjectPointToNavigation(Point, Loc, Extent, W.Data); };
	TestTrue(TEXT("The lobby in front of the door is on the navmesh"), OnNavmesh(Lift.GetLobbyLocation(0) + FVector(0., 0., 10.)));
	TestFalse(TEXT("The middle of the shaft on the ground floor is not"), OnNavmesh(Lift.GetStopFloor(0) + FVector(0., 0., 10.)));
	TestFalse(TEXT("... nor beside the back wall"), OnNavmesh(Lift.GetStopFloor(0) + FVector(-80., 0., 10.)));
	TestFalse(TEXT("... nor beside a side wall"), OnNavmesh(Lift.GetStopFloor(0) + FVector(0., 80., 10.)));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
