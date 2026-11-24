// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include <string>
#include <typeinfo>
#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "WaypointHandlerSubsystem.generated.h"

class ABaseWaypoint;
class ANavigationData;
struct FControllerEntry;
struct FMassEntityManager;

/**
 * Waypoints by name, the agents heading to each one, and what makes walking agents follow changes:
 * moved waypoints (MovedWaypoint) and navmesh rebuilds (GetNavVersion), both picked up by FWalkToDestinationTask.
 * Ticks on the game thread between the PostPhysics and PostUpdateWork tick groups, outside Mass processing, so it can
 * write agents' fragments. Doesn't tick while paused: changes made then apply on Play.
 */
UCLASS()
class CROWDSIM_API UWaypointHandlerSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	static FString GetTypeKey(const UClass* waypointClass) {
		return waypointClass ? waypointClass->GetPathName() : FString();	// A step with no class set finds nothing
	}


	 //Registers waypoint under name, or under the first free <Class>_<n> if name is empty or already taken
	 //(two waypoints with one name would overwrite each other). Returns the name it got.
	 //A <Class>_<n> it makes up is never an alias (a renamed waypoint's old name, see RenameWaypoint). A name given
	 //(a layout load, undo, a user's rename) may be one: it was chosen, so it takes the name over and steps naming it,
	 //agents walking by it included, go to this waypoint from now on.
	FString RegisterWaypoint(const UClass* waypointClass, AActor* waypoint, const FString& name);

	// Removes the waypoint registered under name, unless another waypoint has that name now.
	void DeregisterWaypoint(const UClass* waypointClass, AActor* waypoint, const FString& name);

	// Gives the registered waypoint a new name (its sets are kept: they hold the waypoint, not its name). Refuses (false) an
	// empty name, one another waypoint of the class holds, or a waypoint that isn't registered. The old name stays an alias
	// of the waypoint (GetWaypointByName), so agents whose steps were copied at spawn and replay samples recorded by name
	// still find it, until another waypoint is given that name (RegisterWaypoint's made-up names skip it) or this one is
	// deregistered. newName may be another waypoint's alias: it takes it over, as RegisterWaypoint does a given name
	bool RenameWaypoint(const UClass* waypointClass, AActor* waypoint, const FString& newName);

	// The waypoint of that class registered under name, or null if there is none (e.g. a step names a deleted waypoint).
	// A name no waypoint holds now finds the waypoint last renamed from it (RenameWaypoint)
	AActor* GetWaypointByName(const UClass* waypointClass, const FString& name) const {
		const FString typeKey{ GetTypeKey(waypointClass) };
		const TMap<FString, AActor*>* map{ waypointStore.Find(typeKey) };
		AActor* const* waypoint{ map ? map->Find(name) : nullptr };
		if (!waypoint) {
			const TMap<FString, AActor*>* aliases{ waypointAliases.Find(typeKey) };
			waypoint = aliases ? aliases->Find(name) : nullptr;
		}
		return waypoint ? *waypoint : nullptr;
	}

	template <typename WaypointType>
	AActor* GetWaypointByName(const FString& name) const {
		return GetWaypointByName(WaypointType::StaticClass(), name);
	}

	/** Every waypoint of that class by name, or null if none has registered. */
	const TMap<FString, AActor*>* GetWaypointsOfType(const UClass* waypointClass) const {
		return waypointStore.Find(GetTypeKey(waypointClass));
	}

	template <typename WaypointType>
	const TMap<FString, AActor*>* GetWaypointsOfType() const {
		return GetWaypointsOfType(WaypointType::StaticClass());
	}

	const TArray<AActor*>* GetWaypointsOfSet(const UClass* waypointClass, const FString& setName) const {
		return setStore.Find(GetSetKey(waypointClass, setName));
	}

	template <typename WaypointType>
	const TArray<AActor*>* GetWaypointsOfSet(const FString& setName) const {
		return GetWaypointsOfSet(WaypointType::StaticClass(), setName);
	}

	void CreateWaypointSet(const UClass* waypointClass, const FString& setName, const TArray<FString>& nameList) {
		TArray<AActor*>& set{ setStore.FindOrAdd(GetSetKey(waypointClass, setName)) };

		for (AActor* old : set) {
			if (TArray<FString>* oldList{ waypointSetTracker.Find(old) }) oldList->Remove(setName);
		}
		set.Empty(nameList.Num());

		for (const FString& name : nameList) {
			if (AActor* waypoint{ GetWaypointByName(waypointClass, name) }) {
				set.Add(waypoint);
				waypointSetTracker.FindOrAdd(waypoint).Add(setName);
			}
		}
	}

	template <typename WaypointType>
	void CreateWaypointSet(const FString& setName, const TArray<FString>& nameList) {
		CreateWaypointSet(WaypointType::StaticClass(), setName, nameList);
	}

	// Adds the waypoint registered under name to the set, creating the set if it doesn't exist.
	void AddWaypointToSet(const UClass* waypointClass, const FString& setName, const FString& name) {
		AActor* waypoint{ GetWaypointByName(waypointClass, name) };
		if (!waypoint) return;

		setStore.FindOrAdd(GetSetKey(waypointClass, setName)).AddUnique(waypoint);
		waypointSetTracker.FindOrAdd(waypoint).AddUnique(setName);
	}

	template <typename WaypointType>
	void AddWaypointToSet(const FString& setName, const FString& name) {
		AddWaypointToSet(WaypointType::StaticClass(), setName, name);
	}

	// Removes the waypoint registered under name from the set.
	void RemoveWaypointFromSet(const UClass* waypointClass, const FString& setName, const FString& name) {
		TArray<AActor*>* set{ setStore.Find(GetSetKey(waypointClass, setName)) };
		AActor* waypoint{ GetWaypointByName(waypointClass, name) };

		if (!set) return;
		set->Remove(waypoint);
		
		TArray<FString>* setList{ waypointSetTracker.Find(waypoint) };
		if (setList) setList->Remove(setName);
	}

	template <typename WaypointType>
	void RemoveWaypointFromSet(const FString& setName, const FString& name) {
		RemoveWaypointFromSet(WaypointType::StaticClass(), setName, name);
	}

	// Deletes the whole set. Does not remove the waypoints.
	void RemoveSet(const UClass* waypointClass, const FString& setName) {
		TArray<AActor*>* set{ setStore.Find(GetSetKey(waypointClass, setName)) };
		if (!set) return;

		for (AActor* waypoint : *set) {
			TArray<FString>* setList{ waypointSetTracker.Find(waypoint) };
			if (setList) setList->Remove(setName);
		}

		setStore.Remove(GetSetKey(waypointClass, setName));
	}

	template <typename WaypointType>
	void RemoveSet(const FString& setName) {
		RemoveSet(WaypointType::StaticClass(), setName);
	}

	// Called by a waypoint that was moved or turned and has stopped (ABaseWaypoint::GetSettledPose); fromPose is its settled
	// pose before, which its agents' spots are in. Only queues it (moved twice before then: the first fromPose): its agents
	// are changed in Tick, as changing them now could clash with Mass running on other threads
	void MovedWaypoint(ABaseWaypoint* waypoint, const FTransform& fromPose);

	// Where an agent walking to the waypoint aims for: a spot in its arrival area drawn from random (the agent's
	// FCrowdAgentFragment::Random), moved onto the navmesh near it (ProjectDestination)
	FVector GetWalkDestination(const ABaseWaypoint& waypoint, const FRandomStream& random) const;

	// Location moved onto the navmesh near it, or Location itself if there's no navmesh near it (the path request then
	// fails and the agent tries again later)
	FVector ProjectDestination(const FVector& location) const;
	// Same, false (outLocation = location) if there's no navmesh near it
	bool TryProjectDestination(const FVector& location, FVector& outLocation) const;

	// Goes up by one after the navmesh has been rebuilt (a wall placed, moved or removed) or routes changed otherwise
	// (NotifyRoutesChanged), at most every NavChangeInterval. A walking agent whose path is from an older version asks for a new one (FWalkToDestinationTask)
	int32 GetNavVersion() const { return navVersion; }

	// Goes up by one every time the navmesh has been rebuilt, unthrottled: UCrowdCollisionProcessor's cached wall edges
	// (FCrowdGroundFragment::Walls) and the ground UCrowdGroundProcessor lets a standing agent keep
	// (FCrowdGroundFragment::GroundNavGeneration) are only good on the navmesh they were found on
	int32 GetNavGeneration() const { return navGeneration; }

	// Routes changed without a navmesh rebuild (UCrowdZoneSubsystem rebuilt lanes): walking agents re-plan as after one,
	// through the same throttled GetNavVersion bump
	void NotifyRoutesChanged() { bNavChanged = true; }

	// Sets the Destination of each queued waypoint's agents to its new position and wakes their StateTrees, whose
	// FWalkToDestinationTask then finds a path there. Tick calls it; public for the tests. Game thread, outside Mass processing only
	void UpdateAgentsOfMovedWaypoints(FMassEntityManager& entityManager);

	void AddAgentToWaypoint(AActor* waypoint, FMassEntityHandle agent);
	void RemoveAgentFromWaypoint(AActor* waypoint, FMassEntityHandle agent);

	// How many agents are listed as heading to the waypoint (dead ones included until the next refresh drops them)
	int32 GetNumAgentsOf(const AActor* waypoint) const;

	// Drops destroyed agents from every waypoint's list now, e.g. after a restart removed the whole crowd
	void ForgetDestroyedAgents();

	// The step's target: the named waypoint, or for a SET step a member of the set drawn from random (the agent's
	// FCrowdAgentFragment::Random); without one, unseeded
	AActor* ChooseRandomWaypoint(const FControllerEntry& controllerEntry, const FRandomStream& random) const;
	AActor* ChooseRandomWaypoint(const FControllerEntry& controllerEntry) const;

private:
	static FString GetSetKey(const UClass* waypointClass, const FString& setName) {
		return setName + GetTypeKey(waypointClass);
	}

	//   class path    name     pointer
	TMap<FString, TMap<FString, AActor*>> waypointStore;

	// Old names of renamed waypoints (RenameWaypoint), only looked at when no waypoint holds the name
	//   class path    old name  pointer
	TMap<FString, TMap<FString, AActor*>> waypointAliases;

	//   set name        pointer
	TMap<FString, TArray<AActor*>> setStore;

	//   pointer         set list
	TMap<AActor*, TArray<FString>> waypointSetTracker;

	// Wakes the StateTrees of these agents so their running tasks look at what changed: all now, or each at a random time
	// within spreadSeconds
	void SignalAgents(const TArray<FMassEntityHandle>& agents, float spreadSeconds = 0.f) const;

	// Moves the Destination of each of the waypoint's living agents with it: its own spot in the area, from fromPose to where
	// it is now (ABaseWaypoint::FollowSpot), onto the navmesh. Drops the handles of destroyed ones from agents, and adds the
	// living ones to outAlive. fromPose the settled pose (a navmesh rebuild): each spot pulled into the area and projected again
	void RefreshAgentsOf(const ABaseWaypoint& waypoint, const FTransform& fromPose, TArray<FMassEntityHandle>& agents,
		FMassEntityManager& entityManager, TArray<FMassEntityHandle>& outAlive) const;

	UFUNCTION()
	void OnNavigationGenerationFinished(ANavigationData* navData);

	TMap<AActor*, TArray<FMassEntityHandle>> agentStore;

	// Waypoints moved since the last UpdateAgentsOfMovedWaypoints, with their settled pose before the move
	TMap<TWeakObjectPtr<ABaseWaypoint>, FTransform> movedWaypoints;

	int32 navVersion{};

	int32 navGeneration{};

	// The navmesh was rebuilt, or routes changed (NotifyRoutesChanged), since navVersion last went up
	bool bNavChanged{ false };

	// Seconds until navVersion may go up again. Dragging a wall rebuilds the navmesh many times a second, and each
	// version makes every walking agent find a new path
	float navChangeCooldown{};
	static constexpr float NavChangeInterval{ 0.5f };
};
