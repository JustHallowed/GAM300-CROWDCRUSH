#include "WalkToDestinationTask.h"
#include "BaseControllerProcessor.h"
#include "BaseWaypoint.h"
#include "CrowdAgentFragment.h"
#include "CrowdAgentDiagnostics.h"
#include "CrowdLaneSettings.h"
#include "CrowdLiftSubsystem.h"
#include "CrowdPassing.h"
#include "CrowdQueueOwner.h"
#include "CrowdDwellFacts.h"
#include "CrowdHesitate.h"
#include "CrowdRouteChoice.h"
#include "CrowdRoutePreference.h"
#include "CrowdStuckCause.h"
#include "CrowdZoneSubsystem.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavigationSubsystem.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassNavMeshNavigationUtils.h"
#include "NavigationSystem.h"
#include "StateTreeLinker.h"
#include "WaypointHandlerSubsystem.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeExecutionContext.h"
#include "MassSignalSubsystem.h"

// Where walking agents are declared stuck (Verbose: log LogCrowdStuck Verbose): position, distance from the goal, and what it was stuck on (CrowdStuckCause), to find jams
DEFINE_LOG_CATEGORY_STATIC(LogCrowdStuck, Log, All);

namespace {
	// The leg a walking agent's instance data holds
	CrowdLift::FLeg LegOf(const FWalkToDestinationInstanceData& Data) {
		CrowdLift::FLeg Leg;
		Leg.LiftId = Data.LegLiftId;
		Leg.FromStop = Data.LegFromStop;
		Leg.ToStop = Data.LegToStop;
		Leg.Lobby = Data.LegLobby;
		return Leg;
	}

	// How soon after joining a lift's queue the agent's StateTree looks again (so the tree goes on to the Queue state at once)
	constexpr float LobbyLookSeconds{ 0.05f };
}

bool FWalkToDestinationTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(WaypointsHandle);
	return Super::Link(Linker);
}

void FWalkToDestinationTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Super::GetDependencies(Builder);
	// The lift subsystem (a route's lift leg: AskToBoard, BoardPlanned, CancelRide) is read through the world, not declared: it is a game-thread
	// subsystem as the zone subsystem is, and declaring that one is what keeps ST_Crowd on the game thread
	// Read for re-plans (GetNavVersion); route planning reads zones and writes lane claims (RequestPath). Both are
	// game-thread subsystems, so declaring them keeps ST_Crowd's processor on the game thread. Declarations are compiled
	// into the StateTree asset: recompile and save ST_Crowd after changing them
	Builder.AddReadOnly<UWaypointHandlerSubsystem>();
	Builder.AddReadWrite<UCrowdZoneSubsystem>();
}

bool FWalkToDestinationTask::IsAtDestination(FStateTreeExecutionContext& Context) const {
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	if (!Crowd.TargetWaypoint.IsValid()) return false;

	ABaseWaypoint* TargetWaypoint{ Cast<ABaseWaypoint>(Crowd.TargetWaypoint.Get()) };
	return TargetWaypoint && (Crowd.bArrivedInCrowd || TargetWaypoint->IsWithin(Context.GetExternalData(TransformHandle).GetTransform().GetLocation(), Crowd.Destination));
}

FCrowdRoutePreference FWalkToDestinationTask::MakeRoutePreference(FStateTreeExecutionContext& Context) const {
	return FCrowdRoutePreference::FromAgent(Context.GetExternalData(CrowdHandle), GetWalkSpeed(Context), UCrowdLaneSettings::Get());
}

bool FWalkToDestinationTask::RequestPath(FStateTreeExecutionContext& Context, ECrowdPathFailure& OutFailure) const {
	UWorld* World{ Context.GetWorld() };
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	if (!World || !NavSys) {
		OutFailure = ECrowdPathFailure::NoNavmesh;
		return false;
	}

	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	// Remember what this attempt was for even if it fails: Tick only tries again once one of them changes
	Data.PathDestination = Crowd.Destination;
	Data.PathNavVersion = Context.GetExternalData(WaypointsHandle).GetNavVersion();

	FMassMoveTargetFragment& MoveTarget{ Context.GetExternalData(MoveTargetHandle) };
	const float Speed{ GetWalkSpeed(Context) };

	// How it goes through lane zones, from its personality (Defiance: whether it goes against a zone's flow; Pace and
	// Patience: whether it walks on belts or stands)
	const FCrowdLanePreference LanePreference{ FCrowdLanePreference::FromPersonality(GetTraits(Context), UCrowdLaneSettings::Get().Flow,
		UCrowdLaneSettings::Get().Belts) };
	const FMassEntityHandle Entity{ GetEntity(Context) };

	// Smart pathing: its path is the one that costs it least (CrowdRoutePreference.h), found by its own path search
	const FCrowdRoutePreference RoutePreference{ MakeRoutePreference(Context) };

	// A route by a lift ends at its lobby (Leg: the lift and the stops): at the end of the path the agent asks to board
	CrowdLift::FLeg Leg;
	const bool bFound{ UBaseControllerProcessor::RequestPath(*World, *NavSys,
		Context.GetExternalData(TransformHandle).GetTransform().GetLocation(), Crowd.Destination,
		Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(AgentHeightHandle).Height, Speed,
		Context.GetExternalData(CachedPathHandle), Context.GetExternalData(ShortPathHandle), MoveTarget, LanePreference, Entity, true,
		&RoutePreference, &Leg, /*bKeepOutOfZones*/ false, &OutFailure) };
	Data.bLiftLeg = bFound && Leg.IsValid();
	Data.bLiftCalled = false;
	if (Data.bLiftLeg) {
		Data.LegLiftId = Leg.LiftId;
		Data.LegFromStop = Leg.FromStop;
		Data.LegToStop = Leg.ToStop;
		Data.LegLobby = Leg.Lobby;
	}
	return bFound;
}

void FWalkToDestinationTask::NoteFailure(FStateTreeExecutionContext& Context, ECrowdPathFailure Reason) const {
	UCrowdAgentDiagnostics::NoteFailureIn(Context.GetWorld(), GetEntity(Context), Reason, Context.GetExternalData(TransformHandle).GetTransform().GetLocation());
}

void FWalkToDestinationTask::NoteStuck(FStateTreeExecutionContext& Context, const FVector& Location) const {
	UWorld* World{ Context.GetWorld() };
	if (!World) return;
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	const FCrowdPassingTuning& Passing{ UCrowdLaneSettings::Get().Passing };

	// Where it means to go; a stuck agent may have stopped meaning to: then the way its path faces, else the way to its goal
	const FMassMoveTargetFragment& MoveTarget{ Context.GetExternalData(MoveTargetHandle) };
	FVector Forward{ CrowdPassing::IntendedVelocity(MoveTarget).GetSafeNormal2D() };
	if (Forward.IsNearlyZero()) Forward = MoveTarget.Forward.GetSafeNormal2D();
	if (Forward.IsNearlyZero()) Forward = (Crowd.Destination - Location).GetSafeNormal2D();
	const float Radius{ Context.GetExternalData(AgentRadiusHandle).Radius };
	// As far ahead as passing looks for a slow agent
	const float Reach{ Passing.MinReachCm };

	// The others in passing's box ahead of it, on its floor (the grid is flat; being stuck is rare: one grid query and a view per neighbour)
	TArray<FCrowdStuckNeighbour, TInlineAllocator<16>> Neighbours;
	if (const UMassNavigationSubsystem* Navigation{ World->GetSubsystem<UMassNavigationSubsystem>() }; Navigation && !Forward.IsNearlyZero()) {
		TArray<FMassNavigationObstacleItem, TInlineAllocator<16>> Items;
		Navigation->GetObstacleGrid().Query(CrowdPassing::LookAheadBox(Location, Forward, Reach, CrowdPassing::HalfWidthFor(Radius, Passing)), Items);
		FMassEntityManager& EntityManager{ static_cast<FMassStateTreeExecutionContext&>(Context).GetEntityManager() };
		const FMassEntityHandle Self{ GetEntity(Context) };
		const double FloorTolerance{ double(UCrowdLaneSettings::Get().Layout.FloorTolerance) };
		for (const FMassNavigationObstacleItem& Item : Items) {
			if (Item.Entity == Self) continue;
			const FMassEntityView Other{ FMassEntityView::TryMakeView(EntityManager, Item.Entity) };
			if (!Other.IsValid()) continue;
			const FTransformFragment* OtherTransform{ Other.GetFragmentDataPtr<FTransformFragment>() };
			const FMassMoveTargetFragment* OtherMoveTarget{ Other.GetFragmentDataPtr<FMassMoveTargetFragment>() };
			if (!OtherTransform || !OtherMoveTarget) continue;
			const FVector Offset{ OtherTransform->GetTransform().GetLocation() - Location };
			if (FMath::Abs(Offset.Z) > FloorTolerance) continue;
			Neighbours.Add({ Offset, CrowdPassing::IntendedVelocity(*OtherMoveTarget) });
		}
	}
	// Ranked by who physically blocks it, not by passing's wider width
	const ECrowdStuckBlocker Blocker{ CrowdStuckCause::ClassifyBlocker(Forward, Neighbours, Reach, CrowdStuckCause::BodyHalfWidth(Radius), Passing) };
	const UCrowdQueueDirectory* Queues{ World->GetSubsystem<UCrowdQueueDirectory>() };
	const float ClearCm{ Queues ? Queues->GetKeepClearDistance(Location) : CrowdDwell::NoneNear };
	const ECrowdStuckPlace Place{ CrowdStuckCause::ClassifyPlace(ClearCm, UCrowdLaneSettings::Get().Dwell.KeepClearCm) };

	UE_LOG(LogCrowdStuck, Verbose, TEXT("Agent stuck at %s, %.0f cm from its goal %s: %s, %s (%s from a place kept clear)"), *Location.ToCompactString(),
		FVector::Dist2D(Location, Crowd.Destination), *Crowd.Destination.ToCompactString(), CrowdStuckCause::NameOf(Place), CrowdStuckCause::NameOf(Blocker),
		ClearCm < CrowdDwell::NoneNear ? *FString::Printf(TEXT("%.0f cm"), ClearCm) : TEXT("none near"));
	if (UCrowdAgentDiagnostics* Diagnostics{ World->GetSubsystem<UCrowdAgentDiagnostics>() }) Diagnostics->NoteStuck(Place, Blocker);
}

void FWalkToDestinationTask::PreCallLift(FStateTreeExecutionContext& Context) const {
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	if (!Data.bLiftLeg) return;
	const double Distance{ FVector::Dist2D(Context.GetExternalData(TransformHandle).GetTransform().GetLocation(), Data.LegLobby) };
	if (Distance > double(UCrowdLaneSettings::Get().Lift.PreCallDistanceCm)) return;
	// Asked at every progress check: the cabin comes, and the doors wait only for an agent a few seconds from the lobby
	const double DoorsWaitDistanceCm{ double(UCrowdLaneSettings::Get().Lift.DoorsWaitDistanceCm) };
	if (UCrowdLiftSubsystem* Lifts{ UWorld::GetSubsystem<UCrowdLiftSubsystem>(Context.GetWorld()) }) {
		Lifts->PreCall(GetEntity(Context), Data.LegLiftId, Data.LegFromStop, Distance <= DoorsWaitDistanceCm);
		Data.bLiftCalled = true;
	}
}

bool FWalkToDestinationTask::TryHesitate(FStateTreeExecutionContext& Context, FInstanceDataType& Data, const FVector& Location) const {
	const FCrowdHesitateTuning& Hesitate{ UCrowdLaneSettings::Get().Hesitate };
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	UWorld* World{ Context.GetWorld() };
	// Off, trying to get somewhere after a failed walk, in a hurry (it does not stop to look), or already stopped: no
	if (!Hesitate.bEnabled || !World || Crowd.bLastWalkFailed || Data.HesitateUntil >= 0. || IsHurried(Context)) return false;
	const FMassEntityHandle Agent{ GetEntity(Context) };
	// The choice point it is heading for: the nearest lane-only zone of its route, else the lobby of its lift. A zone's distance is from its strip's edge, a
	// lobby's from the lobby's own point (it has no strip), so the band is a little nearer to a lobby's queue than to a zone's
	FCrowdChoicePoint Point;
	float Distance{ 0.f };
	const UCrowdZoneSubsystem* Zones{ World->GetSubsystem<UCrowdZoneSubsystem>() };
	if (!(Zones && Zones->GetChoicePointAhead(Agent, Location, Point, Distance))) {
		if (!Data.bLiftLeg || Data.bOnLift) return false;
		Point = FCrowdChoicePoint::Lift(Data.LegLiftId);
		Distance = float(FVector::Dist2D(Location, Data.LegLobby));
	}
	// Not in the places Dwell would not stand in (the queue's room, a crowd it can't stand in)
	const FCrowdDwellTuning& Dwell{ UCrowdLaneSettings::Get().Dwell };
	const CrowdDwell::FWeights Weights{ CrowdDwell::WeightsFor(Dwell, Crowd.Personality.Curiosity, Crowd.Personality.Pace, Crowd.Personality.Patience) };
	const CrowdDwell::FSpotFacts Here{ CrowdDwellFacts::Gather(*World, Location, Location, /*bIsOwnPlace*/ true) };
	// Its rolls are hashes of its seed and the point (nothing drawn from its random stream): the same each time it looks at this point, in a replay too
	const int32 Key{ Point.HashKey() };
	const float ChanceRoll{ float(CrowdRouteChoice::HashUnit(Crowd.DecisionSeed, Key)) };
	const float PauseRoll{ float(CrowdRouteChoice::HashUnit(Crowd.DecisionSeed, Key ^ 0x5bd1e995)) };
	const CrowdHesitate::FDecision Decision{ CrowdHesitate::Decide(Hesitate, Data.RolledChoicePoints.Contains(Point), Distance, CrowdDwell::IsAdmissible(Here, Weights, Dwell),
		Crowd.Personality.Nervousness, Here.DensityPerM2, Weights.DensityTolerance, ChanceRoll, PauseRoll) };
	// Its look at this point is used up, whatever came of it (a short list: it forgets the oldest)
	if (Decision.bRolled) {
		constexpr int32 MaxRemembered{ 8 };
		if (Data.RolledChoicePoints.Num() >= MaxRemembered) Data.RolledChoicePoints.RemoveAt(0);
		Data.RolledChoicePoints.Add(Point);
	}
	if (!Decision.bStops) return false;
	// It stops and looks; planning again afterwards is its second look at the choice
	Data.HesitateUntil = World->GetTimeSeconds() + double(Decision.PauseSeconds);
	Data.StuckChecks = 0;
	Stand(Context);
	WakeIn(Context, Decision.PauseSeconds);
	return true;
}

bool FWalkToDestinationTask::FollowLift(FStateTreeExecutionContext& Context, EStateTreeRunStatus& OutStatus) const {
	UCrowdLiftSubsystem* Lifts{ UWorld::GetSubsystem<UCrowdLiftSubsystem>(Context.GetWorld()) };
	if (!Lifts) return false;
	const FMassEntityHandle Agent{ GetEntity(Context) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	const auto Boarded = [&]() {
		// It stands: the lift moves it. Nothing steers or checks it until it is let go
		Data.bOnLift = true;
		Stand(Context);
		OutStatus = EStateTreeRunStatus::Running;
		return true;
	};
	switch (Lifts->GetLegStep(Agent)) {
		case CrowdLift::ELegStep::NotOnALift:
			return false;
		case CrowdLift::ELegStep::Riding:
			return Boarded();
		case CrowdLift::ELegStep::Board:
			if (Lifts->BoardPlanned(Agent, GetWalkSpeed(Context))) return Boarded();
			// The cabin filled up first: it asks again from the queue's start
			Lifts->CancelRide(Agent);
			return false;
		case CrowdLift::ELegStep::Queued:
			// The Queue state has it (it is signalled as its place moves and when it is let in). Not reached in practice: the Queue state ends
			// when it is let in or gives up, and giving up cancels the ride
			OutStatus = EStateTreeRunStatus::Running;
			return true;
		case CrowdLift::ELegStep::Ask: {
			// It has a ride but is in no queue (let in and not aboard in time, or put back at its lobby): it asks again from where it stands
			FCrowdPlannedRide Ride;
			if (!Lifts->GetRide(Agent, Ride)) return false;
			CrowdLift::FLeg Leg;
			Leg.LiftId = Ride.LiftId;
			Leg.FromStop = Ride.FromStop;
			Leg.ToStop = Ride.ToStop;
			OutStatus = AskAtLobby(Context, Leg);
			return true;
		}
	}
	return false;
}

EStateTreeRunStatus FWalkToDestinationTask::AskAtLobby(FStateTreeExecutionContext& Context, const CrowdLift::FLeg& Leg) const {
	UCrowdLiftSubsystem* Lifts{ UWorld::GetSubsystem<UCrowdLiftSubsystem>(Context.GetWorld()) };
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	const FMassEntityHandle Agent{ GetEntity(Context) };
	const double Now{ Context.GetWorld()->GetTimeSeconds() };
	const FCrowdLiftSetup* Setup{ Lifts ? Lifts->GetSetup(Leg.LiftId) : nullptr };
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };
	Data.bLiftLeg = false;
	if (Setup && Setup->Lobbies.IsValidIndex(Leg.FromStop)) {
		// Where it stands in the queue's frame: along the way in from the lobby (negative: back from it), and who it is
		FCrowdQueueAsk Ask;
		Ask.Along = FVector::DotProduct(Location - Setup->Lobbies[Leg.FromStop], Setup->InwardAt(Leg.FromStop).GetSafeNormal2D());
		Ask.PersonalSpace = Crowd.Personality.GetPersonalSpace(Context.GetExternalData(AgentRadiusHandle).Radius);
		Ask.Speed = GetWalkSpeed(Context);
		const FCrowdPersonality Traits{ GetTraits(Context) };
		Ask.Patience = Traits.Patience;
		Ask.Pace = Traits.Pace;
		Ask.Seed = GetTypeHash(Agent);
		Ask.Priority = Crowd.Personality.bDisabled ? CrowdLift::DisabledPriority : 0;
		FCrowdQueueSpot Spot;
		// Let in at once: aboard
		if (Lifts->AskToBoard(Agent, Leg, Ask, Spot) && Lifts->BoardPlanned(Agent, GetWalkSpeed(Context))) {
			Data.bOnLift = true;
			Stand(Context);
			return EStateTreeRunStatus::Running;
		}
		// Queued: the Queue state is its next (signalled so the tree looks at once)
		if (Lifts->IsQueuedForLift(Agent)) {
			WakeIn(Context, LobbyLookSeconds);
			return EStateTreeRunStatus::Running;
		}
	}
	// No lift to ask (it was removed or is out of service): as for a route that is refused, it tries again after a pause
	if (Lifts) Lifts->CancelRide(Agent);
	NoteFailure(Context, ECrowdPathFailure::NoLiftToAsk);
	Crowd.bLastWalkFailed = true;
	Crowd.NextRouteAttempt = Now + CrowdTuning::ByTrait(UCrowdLaneSettings::Get().Waiting.RouteRetryByPatience, GetTraits(Context).Patience);
	return EStateTreeRunStatus::Failed;
}

void FWalkToDestinationTask::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const {
	// Failed: it's still trying to get there (no Linger or Wander until it does); arrived: free to again
	if (Transition.CurrentRunStatus == EStateTreeRunStatus::Failed) Context.GetExternalData(CrowdHandle).bLastWalkFailed = true;
	else if (Transition.CurrentRunStatus == EStateTreeRunStatus::Succeeded) Context.GetExternalData(CrowdHandle).bLastWalkFailed = false;
	// Handing over to the Queue state (left still running, standing in a queue on its route): the queue it stands in keeps it (its claims and its place, the queue
	// is part of its route: letting go took it out of the queue, and Queue straight back to Walk, every frame), every other queue's owner lets go of it (a
	// lift's queue: the route's lane claims; a gantry's: the ride). Ended any other way, every owner lets go (one already aboard a lift stays aboard until it is let go)
	const FMassEntityHandle Entity{ GetEntity(Context) };
	if (const UCrowdQueueDirectory* Queues{ UWorld::GetSubsystem<UCrowdQueueDirectory>(Context.GetWorld()) }) {
		if (Transition.CurrentRunStatus == EStateTreeRunStatus::Running && Queues->IsQueued(Entity)) Queues->AbandonOtherQueues(Entity);
		else Queues->AbandonQueue(Entity);
	}
	// Arrived: it waits for no zone any more (failed, it still does: it's in Retry or on its way to its waiting spot)
	if (Transition.CurrentRunStatus == EStateTreeRunStatus::Succeeded) {
		if (UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(Context.GetWorld()) }) Zones->StopWaiting(Entity);
	}
}

EWalkProgress FWalkToDestinationTask::DecideProgress(float MovedSinceLastCheck, bool bWithinCrowdArrivalRadius, int32& InOutStuckChecks,
	int32 ChecksNeeded) {
	if (MovedSinceLastCheck >= MinProgress) {
		InOutStuckChecks = 0;
		return EWalkProgress::KeepWalking;
	}
	++InOutStuckChecks;
	// Near the waypoint at once: calling it arrived is harmless, and the agents behind it get the space sooner
	if (bWithinCrowdArrivalRadius) return EWalkProgress::ArrivedInCrowd;
	return InOutStuckChecks >= ChecksNeeded ? EWalkProgress::Stuck : EWalkProgress::KeepWalking;
}

void FWalkToDestinationTask::StartProgressCheck(FStateTreeExecutionContext& Context, bool bNewPath) const {
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	if (bNewPath) Data.StuckChecks = 0;
	Data.ProgressLocation = Context.GetExternalData(TransformHandle).GetTransform().GetLocation();
	Data.NextProgressCheckTime = Context.GetWorld()->GetTimeSeconds() + ProgressCheckInterval;

	// The tree only ticks when signalled: make sure it does when the check is due, even if nothing else happens
	WakeIn(Context, ProgressCheckInterval);
}

EStateTreeRunStatus FWalkToDestinationTask::ArriveInCrowd(FStateTreeExecutionContext& Context) const {
	Context.GetExternalData(CrowdHandle).bArrivedInCrowd = true;
	return EStateTreeRunStatus::Succeeded;
}

EStateTreeRunStatus FWalkToDestinationTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	if (!Context.GetExternalData(CrowdHandle).TargetWaypoint.IsValid()) {
		NoteFailure(Context, ECrowdPathFailure::NoTarget);
		return EStateTreeRunStatus::Failed;
	}
	// Back from the Queue state let in at a lift (or already aboard): its ride goes on
	EStateTreeRunStatus LiftStatus;
	if (FollowLift(Context, LiftStatus)) return LiftStatus;
	if (IsAtDestination(Context)) return EStateTreeRunStatus::Succeeded;
	return PlanOrWait(Context);
}

EStateTreeRunStatus FWalkToDestinationTask::PlanOrWait(FStateTreeExecutionContext& Context) const {
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	const double Now{ Context.GetWorld()->GetTimeSeconds() };
	// Refused a moment ago: the rest of that pause first (signalled when it's over)
	if (Now < Crowd.NextRouteAttempt) {
		if (!Data.bWaitingToPlan) {
			Data.bWaitingToPlan = true;
			WakeIn(Context, float(Crowd.NextRouteAttempt - Now));
		}
		return EStateTreeRunStatus::Running;
	}
	Data.bWaitingToPlan = false;
	if (ECrowdPathFailure Failure{ ECrowdPathFailure::None }; !RequestPath(Context, Failure)) {
		// No route now (no path, a zone closed to it): still trying to get there, not before a pause
		NoteFailure(Context, Failure);
		Crowd.bLastWalkFailed = true;
		Crowd.NextRouteAttempt = Now + CrowdTuning::ByTrait(UCrowdLaneSettings::Get().Waiting.RouteRetryByPatience, GetTraits(Context).Patience);
		return EStateTreeRunStatus::Failed;
	}
	PreCallLift(Context);
	StartProgressCheck(Context, /*bNewPath*/ true);
	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FWalkToDestinationTask::Tick(FStateTreeExecutionContext& Context, const float) const {
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };

	// The waypoint was deleted: give up, the state tree claims the step's target again
	ABaseWaypoint* TargetWaypoint{ Cast<ABaseWaypoint>(Crowd.TargetWaypoint.Get()) };
	if (!TargetWaypoint) {
		NoteFailure(Context, ECrowdPathFailure::NoTarget);
		return EStateTreeRunStatus::Failed;
	}

	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	// Aboard a lift: nothing to steer or check until the lift lets it go. Let go at its stop it plans again from there; put back at its lobby (the cabin
	// left without it) it has its ride still and asks again
	if (Data.bOnLift) {
		const UCrowdLiftSubsystem* Lifts{ UWorld::GetSubsystem<UCrowdLiftSubsystem>(Context.GetWorld()) };
		if (Lifts && Lifts->GetLegStep(GetEntity(Context)) == CrowdLift::ELegStep::Riding) return EStateTreeRunStatus::Running;
		Data.bOnLift = false;
		EStateTreeRunStatus LiftStatus;
		if (FollowLift(Context, LiftStatus)) return LiftStatus;
		return PlanOrWait(Context);
	}

	// Stopped to look at a choice point: it waits out its pause, then plans again (the second look)
	if (Data.HesitateUntil >= 0.) {
		const double Now{ Context.GetWorld()->GetTimeSeconds() };
		if (Now < Data.HesitateUntil) {
			WakeIn(Context, float(Data.HesitateUntil - Now));
			return EStateTreeRunStatus::Running;
		}
		Data.HesitateUntil = -1.;
		if (IsAtDestination(Context)) return EStateTreeRunStatus::Succeeded;
		return PlanOrWait(Context);
	}

	// Waiting out a refused route's pause: plan once it's over
	if (Data.bWaitingToPlan) {
		if (IsAtDestination(Context)) return EStateTreeRunStatus::Succeeded;
		return PlanOrWait(Context);
	}

	// The waypoint moved, the navmesh changed, or a zone on its route turned since the path was found: find a new one from
	// here
	UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(Context.GetWorld()) };
	const bool bZoneTurned{ Zones && Zones->TakeReplan(GetEntity(Context)) };
	if (bZoneTurned || !Crowd.Destination.Equals(Data.PathDestination, 1.f)
		|| Data.PathNavVersion != Context.GetExternalData(WaypointsHandle).GetNavVersion()) {
		if (IsAtDestination(Context)) return EStateTreeRunStatus::Succeeded;
		return PlanOrWait(Context);
	}

	// Barely moving (agents in the way, or pinned against a wall). Close to the waypoint it's as far as the crowd lets it
	// go: arrived. Further away and for a few checks in a row, fail: Retry waits, then it finds a new path. Queuing for a
	// full zone with a Max inside (a gantry taken) isn't stuck: it's waiting its turn
	const FMassEntityHandle Agent{ GetEntity(Context) };
	if (Context.GetWorld()->GetTimeSeconds() >= Data.NextProgressCheckTime) {
		// How it queues and gives up now: a hurried agent is less patient
		const FCrowdPersonality Traits{ GetTraits(Context) };
		// Waiting to get on an escalator: the belt keeps taking people, so it's given longer before it counts as stuck (a
		// real jam at the mouth still is, in the end)
		const bool bWaitingForBelt{ Zones && Zones->IsWaitingForBelt(Agent, Location) };
		const bool bQueuedAtGate{ !bWaitingForBelt && Zones && Zones->IsQueuedAtGate(Agent, Location, Traits.Patience) };
		// An unsure agent stops to look before a choice point (not one queuing or waiting for a belt: those are at it already)
		if (!bWaitingForBelt && !bQueuedAtGate && TryHesitate(Context, Data, Location)) return EStateTreeRunStatus::Running;
		if (bQueuedAtGate) {
			// Waiting its turn: its stuck count starts afresh once it walks on
			Data.StuckChecks = 0;
			// Another gantry it gets through sooner, by more than its patience lets it ignore: it goes there (still walking up to
			// a full queue; once in one, Queue At Gate looks)
			if (Zones->ChooseOtherGate(Agent, Location, Traits.Patience, GetWalkSpeed(Context), Crowd.Personality.GetBlockedZones())) return PlanOrWait(Context);
		}
		// (The look's own check is repeated inside; asking first is so the route preference isn't built for every walking agent every second)
		else if (!bWaitingForBelt && Zones && Zones->IsReconsiderLookDue(Agent, Context.GetWorld()->GetTimeSeconds())
			&& Zones->ShouldReconsiderRoute(Agent, Location, MakeRoutePreference(Context), Traits.Patience, Context.GetWorld()->GetTimeSeconds())) {
			// The queue it is heading for has grown since it chose: another way may cost it less now
			return PlanOrWait(Context);
		}
		else {
			switch (DecideProgress(float(FVector::Dist2D(Location, Data.ProgressLocation)),
				Crowd.bArrivedInCrowd || TargetWaypoint->IsWithinCrowdArrival(Location, Crowd.Destination), Data.StuckChecks,
				bWaitingForBelt ? UCrowdLaneSettings::Get().Belts.BeltQueueStuckChecks : StuckChecksNeeded)) {
				case EWalkProgress::ArrivedInCrowd: return ArriveInCrowd(Context);
				case EWalkProgress::Stuck:
					// Its next routes avoid the jam it's in (a zone, its lane), so it doesn't plan straight back into it
					if (Zones) Zones->ReportStuck(Agent, Location);
					NoteStuck(Context, Location);
					NoteFailure(Context, ECrowdPathFailure::Stuck);
					return EStateTreeRunStatus::Failed;
				case EWalkProgress::KeepWalking: break;
			}
		}
		// On the way to a lift: the cabin comes once the agent is near (checked each second), and near enough it joins the queue and walks to its own place
		// beside the doorway, not into the middle of the lobby
		PreCallLift(Context);
		if (Data.bLiftLeg && FVector::Dist2D(Location, Data.LegLobby) <= double(UCrowdLaneSettings::Get().Lift.QueueJoinDistanceCm)) return AskAtLobby(Context, LegOf(Data));
		StartProgressCheck(Context, /*bNewPath*/ false);
	}

	FMassNavMeshShortPathFragment& ShortPath{ Context.GetExternalData(ShortPathHandle) };
	if (!ShortPath.IsDone()) return EStateTreeRunStatus::Running;

	// Done with this stretch of a long path: request the next one
	if (ShortPath.bPartialResult) {
		UBaseControllerProcessor::ContinuePath(Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(CachedPathHandle), ShortPath);
		return EStateTreeRunStatus::Running;
	}

	// End of the path at a lift's lobby: it asks to board
	if (Data.bLiftLeg) return AskAtLobby(Context, LegOf(Data));

	// End of the path. Pushed off the spot by the crowd but close: arrived. Somewhere else (a partial path towards an
	// unreachable spot): fail so the state tree waits before trying again
	if (IsAtDestination(Context)) return EStateTreeRunStatus::Succeeded;
	if(TargetWaypoint->IsWithinCrowdArrival(Location, Crowd.Destination)) return ArriveInCrowd(Context);
	NoteFailure(Context, ECrowdPathFailure::EndOfPartialPath);
	return EStateTreeRunStatus::Failed;
}
