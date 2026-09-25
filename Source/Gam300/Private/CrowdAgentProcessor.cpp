#include "CrowdAgentProcessor.h"
#include "CrowdAgentFragment.h"
#include "MassExecutionContext.h"
#include "MassRepresentationFragments.h"
#include "MassNavigationFragments.h"

UCrowdAgentProcessor::UCrowdAgentProcessor() : EntityQuery(*this) {
}

void UCrowdAgentProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) {
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassRepresentationLODFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassRepresentationFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);
}

void UCrowdAgentProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	EntityQuery.ForEachEntityChunk(ExecutionContext, [](FMassExecutionContext& ChunkContext) {
			auto CrowdFragments = ChunkContext.GetMutableFragmentView<FCrowdAgentFragment>();
			auto MoveTargets{ ChunkContext.GetMutableFragmentView<FMassMoveTargetFragment>() };

			const int32 NumEntities{ ChunkContext.GetNumEntities() };
			
			for (int32 i{}; i < NumEntities; ++i) {
				FCrowdAgentFragment& Crowd{ CrowdFragments[i] };

				FMassMoveTargetFragment& MoveTarget = MoveTargets[i];

				// Only assign a destination when currently standing.
				if (MoveTarget.DistanceToGoal <= KINDA_SMALL_NUMBER) {
					const float WanderRadius{ Crowd.WanderRadius };
					MoveTarget.Center = Crowd.SpawnOrigin + FVector(FMath::FRandRange(-WanderRadius, WanderRadius), FMath::FRandRange(-WanderRadius, WanderRadius), 0.f);
					MoveTarget.CreateNewAction(EMassMovementAction::Move, *ChunkContext.GetWorld());
				}
			}
		}
	);
}
