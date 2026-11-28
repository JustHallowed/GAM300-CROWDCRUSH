#include "CrowdDwellTask.h"
#include "BaseControllerProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdDensityField.h"
#include "CrowdDensitySubsystem.h"
#include "CrowdLaneSettings.h"
#include "CrowdQueueOwner.h"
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
#include "NavMesh/RecastNavMesh.h"
#include "StateTreeLinker.h"

bool FCrowdDwellTask::Link(FStateTreeLinker& Linker) {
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

void FCrowdDwellTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	// Read-write: its choices draw from the agent's random stream
	Builder.AddReadWrite<FCrowdAgentFragment>();
	Builder.AddReadOnly<FTransformFragment>();
	Builder.AddReadOnly<FAgentRadiusFragment>();
	Builder.AddReadOnly<FAgentHeightFragment>();
	Builder.AddReadOnly<FMassMovementParameters>();
	Builder.AddReadWrite<FMassMoveTargetFragment>();
	Builder.AddReadWrite<FMassNavMeshCachedPathFragment>();
	Builder.AddReadWrite<FMassNavMeshShortPathFragment>();
	Builder.AddReadWrite<UMassSignalSubsystem>();
	// The queue directory, the density and the lift subsystem are game-thread world subsystems read through the world and deliberately not declared (a declared
	// one must register with Mass, and ST_Crowd would store the list). Declaring the zone subsystem, as Queue At Gate does, keeps the tree on the game thread
	Builder.AddReadOnly<UCrowdZoneSubsystem>();
}

CrowdDwell::FSpotFacts FCrowdDwellTask::GatherFacts(UWorld& World, const FVector& Place, const FVector& Origin, bool bIsOwnPlace) {
	CrowdDwell::FSpotFacts Facts;
	Facts.DistanceCm = float(FVector::Dist2D(Place, Origin));
	if (const UCrowdQueueDirectory* Queues{ World.GetSubsystem<UCrowdQueueDirectory>() }) Facts.ClearCm = Queues->GetKeepClearDistance(Place);
	if (const UCrowdDensitySubsystem* Density{ World.GetSubsystem<UCrowdDensitySubsystem>() }) {
		// A field no older than the route choice reads (the same crowd the path searches see)
		const FCrowdRouteChoiceTuning& Choice{ UCrowdLaneSettings::Get().RouteChoice };
		if (const TSharedPtr<const FCrowdDensityField> Crowd{ Density->GetField(double(Choice.DensityMaxAgeSamples) * double(Choice.DensitySampleSeconds)) }) {
			Facts.DensityPerM2 = Crowd->DensityAt(Place);
			// The agent counts in the field itself: its own place is judged without it
			if (bIsOwnPlace) Facts.DensityPerM2 = FMath::Max(0.f, Facts.DensityPerM2 - Crowd->OwnShareAt(Origin));
		}
	}
	return Facts;
}

void FCrowdDwellTask::AddWall(UWorld& World, const FVector& Place, CrowdDwell::FSpotFacts& Facts) {
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World) };
	const ARecastNavMesh* Recast{ NavSys ? Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance()) : nullptr };
	if (!Recast) return;
	// The engine gives 0 when there is no wall within the reach (and a wall closer than the reach otherwise): either way a wall out of reach has no appeal
	const FVector::FReal Wall{ Recast->FindDistanceToWall(Place, nullptr, FVector::FReal(UCrowdLaneSettings::Get().Dwell.WallReachCm)) };
	if (Wall > 0.) Facts.WallCm = float(Wall);
}

CrowdDwell::FWeights FCrowdDwellTask::MakeWeights(const FCrowdAgentFragment& Crowd) {
	return CrowdDwell::WeightsFor(UCrowdLaneSettings::Get().Dwell, Crowd.Personality.Curiosity, Crowd.Personality.Pace, Crowd.Personality.Patience);
}

float FCrowdDwellTask::GetWalkSpeed(FStateTreeExecutionContext& Context) const {
	const FMassMovementParameters& Movement{ Context.GetExternalData(MovementParamsHandle) };
	return Context.GetExternalData(CrowdHandle).Personality.GetWalkSpeed(Movement.DefaultDesiredSpeed, Movement.MaxSpeed);
}

void FCrowdDwellTask::WakeIn(FStateTreeExecutionContext& Context, float Seconds) const {
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	Context.GetExternalData(SignalsHandle).DelaySignalEntityDeferred(MassContext.GetMassEntityExecutionContext(),
		UE::Mass::Signals::StateTreeActivate, MassContext.GetEntity(), FMath::Max(Seconds, 0.f));
}

void FCrowdDwellTask::Stand(FStateTreeExecutionContext& Context) const {
	FMassMoveTargetFragment& MoveTarget{ Context.GetExternalData(MoveTargetHandle) };
	MoveTarget.Center = Context.GetExternalData(TransformHandle).GetTransform().GetLocation();
	MoveTarget.CreateNewAction(EMassMovementAction::Stand, *Context.GetWorld());
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	UE::MassNavigation::ActivateActionStand(Context.GetOwner(), MassContext.GetEntity(),
		Context.GetExternalData(MovementParamsHandle).DefaultDesiredSpeed, MoveTarget, Context.GetExternalData(ShortPathHandle));
}

void FCrowdDwellTask::BeginStay(FStateTreeExecutionContext& Context, FInstanceDataType& Data, double Now) const {
	const FCrowdDwellTuning& Tuning{ UCrowdLaneSettings::Get().Dwell };
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	Data.bWalking = false;
	Data.StayUntil = Now + double(CrowdDwell::StaySeconds(Tuning, Crowd.Personality.Patience, Crowd.Random.FRand()));
	WakeIn(Context, float(FMath::Min(Data.StayUntil - Now, double(Tuning.LookSeconds))));
}

void FCrowdDwellTask::WalkToSpot(FStateTreeExecutionContext& Context, FInstanceDataType& Data, float Speed) const {
	UWorld* World{ Context.GetWorld() };
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };
	const FMassStateTreeExecutionContext& MassContext{ static_cast<const FMassStateTreeExecutionContext&>(Context) };
	// A plain navmesh path with no lanes that goes round every lane-only zone (nobody is taken through a gantry or along an escalator to stand somewhere)
	Data.bWalking = World && NavSys && UBaseControllerProcessor::RequestPath(*World, *NavSys, Location, Data.Spot,
		Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(AgentHeightHandle).Height, Speed,
		Context.GetExternalData(CachedPathHandle), Context.GetExternalData(ShortPathHandle), Context.GetExternalData(MoveTargetHandle),
		FCrowdLanePreference(), MassContext.GetEntity(), /*bThroughZones*/ false, /*RoutePreference*/ nullptr, /*OutLiftLeg*/ nullptr, /*bKeepOutOfZones*/ true);
	if (!Data.bWalking) Stand(Context);
}

EStateTreeRunStatus FCrowdDwellTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	UWorld* World{ Context.GetWorld() };
	if (!World) return EStateTreeRunStatus::Succeeded;
	const FCrowdDwellTuning& Tuning{ UCrowdLaneSettings::Get().Dwell };
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	Data = FInstanceDataType();
	const double Now{ World->GetTimeSeconds() };
	const FVector Origin{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };
	const CrowdDwell::FWeights Weights{ MakeWeights(Crowd) };

	// Where it stands, and places round it within its reach on the same floor (its random stream, two draws each: a replay draws the same)
	TArray<FVector, TInlineAllocator<16>> Places;
	Places.Add(Origin);
	if (UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) }) {
		const float FloorTolerance{ UCrowdLaneSettings::Get().Layout.FloorTolerance };
		const FVector Extent{ double(Tuning.ProjectionToleranceCm), double(Tuning.ProjectionToleranceCm), double(FloorTolerance) };
		for (int32 i{}; i < Tuning.Candidates; ++i) {
			const float AngleRoll{ Crowd.Random.FRand() };
			const float DistanceRoll{ Crowd.Random.FRand() };
			const FVector2D Offset{ CrowdDwell::CandidateOffset(AngleRoll, DistanceRoll, Weights.ReachCm) };
			FNavLocation Found;
			if (NavSys->ProjectPointToNavigation(Origin + FVector(Offset.X, Offset.Y, 0.), Found, Extent) && FMath::Abs(Found.Location.Z - Origin.Z) <= FloorTolerance) Places.Add(Found.Location);
		}
	}
	// Each place judged cheaply first; the wall (dearer) only for one that is somewhere to stand
	TArray<float, TInlineAllocator<16>> Scores;
	for (int32 i{}; i < Places.Num(); ++i) {
		CrowdDwell::FSpotFacts Facts{ GatherFacts(*World, Places[i], Origin, /*bIsOwnPlace*/ i == 0) };
		if (!CrowdDwell::IsAdmissible(Facts, Weights, Tuning)) {
			Scores.Add(CrowdDwell::NotAPlace);
			continue;
		}
		AddWall(*World, Places[i], Facts);
		Scores.Add(CrowdDwell::Score(Facts, Weights, Tuning));
	}
	const int32 Chosen{ CrowdDwell::Choose(Scores, Tuning.ChoiceTolerance, Crowd.Random.FRand()) };
	const float Distance{ Chosen == INDEX_NONE ? 0.f : float(FVector::Dist2D(Origin, Places[Chosen])) };
	switch (CrowdDwell::Decide(Chosen, Distance, Tuning.ArriveCm)) {
		case CrowdDwell::EDecision::Nowhere:
			// Nowhere to stand (even here is somewhere to keep clear): it hovers a moment and the state ends, so it isn't asked again every frame
			Stand(Context);
			Data.StayUntil = Now + double(Tuning.LookSeconds);
			WakeIn(Context, Tuning.LookSeconds);
			return EStateTreeRunStatus::Running;
		case CrowdDwell::EDecision::Pause:
			// Here is the place: it pauses where it stands
			Data.NextLook = Now + double(Tuning.LookSeconds);
			Stand(Context);
			BeginStay(Context, Data, Now);
			return EStateTreeRunStatus::Running;
		case CrowdDwell::EDecision::Walk:
			break;
	}
	Data.Spot = Places[Chosen];
	Data.NextLook = Now + double(Tuning.LookSeconds);
	const float Speed{ CrowdDwell::WalkSpeed(Tuning, Crowd.Personality.Pace, GetWalkSpeed(Context)) };
	WalkToSpot(Context, Data, Speed);
	if (!Data.bWalking) {
		// No way there (none that keeps out of the zones): it stays where it is
		BeginStay(Context, Data, Now);
		return EStateTreeRunStatus::Running;
	}
	Data.WalkDeadline = Now + double(Distance) / FMath::Max(double(Speed), 1.) * double(Tuning.WalkTimeoutShare);
	WakeIn(Context, Tuning.LookSeconds);
	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FCrowdDwellTask::Tick(FStateTreeExecutionContext& Context, const float) const {
	UWorld* World{ Context.GetWorld() };
	if (!World) return EStateTreeRunStatus::Succeeded;
	const FCrowdDwellTuning& Tuning{ UCrowdLaneSettings::Get().Dwell };
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };
	const double Now{ World->GetTimeSeconds() };
	const FVector Location{ Context.GetExternalData(TransformHandle).GetTransform().GetLocation() };

	// Walking to its place: the next stretch of a long path, or there (it stays), or given up
	if (Data.bWalking) {
		FMassNavMeshShortPathFragment& ShortPath{ Context.GetExternalData(ShortPathHandle) };
		if (ShortPath.IsDone() && ShortPath.bPartialResult) {
			UBaseControllerProcessor::ContinuePath(Context.GetExternalData(AgentRadiusHandle).Radius, Context.GetExternalData(CachedPathHandle), ShortPath);
			WakeIn(Context, Tuning.LookSeconds);
		}
		else if (ShortPath.IsDone() || Now >= Data.WalkDeadline) {
			Stand(Context);
			BeginStay(Context, Data, Now);
		}
		else {
			WakeIn(Context, Tuning.LookSeconds);
		}
		return EStateTreeRunStatus::Running;
	}
	// Its time is over (a StayUntil below 0 never happens, every way into Running sets it: it ends rather than hangs)
	if (Data.StayUntil < 0. || Now >= Data.StayUntil) return EStateTreeRunStatus::Succeeded;

	// Staying: now and then it looks at where it stands, and goes on if the crowd grew past what it puts up with or the place turned out to be one to keep clear
	// (no wall query: the wall doesn't matter to leaving)
	if (Now >= Data.NextLook) {
		Data.NextLook = Now + double(Tuning.LookSeconds);
		if (CrowdDwell::ShouldMoveOn(GatherFacts(*World, Location, Location, /*bIsOwnPlace*/ true), MakeWeights(Crowd), Tuning)) return EStateTreeRunStatus::Succeeded;
	}
	WakeIn(Context, float(FMath::Min(Data.StayUntil - Now, double(Tuning.LookSeconds))));
	return EStateTreeRunStatus::Running;
}
