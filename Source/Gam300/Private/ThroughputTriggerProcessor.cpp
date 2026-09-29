#include "ThroughputTriggerProcessor.h"
#include "ThroughputTrigger.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "Mass/EntityFragments.h"

UThroughputTriggerProcessor::UThroughputTriggerProcessor()
	: EntityQuery(*this)
{
	// Triggers are actors and their events can run Blueprint code
	bRequiresGameThreadExecution = true;

	// Agents have moved by then, so the triggers see this frame's positions
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
}

void UThroughputTriggerProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
}

void UThroughputTriggerProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	TArray<AThroughputTrigger*> Triggers;
	AThroughputTrigger::GetTriggers(ExecutionContext.GetWorld(), Triggers);
	if (Triggers.IsEmpty())
	{
		return;
	}

	for (AThroughputTrigger* Trigger : Triggers)
	{
		Trigger->BeginAgentUpdate();
	}

	EntityQuery.ForEachEntityChunk(ExecutionContext, [&Triggers](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> Transforms = ChunkContext.GetFragmentView<FTransformFragment>();
		for (int32 i = 0; i < ChunkContext.GetNumEntities(); ++i)
		{
			const FMassEntityHandle Entity = ChunkContext.GetEntity(i);
			const FVector Location = Transforms[i].GetTransform().GetLocation();
			for (AThroughputTrigger* Trigger : Triggers)
			{
				Trigger->UpdateAgent(Entity, Location);
			}
		}
	});

	// Events are fired only now, so Blueprint handlers never run in the middle of the query
	for (AThroughputTrigger* Trigger : Triggers)
	{
		if (IsValid(Trigger))
		{
			Trigger->EndAgentUpdate();
		}
	}
}
