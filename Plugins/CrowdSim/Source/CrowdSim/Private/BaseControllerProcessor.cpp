// Fill out your copyright notice in the Description page of Project Settings.

#include "BaseControllerProcessor.h"

#include "ControllerStorageFragment.h"
#include "ControllerIndexFragment.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneSubsystem.h"
#include "WaypointHandlerSubsystem.h"
#include "MassCommonFragments.h"
#include "CrowdAgentFragment.h"
#include "CrowdPathFailure.h"
#include "CrowdRouteExplanation.h"
#include "CrowdLaneSettings.h"
#include "CrowdZoneInternal.h"
#include "CrowdLift.h"
#include "CrowdLiftSubsystem.h"
#include "NavMesh/NavMeshPath.h"


// Named, not anonymous: unity builds compile this file together with CrowdAgentProcessor.cpp, which has the same names
namespace ControllerPath {
	// Same values as the engine's FMassNavMeshPathFollowTask defaults
	constexpr static float CorridorWidth{ 600.f };
	constexpr static float OffsetFromBoundaries{ 10.f };

	// How far above/below a waypoint actor to look for navmesh
	const static FVector WaypointProjectExtent{ 100.f, 100.f, 300.f };

	// How far to look for walkable ground when an agent is off the navmesh, e.g. a wall was placed on top of it
	const static FVector AgentProjectExtent{ 300.f, 300.f, 150.f };
}


UBaseControllerProcessor::UBaseControllerProcessor() : entityQuery(*this) {
	// Pathfinding and reading waypoint actors both need the game thread
	bRequiresGameThreadExecution = true;

	// Behavior runs before Tasks, where UMassNavMeshPathFollowProcessor turns the short path into move targets
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::Behavior;

	// Not run: ST_Crowd runs the steps (Floor's Execute is a stub, an End step is ST_Crowd's sequence finished → Despawn,
	// Loop and Queue do nothing). Registered, each would still be a game-thread processor in Mass's graph every frame, a
	// sync point that holds back the processors that could run in parallel. Set it true in a subclass's constructor to
	// bring that one back
	bAutoRegisterWithProcessingPhases = false;
}

void UBaseControllerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	entityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadWrite);
	entityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	entityQuery.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly);
	entityQuery.AddRequirement<FAgentHeightFragment>(EMassFragmentAccess::ReadOnly);
	entityQuery.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
	entityQuery.AddRequirement<FMassNavMeshCachedPathFragment>(EMassFragmentAccess::ReadWrite);
	entityQuery.AddRequirement<FMassNavMeshShortPathFragment>(EMassFragmentAccess::ReadWrite);
	entityQuery.AddRequirement<FControllerIndexFragment>(EMassFragmentAccess::ReadWrite);
	entityQuery.AddConstSharedRequirement<FControllerStorageFragment>(EMassFragmentPresence::All);
}

namespace ControllerSearch {
	// A path search's cost that only a forbidden step gives: a goal inside a way the agent may not take costs FLT_MAX to reach (Detour
	// doesn't skip a goal's step)
	bool IsForbiddenCost(double Cost) {
		return Cost >= double(FLT_MAX) * 0.5;
	}

	// The index of the first point of a path where a navmesh link starts, INDEX_NONE if it crosses none
	int32 FindLinkStart(const FNavigationPath& Path) {
		const TArray<FNavPathPoint>& Points{ Path.GetPathPoints() };
		for (int32 i{}; i < Points.Num(); ++i) {
			if (FNavMeshNodeFlags(Points[i].Flags).IsNavLink()) return i;
		}
		return INDEX_NONE;
	}

	// A path over a lift's link: there is no walking it. With lifts used the route is cut at the lobby the link starts at (a search again to it, with
	// the same costs, which must itself be a whole path over no link) and OutLeg says what rides; otherwise it is no route. A path over some other link
	// (a level's own) is left as it is. False: no route (OutFailure says why). Result and RouteEnd are the cut route's
	bool CutAtLiftLink(UWorld& World, UNavigationSystemV1& NavSys, const ANavigationData& NavData, const FNavAgentProperties& AgentProps, const FVector& PathStart,
		const FSharedConstNavQueryFilter& Filter, FPathFindingResult& Result, FVector& RouteEnd, CrowdLift::FLeg* OutLeg, ECrowdPathFailure& OutFailure) {
		const int32 LinkStart{ FindLinkStart(*Result.Path) };
		if (LinkStart == INDEX_NONE) return true;
		const TArray<FNavPathPoint>& Points{ Result.Path->GetPathPoints() };
		const UCrowdLiftSubsystem* Lifts{ World.GetSubsystem<UCrowdLiftSubsystem>() };
		CrowdLift::FLeg Leg;
		if (!Lifts || !Points.IsValidIndex(LinkStart + 1) || !Lifts->FindLeg(Points[LinkStart].Location, Points[LinkStart + 1].Location, Leg)) return true;
		if (!UCrowdLaneSettings::Get().Lift.bRoutesUseLifts) {
			OutFailure = ECrowdPathFailure::LiftsNotUsed;
			return false;
		}
		RouteEnd = Points[LinkStart].Location;
		FPathFindingResult ToLobby{ NavData.FindPath(AgentProps, FPathFindingQuery(&NavSys, NavData, PathStart, RouteEnd, Filter)) };
		if (!ToLobby.IsSuccessful() || ToLobby.IsPartial() || IsForbiddenCost(ToLobby.Path->GetCost()) || FindLinkStart(*ToLobby.Path) != INDEX_NONE) {
			OutFailure = ECrowdPathFailure::NoPathToLobby;
			return false;
		}
		Result = MoveTemp(ToLobby);
		if (OutLeg) *OutLeg = Leg;
		return true;
	}

	// What a path search for an agent needs: its navigation data, where it starts on it and the filter of its costs
	struct FSearch {
		const ANavigationData* NavData{};
		FVector Start{};
		FSharedConstNavQueryFilter Filter;
	};

	bool PrepareSearch(UWorld& World, UNavigationSystemV1& NavSys, const FNavAgentProperties& AgentProps, const FVector& Start, FMassEntityHandle Entity,
		const FCrowdRoutePreference* RoutePreference, bool bThroughZones, FSearch& Out) {
		Out.NavData = NavSys.GetNavDataForProps(AgentProps, Start);
		if (!Out.NavData) return false;
		// An agent can be off the navmesh, e.g. inside a wall placed on top of it: start from the nearest walkable point
		FNavLocation StartOnNav;
		Out.Start = NavSys.ProjectPointToNavigation(Start, StartOnNav, ControllerPath::AgentProjectExtent, Out.NavData) ? StartOnNav.Location : Start;
		// Smart pathing: the path that costs this agent least (its time, effort, queues and crowds, by its personality) rather than
		// the shortest, if it has a preference. Not one queuing at or let into a gate: it stays in its queue, which planning again
		// mustn't send to another gantry every time the costs shift (ChooseOtherGate moves it when that's worth it to it)
		UCrowdZoneSubsystem* Zones{ World.GetSubsystem<UCrowdZoneSubsystem>() };
		if (RoutePreference && bThroughZones && Zones && !Zones->IsAtGate(Entity)) Out.Filter = Zones->MakeAgentQueryFilter(*Out.NavData, *RoutePreference, Entity, Out.Start);
		return true;
	}
}

bool UBaseControllerProcessor::RequestPath(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, const FVector& End,
	float AgentRadius, float AgentHeight, float DesiredSpeed,
	FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath, FMassMoveTargetFragment& MoveTarget,
	const FCrowdLanePreference& LanePreference, FMassEntityHandle Entity, bool bThroughZones,
	const FCrowdRoutePreference* RoutePreference, CrowdLift::FLeg* OutLiftLeg, bool bKeepOutOfZones, ECrowdPathFailure* OutFailure) {

	// Every way out with no path says why (diagnostics only)
	ECrowdPathFailure Failure{ ECrowdPathFailure::None };
	ON_SCOPE_EXIT{ if (OutFailure) *OutFailure = Failure; };
	const auto Fail = [&Failure](ECrowdPathFailure Why) {
		Failure = Why;
		return false;
	};

	// Mirrors FMassNavMeshPathFollowTask::RequestPath, without needing a StateTree
	const FNavAgentProperties AgentProps(AgentRadius, AgentHeight);
	ControllerSearch::FSearch Search;
	if (!ControllerSearch::PrepareSearch(World, NavSys, AgentProps, Start, Entity, RoutePreference, bThroughZones, Search)) return Fail(ECrowdPathFailure::NoNavmesh);
	const ANavigationData* NavData{ Search.NavData };
	const FVector PathStart{ Search.Start };
	const FSharedConstNavQueryFilter AgentFilter{ Search.Filter };
	UCrowdZoneSubsystem* Zones{ World.GetSubsystem<UCrowdZoneSubsystem>() };
	FVector RouteEnd{ End };
	const FPathFindingQuery Query(&NavSys, *NavData, PathStart, RouteEnd, AgentFilter);
	FPathFindingResult Result{ NavData->FindPath(AgentProps, Query) };
	if (!Result.IsSuccessful()) return Fail(ECrowdPathFailure::NoPath);
	// A goal inside a way it may not take costs FLT_MAX to reach (Detour doesn't skip a goal's step): no path
	if (ControllerSearch::IsForbiddenCost(Result.Path->GetCost())) return Fail(ECrowdPathFailure::GoalForbidden);

	// A path over a lift's link is cut at its lobby, or is no route
	ECrowdPathFailure LiftFailure{ ECrowdPathFailure::None };
	if (!ControllerSearch::CutAtLiftLink(World, NavSys, *NavData, AgentProps, PathStart, AgentFilter, Result, RouteEnd, OutLiftLeg, LiftFailure)) return Fail(LiftFailure);

	Result.Path->RemoveOverlappingPoints(FNavCorridor::OverlappingPointTolerance);
	if (Result.Path->GetPathPoints().Num() < 2) return Fail(ECrowdPathFailure::PathTooShort);

	CachedPath.NavPath = Result.Path;
	CachedPath.PathSource = EMassNavigationPathSource::NavMesh;
	CachedPath.Corridor = MakeShared<FNavCorridor>();

	FNavCorridorParams CorridorParams;
	CorridorParams.SetFromWidth(ControllerPath::CorridorWidth);
	CorridorParams.PathOffsetFromBoundaries = ControllerPath::OffsetFromBoundaries;
	// Through corridor zones along their lanes (hybrid navigation); without zones, the navmesh path as it is
	FCrowdRouteAgent RouteAgent{ AgentProps, DesiredSpeed, LanePreference, Entity };
	RouteAgent.bPathByCost = AgentFilter.IsValid();
	RouteAgent.CostFilter = AgentFilter;
	FNavPathSharedPtr RoundPath;
	const ECrowdRouteResult Route{ bThroughZones && Zones && Zones->GetNumZones() > 0
		? Zones->BuildRoute(*NavData, RouteAgent, *CachedPath.NavPath, RouteEnd, CorridorParams, *CachedPath.Corridor, RoundPath)
		: ECrowdRouteResult::NoRoute };
	// Its way is through a zone closed to it with no way round: no path for now (Walk To Destination fails, Retry waits)
	if (Route == ECrowdRouteResult::Blocked) return Fail(ECrowdPathFailure::ZoneClosed);
	if (Route == ECrowdRouteResult::NoRoute) {
		bool bCorridorBuilt{ false };
		// A walk that must not cross a lane-only zone: round them all, or no path
		if (bKeepOutOfZones && Zones && Zones->GetNumZones() > 0) {
			FSharedConstNavQueryFilter KeepFilter;
			const FNavPathSharedPtr Kept{ Zones->KeepOutOfZones(*NavData, AgentProps, CachedPath.NavPath, KeepFilter) };
			if (!Kept) return Fail(ECrowdPathFailure::NoWayOutsideZones);
			if (Kept != CachedPath.NavPath) {
				Kept->RemoveOverlappingPoints(FNavCorridor::OverlappingPointTolerance);
				CachedPath.NavPath = Kept;
				// Its corridor with the filter that found it, or its portals can spread over the zones
				CachedPath.Corridor->BuildFromPath(*Kept, KeepFilter, CorridorParams);
				bCorridorBuilt = true;
			}
		}
		// No lane to plan: the corridor round the path keeps out of the lane-only zones, which it was searched round, not through
		if (bCorridorBuilt) {}
		else if (Zones) Zones->BuildCorridorKeepingOut(*CachedPath.Corridor, *CachedPath.NavPath, Zones->MakeCorridorFilter(*NavData, *CachedPath.NavPath), CorridorParams);
		else CachedPath.Corridor->BuildFromPath(*CachedPath.NavPath, NavData->GetDefaultQueryFilter(), CorridorParams);
	} else if (RoundPath) {
		// It goes round a closed zone (or to a spot beside it to wait): that's its navmesh path now
		CachedPath.NavPath = RoundPath;
	}
	// The short path needs at least two portals
	if (!CachedPath.Corridor->IsValid()) return Fail(ECrowdPathFailure::NoCorridor);

	StartShortPath(CachedPath, ShortPath, 10.f);

	MoveTarget.DesiredSpeed.Set(DesiredSpeed);
	MoveTarget.CreateNewAction(EMassMovementAction::Move, World);
	return true;
}

void UBaseControllerProcessor::EstimatePathCosts(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, TConstArrayView<FVector> Ends,
	float AgentRadius, float AgentHeight, FMassEntityHandle Entity, const FCrowdRoutePreference& RoutePreference, TArray<double>& OutCosts) {
	OutCosts.Init(-1., Ends.Num());
	ControllerSearch::FSearch Search;
	if (!ControllerSearch::PrepareSearch(World, NavSys, FNavAgentProperties(AgentRadius, AgentHeight), Start, Entity, &RoutePreference, true, Search)) return;
	for (int32 i{}; i < Ends.Num(); ++i) {
		const FPathFindingQuery Query(&NavSys, *Search.NavData, Search.Start, Ends[i], Search.Filter);
		const FPathFindingResult Result{ Search.NavData->FindPath(FNavAgentProperties(AgentRadius, AgentHeight), Query) };
		// Only a path that gets there: a partial one ends short (and cheap) wherever the search could reach, such as a destination
		// only reachable through a zone it may not take
		if (!Result.IsSuccessful() || !Result.Path.IsValid() || Result.Path->IsPartial()) continue;
		const double Cost{ double(Result.Path->GetCost()) };
		// A step Detour is not asked to skip but costs FLT_MAX (a goal inside a forbidden way) is no cost to compare
		if (!ControllerSearch::IsForbiddenCost(Cost)) OutCosts[i] = Cost;
	}
}

void UBaseControllerProcessor::ExplainPath(UWorld& World, UNavigationSystemV1& NavSys, const FVector& Start, const FVector& End, float AgentRadius,
	float AgentHeight, const FCrowdRoutePreference& Preference, FCrowdRouteExplanation& Out) {
	Out = FCrowdRouteExplanation();
	const FNavAgentProperties AgentProps(AgentRadius, AgentHeight);
	ControllerSearch::FSearch Search;
	// No agent: no claims of its own to leave out, and never "at a gate"
	if (!ControllerSearch::PrepareSearch(World, NavSys, AgentProps, Start, FMassEntityHandle(), &Preference, true, Search)) {
		Out.Failure = ECrowdPathFailure::NoNavmesh;
		return;
	}
	const ANavigationData& NavData{ *Search.NavData };
	UCrowdZoneSubsystem* ZoneSubsystem{ World.GetSubsystem<UCrowdZoneSubsystem>() };
	FNavLocation Projected;
	Out.bStartOnNavmesh = NavSys.ProjectPointToNavigation(Start, Projected, ControllerPath::AgentProjectExtent, &NavData);
	Out.Start = Search.Start;
	Out.bEndOnNavmesh = NavSys.ProjectPointToNavigation(End, Projected, ControllerPath::WaypointProjectExtent, &NavData);
	Out.End = Out.bEndOnNavmesh ? Projected.Location : End;
	Out.bCostSearch = Search.Filter.IsValid();

	const auto FindPathWith = [&](const FSharedConstNavQueryFilter& Filter) {
		return NavData.FindPath(AgentProps, FPathFindingQuery(&NavSys, NavData, Out.Start, Out.End, Filter));
	};
	// A whole path, at a cost that isn't a forbidden goal's
	const auto ReachesGoal = [](const FPathFindingResult& Result) {
		return Result.IsSuccessful() && !Result.IsPartial() && !ControllerSearch::IsForbiddenCost(Result.Path->GetCost());
	};

	const FPathFindingResult SearchResult{ FindPathWith(Search.Filter) };
	if (SearchResult.IsSuccessful() && SearchResult.Path.IsValid()) {
		for (const FNavPathPoint& Point : SearchResult.Path->GetPathPoints()) Out.Points.Add(Point.Location);
		Out.Length = SearchResult.Path->GetLength();
		Out.Cost = SearchResult.Path->GetCost();
	}
	if (!SearchResult.IsSuccessful()) Out.Failure = ECrowdPathFailure::NoPath;
	else if (SearchResult.IsPartial()) Out.Failure = ECrowdPathFailure::PartialPath;
	else if (ControllerSearch::IsForbiddenCost(Out.Cost)) Out.Failure = ECrowdPathFailure::GoalForbidden;
	else {
		// Over a lift's link: cut at the lobby as a route is (on a copy: the whole path is what's explained), which may fail
		FPathFindingResult RouteToLobby{ SearchResult };
		FVector RouteEnd{ Out.End };
		ECrowdPathFailure LiftFailure{ ECrowdPathFailure::None };
		if (!ControllerSearch::CutAtLiftLink(World, NavSys, NavData, AgentProps, Out.Start, Search.Filter, RouteToLobby, RouteEnd, &Out.Lift, LiftFailure)) Out.Failure = LiftFailure;
		Out.bReached = Out.Failure == ECrowdPathFailure::None;
	}
	// The lift a path rides is said even when it can't be taken (the cut failed, or the path falls short after it)
	if (!Out.Lift.IsValid() && SearchResult.Path.IsValid()) {
		const int32 LinkStart{ ControllerSearch::FindLinkStart(*SearchResult.Path) };
		const UCrowdLiftSubsystem* Lifts{ World.GetSubsystem<UCrowdLiftSubsystem>() };
		if (LinkStart != INDEX_NONE && Lifts && Out.Points.IsValidIndex(LinkStart + 1)) Lifts->FindLeg(Out.Points[LinkStart], Out.Points[LinkStart + 1], Out.Lift);
	}

	// The zones its path runs along, in order (each once)
	const auto FindZoneRuns = [&]() {
		Out.ZoneRuns.Reset();
		if (!ZoneSubsystem || Out.Points.Num() < 2) return;
		constexpr int32 MaxZones{ 32 };
		TArray<int32> Seen;
		FCrowdZoneHit Hit;
		while (Seen.Num() < MaxZones && ZoneSubsystem->FindZoneHit(Out.Points, Seen, Hit)) {
			Seen.Add(Hit.ZoneId);
			Out.ZoneRuns.Add({ Hit.ZoneId, Hit.Run.Direction, ZoneSubsystem->IsAgainstFlow(Hit.ZoneId, Hit.Run.Direction),
				ZoneSubsystem->IsFlowMandatory(Hit.ZoneId), ZoneSubsystem->GetZoneKinds(Hit.ZoneId) });
		}
	};
	FindZoneRuns();

	// Without the agent's cost filter (smart pathing off) the search knew no zone rules, but routes still keep them: BuildRoute closes a zone of
	// a kind it never uses, and one it would go through against a mandatory flow, and goes round it (or there is no route). So does the check,
	// as many times as a route may (FCrowdRouteTuning::MaxClosedZonesPerRoute)
	if (Out.bReached && !Out.bCostSearch && ZoneSubsystem) {
		TArray<int32> Closed;
		bool bClosedForKind{ false }, bClosedForFlow{ false };
		for (int32 Attempt{}; Attempt <= UCrowdLaneSettings::Get().Routes.MaxClosedZonesPerRoute; ++Attempt) {
			const int32 ClosedBefore{ Closed.Num() };
			for (const FCrowdRouteZoneRun& Run : Out.ZoneRuns) {
				const bool bBlockedKind{ EnumHasAnyFlags(Run.Kinds, Preference.BlockedZones) };
				const bool bAgainstMandatoryFlow{ Run.bAgainstFlow && Run.bFlowMandatory };
				if (!bBlockedKind && !bAgainstMandatoryFlow) continue;
				bClosedForKind |= bBlockedKind;
				bClosedForFlow |= bAgainstMandatoryFlow;
				Closed.AddUnique(Run.ZoneId);
			}
			if (Closed.Num() == ClosedBefore) return;
			const FNavPathSharedPtr Round{ ZoneSubsystem->FindPathRoundZones(NavData, AgentProps, Out.Start, Out.End, Closed) };
			if (!Round) break;
			Out.Points.Reset();
			for (const FNavPathPoint& Point : Round->GetPathPoints()) Out.Points.Add(Point.Location);
			Out.Length = Round->GetLength();
			Out.Cost = Round->GetCost();
			FindZoneRuns();
		}
		Out.bReached = false;
		Out.Failure = ECrowdPathFailure::ZoneClosed;
		Out.bReachedWithoutBlockedZones = bClosedForKind && !bClosedForFlow;
		Out.bReachedIgnoringZoneRules = true;
		return;
	}
	if (Out.bReached) return;

	// Which of its rules stands in the way: its blocked kinds of zone, any zone's rules (mandatory flows), or none (not connected)
	if (Out.bCostSearch && ZoneSubsystem && Preference.BlockedZones != ECrowdZoneKind::None) {
		FCrowdRoutePreference Unblocked{ Preference };
		Unblocked.BlockedZones = ECrowdZoneKind::None;
		Unblocked.bDisabled = false;
		Out.bReachedWithoutBlockedZones = ReachesGoal(FindPathWith(ZoneSubsystem->MakeAgentQueryFilter(NavData, Unblocked, FMassEntityHandle(), Out.Start)));
	}
	Out.bReachedIgnoringZoneRules = Out.bCostSearch ? ReachesGoal(FindPathWith(nullptr)) : ReachesGoal(SearchResult);
}

void UBaseControllerProcessor::StartShortPath(FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath,
	float EndReachedDistance) {
	ShortPath.RequestShortPath(CachedPath.Corridor, /*NavCorridorStartIndex*/0, /*NumLeadingPoints*/0, EndReachedDistance);
	CachedPath.NavPathNextStartIndex = (uint16)FMath::Max(
		ShortPath.NumPoints - FMassNavMeshShortPathFragment::NumPointsBeyondUpdate - FMassNavMeshCachedPathFragment::NumLeadingPoints, 0);
}

void UBaseControllerProcessor::ContinuePath(float AgentRadius, FMassNavMeshCachedPathFragment& CachedPath, FMassNavMeshShortPathFragment& ShortPath) {
	ShortPath.RequestShortPath(CachedPath.Corridor, CachedPath.NavPathNextStartIndex, FMassNavMeshCachedPathFragment::NumLeadingPoints, 10.f);
	CachedPath.NavPathNextStartIndex += (uint16)FMath::Max(ShortPath.NumPoints - FMassNavMeshShortPathFragment::NumPointsBeyondUpdate - FMassNavMeshCachedPathFragment::NumLeadingPoints, 0);
}

