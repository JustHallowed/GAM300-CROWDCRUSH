#include "CrowdMovementTask.h"
#include "BaseControllerProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdHurry.h"
#include "CrowdLaneSettings.h"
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

bool FCrowdMovementTask::Link(FStateTreeLinker& Linker) {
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

void FCrowdMovementTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	// Read-write: Walk writes its flags (bLastWalkFailed, bArrivedInCrowd) and Dwell draws from its random stream
	Builder.AddReadWrite<FCrowdAgentFragment>();
	Builder.AddReadOnly<FTransformFragment>();
	Builder.AddReadOnly<FAgentRadiusFragment>();
	Builder.AddReadOnly<FAgentHeightFragment>();
	Builder.AddReadOnly<FMassMovementParameters>();
	Builder.AddReadWrite<FMassMoveTargetFragment>();
	Builder.AddReadWrite<FMassNavMeshCachedPathFragment>();
	Builder.AddReadWrite<FMassNavMeshShortPathFragment>();
	Builder.AddReadWrite<UMassSignalSubsystem>();
}

FMassEntityHandle FCrowdMovementTask::GetEntity(const FStateTreeExecutionContext& Context) {
	return static_cast<const FMassStateTreeExecutionContext&>(Context).GetEntity();
}

void FCrowdMovementTask::Stand(FStateTreeExecutionContext& Context) const {
	FMassMoveTargetFragment& MoveTarget{ Context.GetExternalData(MoveTargetHandle) };
	MoveTarget.Center = Context.GetExternalData(TransformHandle).GetTransform().GetLocation();
	MoveTarget.CreateNewAction(EMassMovementAction::Stand, *Context.GetWorld());
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	UE::MassNavigation::ActivateActionStand(Context.GetOwner(), MassContext.GetEntity(),
		Context.GetExternalData(MovementParamsHandle).DefaultDesiredSpeed, MoveTarget, Context.GetExternalData(ShortPathHandle));
}

void FCrowdMovementTask::WakeIn(FStateTreeExecutionContext& Context, float Seconds) const {
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	Context.GetExternalData(SignalsHandle).DelaySignalEntityDeferred(MassContext.GetMassEntityExecutionContext(),
		UE::Mass::Signals::StateTreeActivate, MassContext.GetEntity(), FMath::Max(Seconds, 0.f));
}

bool FCrowdMovementTask::IsHurried(FStateTreeExecutionContext& Context) const {
	return CrowdHurry::IsHurried(Context.GetExternalData(CrowdHandle));
}

FCrowdPersonality FCrowdMovementTask::GetTraits(FStateTreeExecutionContext& Context) const {
	return CrowdHurry::TraitsOf(Context.GetExternalData(CrowdHandle));
}

float FCrowdMovementTask::GetWalkSpeed(FStateTreeExecutionContext& Context) const {
	const FMassMovementParameters& Movement{ Context.GetExternalData(MovementParamsHandle) };
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	const float Speed{ Crowd.Personality.GetWalkSpeed(Movement.DefaultDesiredSpeed, Movement.MaxSpeed) };
	// In a hurry it walks faster, to the agents' top speed
	return IsHurried(Context) ? FMath::Min(Speed * CrowdHurry::SpeedFactor(UCrowdLaneSettings::Get().Hurry, Crowd.Personality.Pace), Movement.MaxSpeed) : Speed;
}

bool FCrowdMovementTask::WalkTo(FStateTreeExecutionContext& Context, const FVector& Spot, float Speed, bool bKeepOutOfZones) const {
	UWorld* World{ Context.GetWorld() };
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };
	const bool bWalking{ World && NavSys && UBaseControllerProcessor::RequestPath(*World, *NavSys, Location, Spot,
		Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(AgentHeightHandle).Height, Speed,
		Context.GetExternalData(CachedPathHandle), Context.GetExternalData(ShortPathHandle), Context.GetExternalData(MoveTargetHandle),
		FCrowdLanePreference(), GetEntity(Context), /*bThroughZones*/ false, /*RoutePreference*/ nullptr, /*OutLiftLeg*/ nullptr, bKeepOutOfZones) };
	if (!bWalking) Stand(Context);
	return bWalking;
}
