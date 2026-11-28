#include "QueueAtGateTask.h"
#include "BaseControllerProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdLaneSettings.h"
#include "CrowdQueueOwner.h"
#include "CrowdZoneSubsystem.h"
#include "MassCommonFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassStateTreeDependency.h"
#include "MassStateTreeExecutionContext.h"

void FQueueAtGateTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Super::GetDependencies(Builder);
	// The queue owners (the zones, the lifts) are game-thread world subsystems, asked through the directory: declaring the zone subsystem keeps the tree on the
	// game thread, as it has since this task was made (the directory is not declared, or ST_Crowd's saved dependency list would change)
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

void FQueueAtGateTask::StopWalking(FStateTreeExecutionContext& Context, FInstanceDataType& Data) const {
	Data.bWalking = false;
	Stand(Context);
}

void FQueueAtGateTask::WalkToSpot(FStateTreeExecutionContext& Context, FInstanceDataType& Data) const {
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };
	const FCrowdGateTuning& Tuning{ UCrowdLaneSettings::Get().Gates };
	const double Distance{ FVector::Dist2D(Location, Data.Spot) };
	// There already: it stands
	if (Distance < double(Tuning.QueueArriveDistance)) {
		StopWalking(Context, Data);
		return;
	}
	// A plain navmesh path (a queue place is never along a zone's lanes), at its pace for the distance; the engine's movement takes it there and slows it down as
	// it arrives
	Data.bWalking = WalkTo(Context, Data.Spot, SpeedTo(Tuning, GetTraits(Context).Pace, GetWalkSpeed(Context), Distance), /*bKeepOutOfZones*/ false);
}

EStateTreeRunStatus FQueueAtGateTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	const UCrowdQueueDirectory* Queues{ UWorld::GetSubsystem<UCrowdQueueDirectory>(Context.GetWorld()) };
	if (!Queues) return EStateTreeRunStatus::Succeeded;
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };
	FVector Place, Inward;
	// Let in meanwhile, or in no queue (it left, or never was): on with its walk
	if (!Queues->GetQueuePlace(MassContext.GetEntity(), Location.Z, Place, Inward)) return EStateTreeRunStatus::Succeeded;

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
	// Let in, or going another way: Walk plans again at once, and its new route keeps the claims and place it needs (a gantry's ClaimLanes)
	if (Transition.CurrentRunStatus == EStateTreeRunStatus::Succeeded) return;
	// Gave up: out of its queue, and what it had claimed (lanes, a ride) let go
	if (const UCrowdQueueDirectory* Queues{ UWorld::GetSubsystem<UCrowdQueueDirectory>(Context.GetWorld()) }) Queues->AbandonQueue(GetEntity(Context));
}

EStateTreeRunStatus FQueueAtGateTask::Tick(FStateTreeExecutionContext& Context, const float) const {
	const UCrowdQueueDirectory* Queues{ UWorld::GetSubsystem<UCrowdQueueDirectory>(Context.GetWorld()) };
	if (!Queues) return EStateTreeRunStatus::Succeeded;
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	const FMassEntityHandle Agent{ MassContext.GetEntity() };
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };
	FVector Place, Inward;
	// Let in (or out of the queue): Walk takes it on, into the zone along its route (or aboard the lift)
	if (!Queues->GetQueuePlace(Agent, Location.Z, Place, Inward)) return EStateTreeRunStatus::Succeeded;

	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	// How it queues on this step: a hurried agent is briefer and less patient
	const FCrowdPersonality Traits{ GetTraits(Context) };
	const double Now{ Context.GetWorld()->GetTimeSeconds() };

	// Now and then it looks at its queue (the owner knows what that means: a queue that doesn't move for its patience isn't worth it, Failed: it leaves it and
	// Retry plans a new route; a quicker way exists, Succeeded: Walk plans again)
	const FCrowdGateTuning& Tuning{ UCrowdLaneSettings::Get().Gates };
	if (Now >= Data.NextLook) {
		Data.NextLook = Now + Tuning.QueueLookSeconds;
		WakeIn(Context, Tuning.QueueLookSeconds);
		FCrowdQueueLook Look;
		Look.Location = Location;
		Look.Patience = Traits.Patience;
		Look.Speed = GetWalkSpeed(Context);
		Look.BlockedZones = Crowd.Personality.GetBlockedZones();
		switch (Queues->LookAtQueue(Agent, Look)) {
			case ECrowdQueueLook::GiveUp: return EStateTreeRunStatus::Failed;
			case ECrowdQueueLook::GoElsewhere: return EStateTreeRunStatus::Succeeded;
			case ECrowdQueueLook::Stay: break;
		}
	}

	// Its place moved: does it step up (or give way)?
	const double Ahead{ FVector::DotProduct(FVector(Place.X - Data.Spot.X, Place.Y - Data.Spot.Y, 0.), Inward) };
	const double StepUpDistance{ CrowdTuning::ByTrait(Tuning.StepUpDistanceByPatience, Traits.Patience) };
	switch (DecideStep(Ahead, StepUpDistance, Data.StepUpAt, Now)) {
		case ECrowdQueueStep::Stay:
			Data.StepUpAt = -1.;
			break;
		case ECrowdQueueStep::Notice: {
			const double Reaction{ ReactionSeconds(Tuning, Traits.Pace, GetTypeHash(Agent), Data.StepUps) };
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
				StopWalking(Context, Data);
			}
		}
	}
	return EStateTreeRunStatus::Running;
}
