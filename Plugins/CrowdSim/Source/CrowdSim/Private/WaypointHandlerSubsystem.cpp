// Fill out your copyright notice in the Description page of Project Settings.

#include "WaypointHandlerSubsystem.h"

#include "BaseWaypoint.h"
#include "SpawnerWaypoint.h"
#include "MassCommonFragments.h"
#include "MassEntityManager.h"
#include "MassEntityView.h"
#include "MassNavigationFragments.h"
#include "CrowdAgentFragment.h"

#include "MassEntitySubsystem.h"
#include "MassStateTreeTypes.h"
#include "MassSubsystemBase.h"
#include "MassSignalSubsystem.h"
#include "NavigationSystem.h"

namespace WaypointHandler {
	// How far around a waypoint actor to look for navmesh to walk to (a waypoint's pivot can be above the floor)
	const static FVector WalkDestinationExtent{ 100.f, 100.f, 300.f };
}

void UWaypointHandlerSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);
	// Mass processors and StateTree tasks that declare it as a dependency (FWalkToDestinationTask::GetDependencies) need
	// its type registered with Mass, or ST_Crowd fails to set up. Game thread only (the default traits)
	UE::Mass::Subsystems::RegisterSubsystemType(Collection, GetClass(), UE::Mass::FSubsystemTypeTraits::Make<UWaypointHandlerSubsystem>());
	UE_LOG(LogCore, Display, TEXT("Waypoint Handler Initialized"))
}

void UWaypointHandlerSubsystem::Deinitialize() {
	if (UNavigationSystemV1* navSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) }) {
		navSys->OnNavigationGenerationFinishedDelegate.RemoveDynamic(this, &UWaypointHandlerSubsystem::OnNavigationGenerationFinished);
	}
	Super::Deinitialize();
}

void UWaypointHandlerSubsystem::OnWorldBeginPlay(UWorld& InWorld) {
	Super::OnWorldBeginPlay(InWorld);

	// The navigation system exists by now (also the one URuntimeNavigationSubsystem adds to levels without navigation)
	if (UNavigationSystemV1* navSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(&InWorld) }) {
		navSys->OnNavigationGenerationFinishedDelegate.AddUniqueDynamic(this, &UWaypointHandlerSubsystem::OnNavigationGenerationFinished);
	}
}

TStatId UWaypointHandlerSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UWaypointHandlerSubsystem, STATGROUP_Tickables);
}

void UWaypointHandlerSubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);

	navChangeCooldown = FMath::Max(navChangeCooldown - DeltaTime, 0.f);
	const bool bBumpNavVersion{ bNavChanged && navChangeCooldown <= 0.f };
	if (movedWaypoints.IsEmpty() && !bBumpNavVersion) return;

	UMassEntitySubsystem* entitySubsystem{ GetWorld()->GetSubsystem<UMassEntitySubsystem>() };
	if (!entitySubsystem) return;
	FMassEntityManager& entityManager{ entitySubsystem->GetMutableEntityManager() };

	if (!movedWaypoints.IsEmpty()) {
		UpdateAgentsOfMovedWaypoints(entityManager);
	}

	if (bBumpNavVersion) {
		bNavChanged = false;
		navChangeCooldown = NavChangeInterval;
		++navVersion;

		// Only agents that have a waypoint can be walking to one. Their destinations are projected again too: a waypoint
		// claimed before there was navmesh under it (the runtime navmesh builds after BeginPlay, or a floor placed later)
		// would otherwise keep its raw pivot as the destination, which agents can't stand on
		TArray<FMassEntityHandle> toWake;
		for (TPair<AActor*, TArray<FMassEntityHandle>>& waypointAgents : agentStore) {
			if (const ABaseWaypoint* waypoint{ Cast<ABaseWaypoint>(waypointAgents.Key) }) {
				RefreshAgentsOf(*waypoint, waypoint->GetSettledPose(), waypointAgents.Value, entityManager, toWake);
			}
		}
		// Spread over NavChangeInterval: each walking agent finds a new path (on the game thread) when its signal arrives,
		// and a big crowd doing that in one frame is a hitch every time a wall is dragged
		SignalAgents(toWake, NavChangeInterval);
	}
}

void UWaypointHandlerSubsystem::OnNavigationGenerationFinished(ANavigationData*) {
	bNavChanged = true;
	++navGeneration;
}

void UWaypointHandlerSubsystem::RefreshAgentsOf(const ABaseWaypoint& waypoint, const FTransform& fromPose,
	TArray<FMassEntityHandle>& agents, FMassEntityManager& entityManager, TArray<FMassEntityHandle>& outAlive) const {
	// Agents destroyed without releasing the waypoint (e.g. their spawner was deleted) leave their handle behind: drop those
	agents.RemoveAll([&](FMassEntityHandle handle) {
		FMassEntityView entityView{ FMassEntityView::TryMakeView(entityManager, handle) };
		FCrowdAgentFragment* crowdFragment{ entityView.IsValid() ? entityView.GetFragmentDataPtr<FCrowdAgentFragment>() : nullptr };
		if (!crowdFragment) return true;

		// Each agent keeps its own spot in the area (no random draw: the replay's seeded streams stay as they were). A spot with
		// no navmesh near it now (a wall or box placed on it) gives way to the waypoint's centre if that has navmesh, or the agent
		// could never get there
		FVector destination;
		FVector centre;
		if (!TryProjectDestination(waypoint.FollowSpot(crowdFragment->Destination, fromPose), destination)
			&& TryProjectDestination(waypoint.GetSettledLocation(), centre)) {
			destination = centre;
		}

		// FWalkToDestinationTask sees a changed Destination when the signal ticks its StateTree, and asks for a path there
		// A crowd arrival was for the old spot
		if (!crowdFragment->Destination.Equals(destination, 1.f)) crowdFragment->bArrivedInCrowd = false;
		crowdFragment->Destination = destination;
		outAlive.Add(handle);
		return false;
	});
}

void UWaypointHandlerSubsystem::SignalAgents(const TArray<FMassEntityHandle>& agents, float spreadSeconds) const {
	if (agents.IsEmpty()) return;
	UMassSignalSubsystem* signals{ GetWorld()->GetSubsystem<UMassSignalSubsystem>() };
	if (!signals) return;

	if (spreadSeconds <= 0.f) {
		signals->SignalEntities(UE::Mass::Signals::StateTreeActivate, agents);
		return;
	}
	for (const FMassEntityHandle agent : agents) {
		signals->DelaySignalEntity(UE::Mass::Signals::StateTreeActivate, agent, FMath::FRand() * spreadSeconds);
	}
}

FVector UWaypointHandlerSubsystem::GetWalkDestination(const ABaseWaypoint& waypoint, const FRandomStream& random) const {
	return ProjectDestination(waypoint.GetRandomDespawnLocation(random));
}

FVector UWaypointHandlerSubsystem::ProjectDestination(const FVector& location) const {
	FVector onNavmesh;
	TryProjectDestination(location, onNavmesh);
	return onNavmesh;
}

bool UWaypointHandlerSubsystem::TryProjectDestination(const FVector& location, FVector& outLocation) const {
	const UNavigationSystemV1* navSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) };

	FNavLocation onNavmesh;
	const bool bOnNavmesh{ navSys && navSys->ProjectPointToNavigation(location, onNavmesh, WaypointHandler::WalkDestinationExtent) };
	outLocation = bOnNavmesh ? onNavmesh.Location : location;
	return bOnNavmesh;
}

FString UWaypointHandlerSubsystem::RegisterWaypoint(const UClass* waypointClass, AActor* waypoint, const FString& name) {
	const FString typeKey{ GetTypeKey(waypointClass) };
	auto& map{ waypointStore.FindOrAdd(typeKey) };

	FString finalName{ name };
	if (finalName.IsEmpty() || map.Contains(finalName)) {
		if (!finalName.IsEmpty()) {
			UE_LOG(LogCore, Warning, TEXT("Waypoint name %s is taken, %s gets a new one"), *finalName, *waypoint->GetName());
		}
		// The first free number, not the count: after a deletion the count is a name still in use. A renamed waypoint's old
		// name isn't free either: agents walking there by it would be sent to this new one instead
		const TMap<FString, AActor*>* aliases{ waypointAliases.Find(typeKey) };
		int32 number{};
		do {
			finalName = waypointClass->GetName() + TEXT("_") + FString::FromInt(number++);
		} while (map.Contains(finalName) || (aliases && aliases->Contains(finalName)));
	}
	map.Add(finalName, waypoint);
	// The name is a waypoint's own again: steps naming it go to this one, not the one renamed from it
	if (TMap<FString, AActor*>* aliases{ waypointAliases.Find(typeKey) }) {
		aliases->Remove(finalName);
	}

	UE_LOG(LogCore, Display, TEXT("Added waypoint of type: %s, name: %s"), *typeKey, *finalName);
	return finalName;
}

bool UWaypointHandlerSubsystem::RenameWaypoint(const UClass* waypointClass, AActor* waypoint, const FString& newName) {
	if (!waypoint || newName.IsEmpty()) return false;
	const FString typeKey{ GetTypeKey(waypointClass) };
	TMap<FString, AActor*>* map{ waypointStore.Find(typeKey) };
	const FString* registeredAs{ map ? map->FindKey(waypoint) : nullptr };
	if (!registeredAs) return false;	// Not registered: nothing to rename

	const FString oldName{ *registeredAs };	// A copy: removing the entry frees the key
	if (oldName.Equals(newName, ESearchCase::CaseSensitive)) return true;
	// Map keys ignore case, so a change of case only finds the waypoint itself
	AActor* const* holder{ map->Find(newName) };
	if (holder && *holder != waypoint) return false;

	map->Remove(oldName);
	map->Add(newName, waypoint);

	TMap<FString, AActor*>& aliases{ waypointAliases.FindOrAdd(typeKey) };
	aliases.Remove(newName);
	if (!oldName.Equals(newName, ESearchCase::IgnoreCase)) {
		aliases.Add(oldName, waypoint);
	}

	UE_LOG(LogCore, Display, TEXT("Renamed waypoint of type: %s, %s to %s"), *typeKey, *oldName, *newName);
	return true;
}

void UWaypointHandlerSubsystem::DeregisterWaypoint(const UClass* waypointClass, AActor* waypoint, const FString& name) {

	TArray<FString>* setList{waypointSetTracker.Find(waypoint)};
	if (setList){
		for (const FString& setName : *setList) {
			// Cannot call removewaypointfromset here as it will invalidate the setList
			TArray<AActor*>* waypointList{ setStore.Find(GetSetKey(waypointClass, setName)) };
			if (!waypointList) continue;

			waypointList->Remove(waypoint);
		}
		waypointSetTracker.Remove(waypoint);
	}


	TMap<FString, AActor*>* map{ waypointStore.Find(GetTypeKey(waypointClass)) };
	AActor** registered{ map ? map->Find(name) : nullptr };
	if (registered && *registered == waypoint) {
		map->Remove(name);
		UE_LOG(LogCore, Display, TEXT("Removed waypoint of type: %s, name: %s"), *GetTypeKey(waypointClass), *name);
	}
	// Its old names no longer find it
	if (TMap<FString, AActor*>* aliases{ waypointAliases.Find(GetTypeKey(waypointClass)) }) {
		for (auto alias{ aliases->CreateIterator() }; alias; ++alias) {
			if (alias->Value == waypoint) alias.RemoveCurrent();
		}
	}

	// Its agents' target is gone: wake them so they stop walking there and look for their step's target again
	if (const TArray<FMassEntityHandle>* agents{ agentStore.Find(waypoint) }) {
		SignalAgents(*agents);
	}
	agentStore.Remove(waypoint);
}

void UWaypointHandlerSubsystem::MovedWaypoint(ABaseWaypoint* waypoint, const FTransform& fromPose) {
	// Moved again before its agents were updated: their spots are still in the first pose
	movedWaypoints.FindOrAdd(waypoint, fromPose);
}

void UWaypointHandlerSubsystem::UpdateAgentsOfMovedWaypoints(FMassEntityManager& entityManager) {
	TArray<FMassEntityHandle> toWake;

	for (const TPair<TWeakObjectPtr<ABaseWaypoint>, FTransform>& moved : movedWaypoints) {
		ABaseWaypoint* waypoint{ moved.Key.Get() };
		if (TArray<FMassEntityHandle>* agentArray{ waypoint ? agentStore.Find(waypoint) : nullptr }) {
			RefreshAgentsOf(*waypoint, moved.Value, *agentArray, entityManager, toWake);
		}
	}
	movedWaypoints.Reset();

	SignalAgents(toWake);
}

void UWaypointHandlerSubsystem::AddAgentToWaypoint(AActor* waypoint, FMassEntityHandle agent) {
	agentStore.FindOrAdd(waypoint).Add(agent);
}

void UWaypointHandlerSubsystem::RemoveAgentFromWaypoint(AActor* waypoint, FMassEntityHandle agent) {
	auto* agentArray = agentStore.Find(waypoint);
	if (agentArray) agentArray->Remove(agent);
}

int32 UWaypointHandlerSubsystem::GetNumAgentsOf(const AActor* waypoint) const {
	const TArray<FMassEntityHandle>* agents{ agentStore.Find(waypoint) };
	return agents ? agents->Num() : 0;
}

//Renive deleted agents from eveery waypoint's agent list
void UWaypointHandlerSubsystem::ForgetDestroyedAgents() {
	//Mass know which agents still exist
	const UMassEntitySubsystem* entitySubsystem{ GetWorld()->GetSubsystem<UMassEntitySubsystem>() };
	if (!entitySubsystem) return;

	const FMassEntityManager& entityManager{ entitySubsystem->GetEntityManager() };
	for (TPair<AActor*, TArray<FMassEntityHandle>>& waypointAgents : agentStore) {	//For each waypoint, remove all agents that are no longer exist (destroyed)
		waypointAgents.Value.RemoveAll([&entityManager](FMassEntityHandle handle) { return !entityManager.IsEntityValid(handle); });
	}
}

AActor* UWaypointHandlerSubsystem::ChooseRandomWaypoint(const FControllerEntry& controllerEntry) const {
	return ChooseRandomWaypoint(controllerEntry, FRandomStream(FMath::Rand32()));
}

AActor* UWaypointHandlerSubsystem::ChooseRandomWaypoint(const FControllerEntry& controllerEntry, const FRandomStream& random) const {
	if (controllerEntry.Mode == EControllerNameMode::SET) {
		const TArray<AActor*>* waypointSet{ GetWaypointsOfSet(controllerEntry.ActorClass, controllerEntry.Name) };
		return waypointSet && !waypointSet->IsEmpty() ? (*waypointSet)[random.RandRange(0, waypointSet->Num() - 1)] : nullptr;
	}
	else {
		return GetWaypointByName(controllerEntry.ActorClass, controllerEntry.Name);
	}
}