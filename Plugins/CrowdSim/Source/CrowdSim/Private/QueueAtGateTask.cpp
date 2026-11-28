#include "QueueAtGateTask.h"
#include "BaseControllerProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdLaneSettings.h"
#include "CrowdLiftSubsystem.h"
#include "CrowdZoneSubsystem.h"
#include "MassCommonFragments.h"
#include "MassMovementFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassNavMeshNavigationUtils.h"
#include "MassSignalSubsystem.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeExecutionContext.h"
#include "NavigationSystem.h"
#include "StateTreeLinker.h"

bool FQueueAtGateTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(TransformHandle);
	Linker.LinkExternalData(AgentRadiusHandle);
	Linker.LinkExternalData(AgentHeightHandle);
	Linker.LinkExternalData(MoveTargetHandle);
	Linker.LinkExternalData(MovementParamsHandle);
	Linker.LinkExternalData(CachedPathHandle);
	Linker.LinkExternalData(ShortPathHandle);
	Linker.LinkExternalData(SignalsHandle);
	return true;
}

void FQueueAtGateTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadOnly<FCrowdAgentFragment>();
	Builder.AddReadOnly<FTransformFragment>();
	Builder.AddReadOnly<FAgentRadiusFragment>();
	Builder.AddReadOnly<FAgentHeightFragment>();
	Builder.AddReadOnly<FMassMovementParameters>();
	Builder.AddReadWrite<FMassMoveTargetFragment>();
	Builder.AddReadWrite<FMassNavMeshCachedPathFragment>();
	Builder.AddReadWrite<FMassNavMeshShortPathFragment>();
	Builder.AddReadWrite<UMassSignalSubsystem>();
	// Its queue (read) and, when it gives up or switches gantry, the zones it avoids (written). A game-thread subsystem:
	// declared, it keeps ST_Crowd's processor on the game thread. Compiled into ST_Crowd: recompile and save it after a change
	Builder.AddReadWrite<UCrowdZoneSubsystem>();
}

ECrowdQueueStep FQueueAtGateTask::DecideStep(double Ahead, double StepUpDistance, double StepUpAt, double Now) {
	// Someone cut in ahead (its place now behind it, by more than a centimetre): it gives way
	if (Ahead < -1.) return ECrowdQueueStep::StepBack;
	// Not worth a step: it stays put, forgetting any step it was about to take
	if (Ahead <= StepUpDistance) return ECrowdQueueStep::Stay;
	if (StepUpAt < 0.) return ECrowdQueueStep::Notice;
	return Now >= StepUpAt ? ECrowdQueueStep::StepUp : ECrowdQueueStep::Reacting;
}

double FQueueAtGateTask::ReactionSeconds(const FCrowdGateTuning& Tuning, float Pace, uint32 Seed, int32 StepUps) {
	FRandomStream Random{ CrowdRandom(Seed, uint32(StepUps + 1)) };
	const double Variation{ FMath::Clamp(double(Tuning.ReactionVariation), 0., 1.) };
	return FMath::Max(0., CrowdTuning::ByTrait(Tuning.ReactionByPace, Pace) * Random.FRandRange(1. - Variation, 1. + Variation));
}

float FQueueAtGateTask::SpeedTo(const FCrowdGateTuning& Tuning, float Pace, float WalkSpeed, double Distance) {
	if (Distance > double(Tuning.StepUpWalkDistance)) return WalkSpeed;
	return float(double(WalkSpeed) * CrowdTuning::ByTrait(Tuning.StepUpSpeedByPace, Pace));
}

bool FQueueAtGateTask::GetPlace(FStateTreeExecutionContext& Context, const UCrowdZoneSubsystem& Zones, FMassEntityHandle Agent, double Z, FVector& OutPlace,
	FVector& OutInward) {
	if (Zones.GetQueuePlace(Agent, Z, OutPlace, OutInward)) return true;
	// The queue is a lift's
	const UCrowdLiftSubsystem* Lifts{ UWorld::GetSubsystem<UCrowdLiftSubsystem>(Context.GetWorld()) };
	return Lifts && Lifts->GetRideQueuePlace(Agent, OutPlace, OutInward);
}

float FQueueAtGateTask::GetWalkSpeed(FStateTreeExecutionContext& Context) const {
	const FMassMovementParameters& Movement{ Context.GetExternalData(MovementParamsHandle) };
	return Context.GetExternalData(CrowdHandle).Personality.GetWalkSpeed(Movement.DefaultDesiredSpeed, Movement.MaxSpeed);
}

void FQueueAtGateTask::WakeIn(FStateTreeExecutionContext& Context, float Seconds) const {
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	Context.GetExternalData(SignalsHandle).DelaySignalEntityDeferred(MassContext.GetMassEntityExecutionContext(),
		UE::Mass::Signals::StateTreeActivate, MassContext.GetEntity(), FMath::Max(Seconds, 0.f));
}

void FQueueAtGateTask::Stand(FStateTreeExecutionContext& Context, FInstanceDataType& Data) const {
	Data.bWalking = false;
	FMassMoveTargetFragment& MoveTarget{ Context.GetExternalData(MoveTargetHandle) };
	MoveTarget.Center = Context.GetExternalData(TransformHandle).GetTransform().GetLocation();
	MoveTarget.CreateNewAction(EMassMovementAction::Stand, *Context.GetWorld());
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	UE::MassNavigation::ActivateActionStand(Context.GetOwner(), MassContext.GetEntity(),
		Context.GetExternalData(MovementParamsHandle).DefaultDesiredSpeed, MoveTarget, Context.GetExternalData(ShortPathHandle));
}

void FQueueAtGateTask::WalkToSpot(FStateTreeExecutionContext& Context, FInstanceDataType& Data) const {
	UWorld* World{ Context.GetWorld() };
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };
	const FCrowdGateTuning& Tuning{ UCrowdLaneSettings::Get().Gates };
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	const double Distance{ FVector::Dist2D(Location, Data.Spot) };
	// There already: it stands
	if (!World || !NavSys || Distance < double(Tuning.QueueArriveDistance)) {
		Stand(Context, Data);
		return;
	}
	// A plain navmesh path (a queue place is never along a zone's lanes), at its pace for the distance; the engine's
	// movement takes it there and slows it down as it arrives
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	const float Speed{ SpeedTo(Tuning, Crowd.Personality.Pace, GetWalkSpeed(Context), Distance) };
	Data.bWalking = UBaseControllerProcessor::RequestPath(*World, *NavSys, Location, Data.Spot,
		Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(AgentHeightHandle).Height, Speed,
		Context.GetExternalData(CachedPathHandle), Context.GetExternalData(ShortPathHandle), Context.GetExternalData(MoveTargetHandle),
		FCrowdLanePreference(), MassContext.GetEntity(), /*bThroughZones*/ false);
	if (!Data.bWalking) Stand(Context, Data);
}

EStateTreeRunStatus FQueueAtGateTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(Context.GetWorld()) };
	if (!Zones) return EStateTreeRunStatus::Succeeded;
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };
	FVector Place, Inward;
	// Let in meanwhile, or in no queue (it left, or never was): on with its walk
	if (!GetPlace(Context, *Zones, MassContext.GetEntity(), Location.Z, Place, Inward)) return EStateTreeRunStatus::Succeeded;

	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	Data = FInstanceDataType();
	Data.Spot = Place;
	WalkToSpot(Context, Data);
	const float LookSeconds{ UCrowdLaneSettings::Get().Gates.QueueLookSeconds };
	Data.NextLook = Context.GetWorld()->GetTimeSeconds() + LookSeconds;
	WakeIn(Context, LookSeconds);
	return EStateTreeRunStatus::Running;
}

void FQueueAtGateTask::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const {
	// Let in, or switching gantry: Walk plans again at once, and its new route keeps the claims and place it needs (ClaimLanes)
	if (Transition.CurrentRunStatus == EStateTreeRunStatus::Succeeded) return;
	const FMassEntityHandle Agent{ static_cast<FMassStateTreeExecutionContext&>(Context).GetEntity() };
	if (UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(Context.GetWorld()) }) Zones->ReleaseLanes(Agent);
	// Gave up a lift's queue: out of it, and no ride
	if (UCrowdLiftSubsystem* Lifts{ UWorld::GetSubsystem<UCrowdLiftSubsystem>(Context.GetWorld()) }) Lifts->CancelRide(Agent);
}

EStateTreeRunStatus FQueueAtGateTask::Tick(FStateTreeExecutionContext& Context, const float) const {
	UCrowdZoneSubsystem* Zones{ UWorld::GetSubsystem<UCrowdZoneSubsystem>(Context.GetWorld()) };
	if (!Zones) return EStateTreeRunStatus::Succeeded;
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	const FMassEntityHandle Agent{ MassContext.GetEntity() };
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };
	FVector Place, Inward;
	// Let in (or out of the queue): Walk takes it on, into the zone along its route (or aboard the lift)
	if (!GetPlace(Context, *Zones, Agent, Location.Z, Place, Inward)) return EStateTreeRunStatus::Succeeded;

	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	const double Now{ Context.GetWorld()->GetTimeSeconds() };

	// Now and then: a queue that doesn't move for its patience isn't worth it (it avoids the zone a while, leaves the queue
	// and goes round: Retry, then a new route); another gantry of the bank may get it through sooner (a new route through
	// that one)
	const FCrowdGateTuning& Tuning{ UCrowdLaneSettings::Get().Gates };
	if (Now >= Data.NextLook) {
		Data.NextLook = Now + Tuning.QueueLookSeconds;
		WakeIn(Context, Tuning.QueueLookSeconds);
		if (Zones->IsQueued(Agent)) {
			if (!Zones->IsQueuedAtGate(Agent, Location, Crowd.Personality.Patience)) {
				Zones->ReportStuck(Agent, Location);
				return EStateTreeRunStatus::Failed;
			}
			if (Zones->ChooseOtherGate(Agent, Location, Crowd.Personality.Patience, GetWalkSpeed(Context), Crowd.Personality.GetBlockedZones())) return EStateTreeRunStatus::Succeeded;
		}
		else if (const UCrowdLiftSubsystem* Lifts{ UWorld::GetSubsystem<UCrowdLiftSubsystem>(Context.GetWorld()) }) {
			// A lift's queue that doesn't move for its patience isn't worth it: it leaves (Failed: Retry, then a new route)
			if (!Lifts->IsRideQueueWorthWaiting(Agent, Crowd.Personality.Patience)) return EStateTreeRunStatus::Failed;
		}
	}

	// Its place moved: does it step up (or give way)?
	const double Ahead{ FVector::DotProduct(FVector(Place.X - Data.Spot.X, Place.Y - Data.Spot.Y, 0.), Inward) };
	const double StepUpDistance{ CrowdTuning::ByTrait(Tuning.StepUpDistanceByPatience, Crowd.Personality.Patience) };
	switch (DecideStep(Ahead, StepUpDistance, Data.StepUpAt, Now)) {
		case ECrowdQueueStep::Stay:
			Data.StepUpAt = -1.;
			break;
		case ECrowdQueueStep::Notice: {
			const double Reaction{ ReactionSeconds(Tuning, Crowd.Personality.Pace, GetTypeHash(Agent), Data.StepUps) };
			Data.StepUpAt = Now + Reaction;
			WakeIn(Context, float(Reaction));
			break;
		}
		case ECrowdQueueStep::Reacting:
			break;
		case ECrowdQueueStep::StepUp:
			++Data.StepUps;
			// It walks to its place, as one giving way does
			[[fallthrough]];
		case ECrowdQueueStep::StepBack:
			Data.StepUpAt = -1.;
			Data.Spot = Place;
			WalkToSpot(Context, Data);
			return EStateTreeRunStatus::Running;
	}

	// Walking there: the next stretch of a long path, or there (it stands)
	if (Data.bWalking) {
		FMassNavMeshShortPathFragment& ShortPath{ Context.GetExternalData(ShortPathHandle) };
		if (ShortPath.IsDone()) {
			if (ShortPath.bPartialResult) {
				UBaseControllerProcessor::ContinuePath(Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(CachedPathHandle), ShortPath);
			}
			else {
				Stand(Context, Data);
			}
		}
	}
	return EStateTreeRunStatus::Running;
}
