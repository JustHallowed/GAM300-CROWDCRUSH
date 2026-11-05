#include "ThroughputAgentProxyProcessor.h"
#include "ThroughputAgentProxy.h"
#include "ThroughputTrigger.h"
#include "Engine/World.h"
#include "MassCommonFragments.h"
#include "MassCommonTypes.h"
#include "MassExecutionContext.h"
#include "Mass/EntityFragments.h"

UThroughputAgentProxyProcessor::UThroughputAgentProxyProcessor()
	: EntityQuery(*this)
{
	// Moves components and fires the planes' events, which can run Blueprint code
	bRequiresGameThreadExecution = true;

	// Agents have moved by then, so the spheres follow this frame's positions
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::Movement);
	// After agents are kept out of walls (CrowdSim's UCrowdGroundProcessor, by name: this plugin includes nothing of CrowdSim)
	ExecutionOrder.ExecuteAfter.Add(TEXT("CrowdGroundProcessor"));
}

void UThroughputAgentProxyProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
}

void UThroughputAgentProxyProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	UWorld* World = ExecutionContext.GetWorld();
	TArray<AThroughputTrigger*> Triggers;
	AThroughputTrigger::GetTriggers(World, Triggers);

	AThroughputAgentProxyPool* ProxyPool = Pool.Get();
	if (Triggers.IsEmpty())
	{
		// Takes back any spheres left from planes that were removed
		if (ProxyPool)
		{
			ProxyPool->BeginUpdate();
			ProxyPool->EndUpdate();
		}
		return;
	}

	if (!ProxyPool || ProxyPool->GetWorld() != World)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ProxyPool = World->SpawnActor<AThroughputAgentProxyPool>(SpawnParams);
		Pool = ProxyPool;
		if (!ProxyPool)
		{
			return;
		}
	}

	TArray<FBox, TInlineAllocator<8>> Zones;
	for (const AThroughputTrigger* Trigger : Triggers)
	{
		Zones.Add(Trigger->GetPlaneBounds().ExpandBy(ProxyRange));
	}

	ProxyPool->BeginUpdate();
	EntityQuery.ForEachEntityChunk(ExecutionContext, [&Zones, ProxyPool](FMassExecutionContext& ChunkContext)
	{
		const TConstArrayView<FTransformFragment> Transforms = ChunkContext.GetFragmentView<FTransformFragment>();
		const TConstArrayView<FAgentRadiusFragment> Radii = ChunkContext.GetFragmentView<FAgentRadiusFragment>();

		for (int32 i = 0; i < ChunkContext.GetNumEntities(); ++i)
		{
			const FVector Location = Transforms[i].GetTransform().GetLocation();
			if (!Zones.ContainsByPredicate([&Location](const FBox& Zone) { return Zone.IsInsideOrOn(Location); }))
			{
				continue;
			}

			// The sphere is the agent's Mass radius. Agents without one get Mass's default.
			const float Radius = Radii.IsEmpty() ? FAgentRadiusFragment().Radius : Radii[i].Radius;
			ProxyPool->PlaceProxy(ChunkContext.GetEntity(i), Location, Radius);
		}
	});
	ProxyPool->EndUpdate();

	// The overlaps have fired by now. Events are fired only now, so Blueprint handlers never run in the middle of the query.
	for (AThroughputTrigger* Trigger : Triggers)
	{
		if (IsValid(Trigger) && Trigger->HasPendingCrossings())
		{
			Trigger->FlushCrossings();
		}
	}
}
