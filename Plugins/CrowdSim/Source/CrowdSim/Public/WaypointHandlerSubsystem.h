// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include <string>
#include <typeinfo>
#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "WaypointHandlerSubsystem.generated.h"

class ABaseWaypoint;
struct FControllerEntry;
struct FMassEntityManager;

/**
 * 
 */
UCLASS()
class CROWDSIM_API UWaypointHandlerSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static FString GetTypeKey(const UClass* waypointClass) {
		return waypointClass ? waypointClass->GetPathName() : FString();	// A step with no class set finds nothing
	}


	 //Registers waypoint under name, or under the first free <Class>_<n> if name is empty or already taken
	 //(two waypoints with one name would overwrite each other). Returns the name it got.
	FString RegisterWaypoint(const UClass* waypointClass, AActor* waypoint, const FString& name);

	// Removes the waypoint registered under name, unless another waypoint has that name now.
	void DeregisterWaypoint(const UClass* waypointClass, AActor* waypoint, const FString& name);

	// The waypoint of that class registered under name, or null if there is none (e.g. a step names a deleted waypoint). 
	AActor* GetWaypointByName(const UClass* waypointClass, const FString& name) const {
		const TMap<FString, AActor*>* map{ waypointStore.Find(GetTypeKey(waypointClass)) };
		AActor* const* waypoint{ map ? map->Find(name) : nullptr };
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
		set.Empty(nameList.Num());

		for (const FString& name : nameList) {
			if (AActor* waypoint{ GetWaypointByName(waypointClass, name) }) {
				set.Add(waypoint);
			}
		}
	}

	template <typename WaypointType>
	void CreateWaypointSet(const FString& setName, const TArray<FString>& nameList) {
		CreateWaypointSet(WaypointType::StaticClass(), setName, nameList);
	}

	// Called by a waypoint that was moved and has stopped (ABaseWaypoint::GetSettledLocation). Only queues it: its agents
	// are changed in UpdateAgentsOfMovedWaypoints, as changing them now could clash with Mass running on other threads
	void MovedWaypoint(ABaseWaypoint* waypoint);

	// Sends the agents heading to each queued waypoint to its new position; they stop and ask for a new path.
	// Call only from a game-thread Mass processor (UControllerFloorProcessor)
	void UpdateAgentsOfMovedWaypoints(FMassEntityManager& entityManager);

	void AddAgentToWaypoint(AActor* waypoint, FMassEntityHandle agent);
	void RemoveAgentFromWaypoint(AActor* waypoint, FMassEntityHandle agent);
	AActor* ChooseRandomWaypoint(const FControllerEntry& controllerEntry) const;

private:
	static FString GetSetKey(const UClass* waypointClass, const FString& setName) {
		return setName + GetTypeKey(waypointClass);
	}

	//   class path    name     pointer
	TMap<FString, TMap<FString, AActor*>> waypointStore;

	//   set name        pointer
	TMap<FString, TArray<AActor*>> setStore;

	TMap<AActor*, TArray<FMassEntityHandle>> agentStore;

	// Waypoints moved since the last UpdateAgentsOfMovedWaypoints
	TArray<TWeakObjectPtr<ABaseWaypoint>> movedWaypoints;
};
