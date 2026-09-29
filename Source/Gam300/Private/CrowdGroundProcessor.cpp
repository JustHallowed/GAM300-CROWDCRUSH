#include "CrowdGroundProcessor.h"
#include "CrowdAgentFragment.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "NavigationSystem.h"

UCrowdGroundProcessor::UCrowdGroundProcessor() : EntityQuery(*this) {
	// Navmesh queries need the game thread: the Dynamic navmesh swaps in rebuilt tiles there
	bRequiresGameThreadExecution = true;

	// Last word on height: after the engine's height smoothing and after agents are pushed apart
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	ExecutionOrder.ExecuteAfter.Add(TEXT("MassNavigationSmoothHeightProcessor"));
	ExecutionOrder.ExecuteAfter.Add(TEXT("CrowdCollisionProcessor"));
}

void UCrowdGroundProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
}

void UCrowdGroundProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	UWorld* World{ ExecutionContext.GetWorld() };
	const UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	if (!NavSys) return;

	const FVector SearchExtent{ 1.f, 1.f, GroundSearchHeight };

	EntityQuery.ForEachEntityChunk(ExecutionContext, [&](FMassExecutionContext& ChunkContext) {
			const auto Transforms{ ChunkContext.GetMutableFragmentView<FTransformFragment>() };

			for (int32 i{}; i < ChunkContext.GetNumEntities(); ++i) {
				FTransform& Transform{ Transforms[i].GetMutableTransform() };
				FVector Location{ Transform.GetLocation() };

				// No navmesh under the agent (e.g. pushed off an edge): leave the engine's height alone
				FNavLocation Ground;
				if (!NavSys->ProjectPointToNavigation(Location, Ground, SearchExtent)) continue;

				// Set exactly, not smoothed: the engine pulls the height back towards the path every frame before this
				// runs, so smoothing here would leave agents settled part way up. The navmesh surface is continuous.
				Location.Z = Ground.Location.Z;
				Transform.SetLocation(Location);
			}
		});
}
