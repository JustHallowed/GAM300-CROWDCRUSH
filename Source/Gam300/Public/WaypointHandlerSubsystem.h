// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include <string>
#include <typeinfo>
#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "WaypointHandlerSubsystem.generated.h"

struct FControllerEntry;

/**
 * 
 */
UCLASS()
class GAM300_API UWaypointHandlerSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static FString GetTypeKey(const UClass* waypointClass) {
		return waypointClass->GetPathName();
	}


	FString RegisterWaypoint(const UClass* waypointClass, AActor* waypoint, const FString& name) {
		const FString typeKey{ GetTypeKey(waypointClass) };
		auto& map{ waypointStore.FindOrAdd(typeKey) };

		const FString finalName{ name.IsEmpty() ? waypointClass->GetName() + TEXT("_") + FString::FromInt(map.Num()) : name };
		map.Add(finalName, waypoint);

		UE_LOG(LogCore, Display, TEXT("Added waypoint of type: %s, name: %s"), *typeKey, *finalName);
		return finalName;
	}

	template<typename WaypointType>
	FString RegisterWaypoint(AActor* waypoint, const FString& name) {
		return RegisterWaypoint(WaypointType::StaticClass(), waypoint, name);
	}

	void DeregisterWaypoint(const UClass* waypointClass, const FString& name) {
		waypointStore.FindChecked(GetTypeKey(waypointClass)).Remove(name);
		UE_LOG(LogCore, Display, TEXT("Removed waypoint of type: %s, name: %s"), *GetTypeKey(waypointClass), *name);
	}

	template<typename WaypointType>
	void DeregisterWaypoint(const FString& name) {
		DeregisterWaypoint(WaypointType::StaticClass(), name);
	}


	AActor* GetWaypointByName(const UClass* waypointClass, const FString& name) const {
		return waypointStore.FindChecked(GetTypeKey(waypointClass)).FindChecked(name);
	}

	template <typename WaypointType>
	AActor* GetWaypointByName(const FString& name) const {
		return GetWaypointByName(WaypointType::StaticClass(), name);
	}

	const TMap<FString, AActor*>& GetWaypointsOfType(const UClass* waypointClass) const {
		return waypointStore.FindChecked(GetTypeKey(waypointClass));
	}

	template <typename WaypointType>
	const TMap<FString, AActor*>& GetWaypointsOfType() const {
		return GetWaypointsOfType(WaypointType::StaticClass());
	}

	const TArray<AActor*>& GetWaypointsOfSet(const UClass* waypointClass, const FString& setName) const {
		return setStore.FindChecked(setName + GetTypeKey(waypointClass));
	}

	template <typename WaypointType>
	const TArray<AActor*>& GetWaypointsOfSet(const FString& setName) const {
		return GetWaypointsOfSet(WaypointType::StaticClass(), setName);
	}

	void CreateWaypointSet(const UClass* waypointClass, const FString& setName, const TArray<FString>& nameList) {
		const TMap<FString, AActor*>& source{ waypointStore.FindChecked(GetTypeKey(waypointClass)) };

		TArray<AActor*>& set{ setStore.FindOrAdd(setName + GetTypeKey(waypointClass)) };
		set.Empty(nameList.Num());

		for (const FString& name : nameList) {
			set.Add(source.FindChecked(name));
		}
	}

	template <typename WaypointType>
	void CreateWaypointSet(const FString& setName, const TArray<FString>& nameList) {
		CreateWaypointSet(WaypointType::StaticClass(), setName, nameList);
	}

	void MovedWaypoint(AActor* waypoint);
	void AddAgentToWaypoint(AActor* waypoint, FMassEntityHandle agent);
	void RemoveAgentFromWaypoint(AActor* waypoint, FMassEntityHandle agent);
	AActor* ChooseRandomWaypoint(const FControllerEntry& controllerEntry);

private:
	//   class path    name     pointer
	TMap<FString, TMap<FString, AActor*>> waypointStore;

	//   set name        pointer
	TMap<FString, TArray<AActor*>> setStore;

	TMap<AActor*, TArray<FMassEntityHandle>> agentStore;
};