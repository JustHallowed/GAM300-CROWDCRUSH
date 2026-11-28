#include "CrowdDwellTask.h"
#include "BaseControllerProcessor.h"
#include "CrowdAgentFragment.h"
#include "CrowdDwellFacts.h"
#include "CrowdLaneSettings.h"
#include "CrowdZoneSubsystem.h"
#include "MassCommonFragments.h"
#include "MassNavigationFragments.h"
#include "MassNavMeshNavigationFragments.h"
#include "MassStateTreeDependency.h"
#include "NavigationSystem.h"

void FCrowdDwellTask::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Super::GetDependencies(Builder);
	// The queue directory, the density and the lift subsystem are game-thread world subsystems read through the world and deliberately not declared (a declared
	// one must register with Mass, and ST_Crowd would store the list). Declaring the zone subsystem, as Queue At Gate does, keeps the tree on the game thread
	Builder.AddReadOnly<UCrowdZoneSubsystem>();
}

CrowdDwell::FWeights FCrowdDwellTask::MakeWeights(const FCrowdAgentFragment& Crowd) {
	return CrowdDwell::WeightsFor(UCrowdLaneSettings::Get().Dwell, Crowd.Personality.Curiosity, Crowd.Personality.Pace, Crowd.Personality.Patience);
}

void FCrowdDwellTask::BeginStay(FStateTreeExecutionContext& Context, FInstanceDataType& Data, double Now) const {
	const FCrowdDwellTuning& Tuning{ UCrowdLaneSettings::Get().Dwell };
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	Data.bWalking = false;
	Data.StayUntil = Now + double(CrowdDwell::StaySeconds(Tuning, Crowd.Personality.Patience, Crowd.Random.FRand()));
	WakeIn(Context, float(FMath::Min(Data.StayUntil - Now, double(Tuning.LookSeconds))));
}

void FCrowdDwellTask::WalkToSpot(FStateTreeExecutionContext& Context, FInstanceDataType& Data, float Speed) const {
	// Round every lane-only zone (nobody is taken through a gantry or along an escalator to stand somewhere)
	Data.bWalking = WalkTo(Context, Data.Spot, Speed, /*bKeepOutOfZones*/ true);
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
		CrowdDwell::FSpotFacts Facts{ CrowdDwellFacts::Gather(*World, Places[i], Origin, /*bIsOwnPlace*/ i == 0) };
		if (!CrowdDwell::IsAdmissible(Facts, Weights, Tuning)) {
			Scores.Add(CrowdDwell::NotAPlace);
			continue;
		}
		CrowdDwellFacts::AddWall(*World, Places[i], Facts);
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
		if (CrowdDwell::ShouldMoveOn(CrowdDwellFacts::Gather(*World, Location, Location, /*bIsOwnPlace*/ true), MakeWeights(Crowd), Tuning)) return EStateTreeRunStatus::Succeeded;
	}
	WakeIn(Context, float(FMath::Min(Data.StayUntil - Now, double(Tuning.LookSeconds))));
	return EStateTreeRunStatus::Running;
}
