// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include <string>
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "WaypointHandlerSubsystem.generated.h"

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

	template<typename WaypointType>
	std::string RegisterWaypoint(const FVector& position, const std::string& name) {
		waypointStore.FindOrAdd(ANSI_TO_TCHAR(typeid(WaypointType).name())).Add(ANSI_TO_TCHAR(name.c_str()), position);
	}

	template<typename WaypointType>
	std::string RegisterWaypoint(const FVector& position, const FString& name) {
		waypointStore.FindOrAdd(ANSI_TO_TCHAR(typeid(WaypointType).name())).Add(name, position);
	}

	template<typename WaypointType>
	void DeregisterWaypoint(const std::string& name) {
		waypointStore.FindOrAdd(ANSI_TO_TCHAR(typeid(WaypointType).name())).FindAndRemoveChecked(ANSI_TO_TCHAR(name.c_str()));
	}

	template<typename WaypointType>
	void DeregisterWaypoint(const FString& name) {
		waypointStore.FindOrAdd(ANSI_TO_TCHAR(typeid(WaypointType).name())).FindAndRemoveChecked(name);
	}

	template <typename WaypointType>
	const TMap<std::string, FVector>& GetWaypointsOfType() {
		return waypointStore.Find(ANSI_TO_TCHAR(typeid(WaypointType).name()));
	}

	template <typename WaypointType>
	const TMap<std::string, FVector>& GetWaypointsOfSet(const std::string& setName) {
		return setStore.Find(ANSI_TO_TCHAR((setName + typeid(WaypointType).name()).c_str()));
	}

	template <typename WaypointType>
	const TMap<std::string, FVector>& GetWaypointsOfSet(const FString& setName) {
		return setStore.Find(setName + ANSI_TO_TCHAR(typeid(WaypointType).name()));
	}

	template <typename WaypointType>
	void CreateWaypointSet(const std::string& setName, const TArray<FString>& nameList) {
		auto& map = setStore.FindOrAdd(ANSI_TO_TCHAR((setName + typeid(WaypointType).name()).c_str()));
		map->Empty(nameList.Num());

		for (FString& name : nameList) {
			map->Add(name, waypointStore.Find(ANSI_TO_TCHAR(typeid(WaypointType).name()))->Find(name));
		}
	}

	template <typename WaypointType>
	void CreateWaypointSet(const FString& setName, const TArray<FString>& nameList) {
		auto& map = setStore.FindOrAdd(setName + ANSI_TO_TCHAR(typeid(WaypointType).name()));
		map->Empty(nameList.Num());

		for (FString& name : nameList) {
			map->Add(name, waypointStore.Find(ANSI_TO_TCHAR(typeid(WaypointType).name()))->Find(name));
		}
	}

private:
	//   type              name         position
	TMap<FString, TMap<FString, FVector>> waypointStore;

	//   type + setname     waypoint names
	TMap<FString, TMap<FString, FVector>> setStore;

};
