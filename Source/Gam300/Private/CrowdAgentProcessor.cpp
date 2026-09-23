#include "CrowdAgentProcessor.h"
#include "CrowdAgentFragment.h"
#include "MassExecutionContext.h"

UCrowdAgentProcessor::UCrowdAgentProcessor() {
	EntityQuery.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadWrite);
}

void UCrowdAgentProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) {
	EntityQuery.ForEachEntityChunk(ExecutionContext, [](FMassExecutionContext& ChunkContext) {
			auto CrowdFragments = ChunkContext.GetMutableFragmentView<FCrowdAgentFragment>();
			const int32 NumEntities{ ChunkContext.GetNumEntities() };
			
			for (int32 i{}; i < NumEntities; ++i) {
				FCrowdAgentFragment& Crowd{ CrowdFragments[i] };

				UE_LOG(LogTemp, Verbose, TEXT("Crowd Agent %d -> Destination %s"), Crowd.CrowdID, *Crowd.Destination.ToString());
			}
		}
	);
}
