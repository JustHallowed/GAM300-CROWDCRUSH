#include "CrowdAgentInspector.h"

#include "ControllerIndexFragment.h"
#include "ControllerStorageFragment.h"
#include "CrowdAgentFragment.h"
#include "CrowdHurry.h"
#include "CrowdQueueOwner.h"
#include "CrowdZoneSubsystem.h"
#include "EngineUtils.h"
#include "MassCommonFragments.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassMovementFragments.h"
#include "MassStateTreeFragments.h"
#include "MassStateTreeSubsystem.h"
#include "SpawnerWaypoint.h"
#include "StateTreeExecutionContext.h"

bool CrowdAgentInspector::CollectAgents(UWorld& World, TArray<FCrowdAgentSnapshot>& OutAgents) {
	OutAgents.Reset();
	UMassEntitySubsystem* EntitySubsystem{ World.GetSubsystem<UMassEntitySubsystem>() };
	if (!EntitySubsystem || EntitySubsystem->GetEntityManager().IsProcessing()) return false;
	FMassEntityManager& EntityManager{ EntitySubsystem->GetMutableEntityManager() };

	// Which spawner made each agent (only spawners know)
	TMap<FMassEntityHandle, const ASpawnerWaypoint*> SpawnerOf;
	for (TActorIterator<ASpawnerWaypoint> It(&World); It; ++It) {
		for (const FMassEntityHandle Handle : It->GetSpawnedAgents()) SpawnerOf.Add(Handle, *It);
	}
	UMassStateTreeSubsystem* StateTrees{ World.GetSubsystem<UMassStateTreeSubsystem>() };
	const UCrowdZoneSubsystem* Zones{ World.GetSubsystem<UCrowdZoneSubsystem>() };
	const UCrowdLiftSubsystem* Lifts{ World.GetSubsystem<UCrowdLiftSubsystem>() };
	const UCrowdQueueDirectory* Queues{ World.GetSubsystem<UCrowdQueueDirectory>() };
	const UCrowdAgentDiagnostics* Diagnostics{ World.GetSubsystem<UCrowdAgentDiagnostics>() };
	const double Now{ World.GetTimeSeconds() };

	FMassEntityQuery Query;
	Query.Initialize(EntityManager.AsShared());
	Query.AddRequirement<FCrowdAgentFragment>(EMassFragmentAccess::ReadOnly);
	Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	Query.AddRequirement<FControllerIndexFragment>(EMassFragmentAccess::ReadOnly);
	Query.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	Query.AddRequirement<FMassStateTreeInstanceFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	Query.AddConstSharedRequirement<FControllerStorageFragment>(EMassFragmentPresence::All);
	Query.AddConstSharedRequirement<FMassStateTreeSharedFragment>(EMassFragmentPresence::Optional);

	FMassExecutionContext Context{ EntityManager.CreateExecutionContext(0.f) };
	Query.ForEachEntityChunk(Context, [&](FMassExecutionContext& Chunk) {
		const auto Crowds{ Chunk.GetFragmentView<FCrowdAgentFragment>() };
		const auto Transforms{ Chunk.GetFragmentView<FTransformFragment>() };
		const auto Indices{ Chunk.GetFragmentView<FControllerIndexFragment>() };
		const auto Velocities{ Chunk.GetFragmentView<FMassVelocityFragment>() };
		const auto TreeInstances{ Chunk.GetFragmentView<FMassStateTreeInstanceFragment>() };
		const FControllerStorageFragment* Storage{ Chunk.GetConstSharedFragmentPtr<FControllerStorageFragment>() };
		const FMassStateTreeSharedFragment* SharedTree{ Chunk.GetConstSharedFragmentPtr<FMassStateTreeSharedFragment>() };

		for (int32 i{}; i < Chunk.GetNumEntities(); ++i) {
			const FCrowdAgentFragment& Crowd{ Crowds[i] };
			FCrowdAgentSnapshot& Agent{ OutAgents.AddDefaulted_GetRef() };
			Agent.Entity = Chunk.GetEntity(i);
			if (const ASpawnerWaypoint* const* Spawner{ SpawnerOf.Find(Agent.Entity) }) Agent.Spawner = *Spawner;
			Agent.Profile = Crowd.PersonalityProfile;
			Agent.bDisabled = Crowd.Personality.bDisabled;
			Agent.bHurried = CrowdHurry::IsHurried(Crowd);
			Agent.Location = Transforms[i].GetTransform().GetLocation();
			Agent.Speed = Velocities.IsEmpty() ? 0.f : float(Velocities[i].Value.Size2D());

			// Its active ST_Crowd states, root to leaf (as the agent debug view reads them)
			if (StateTrees && SharedTree && SharedTree->StateTree && !TreeInstances.IsEmpty()) {
				if (FStateTreeInstanceData* Instance{ StateTrees->GetInstanceData(TreeInstances[i].InstanceHandle) }) {
					const FStateTreeReadOnlyExecutionContext TreeContext(StateTrees, SharedTree->StateTree, *Instance);
					const TArray<FName> Active{ TreeContext.GetActiveStateNames() };
					if (!Active.IsEmpty()) Agent.State = Active.Last().ToString();
					Agent.StatePath = FString::JoinBy(Active, TEXT("/"), [](const FName& Name) { return Name.ToString(); });
				}
			}

			Agent.StepIndex = Indices[i].Index;
			Agent.bStepsDone = Indices[i].bDone;
			Agent.StepCount = Storage ? Storage->ControllerList.Num() : 0;
			Agent.Target = Crowd.TargetWaypoint;
			Agent.Destination = Crowd.Destination;
			Agent.bLastWalkFailed = Crowd.bLastWalkFailed;
			Agent.bArrivedInCrowd = Crowd.bArrivedInCrowd;
			Agent.RetryInSeconds = FMath::Max(Crowd.NextRouteAttempt - Now, 0.);

			Agent.bQueued = Queues && Queues->IsQueued(Agent.Entity);
			if (Zones) {
				Agent.bAtGate = Zones->IsAtGate(Agent.Entity);
				for (const FCrowdLaneKey& Lane : Zones->GetLaneClaims().LanesOf(Agent.Entity)) Agent.RouteZoneIds.AddUnique(Lane.ZoneId);
				Agent.AvoidedZoneIds = Zones->GetAvoidedZones(Agent.Entity);
			}
			if (Lifts) {
				Agent.LiftStep = Lifts->GetLegStep(Agent.Entity);
				Lifts->GetRide(Agent.Entity, Agent.Ride);
			}
			if (const FCrowdAgentLastFailure* Failure{ Diagnostics ? Diagnostics->FindLastFailure(Agent.Entity) : nullptr }) Agent.LastFailure = *Failure;
		}
	});
	return true;
}
