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
	std::string RegisterWaypoint(const FVector& position, const std::string& name = "") {
		FString tname = ANSI_TO_TCHAR(typeid(WaypointType).name());
		auto& map = waypointStore.FindOrAdd(tname);
		if (name.empty()) {
			int size = map.Num();
			map.Add(tname + TEXT("_") + FString::FromInt(size), position);
			UE_LOG(LogCore, Display, TEXT("Added waypoint of type: %s, name: %s"), *tname, *(tname + TEXT("_") + FString::FromInt(size)));
			return std::string(typeid(WaypointType).name()) + "_" + std::to_string(size);
		}
		else {
			map.Add(ANSI_TO_TCHAR(name.c_str()), position);
			UE_LOG(LogCore, Display, TEXT("Added waypoint of type: %s, name: %s"), *tname, ANSI_TO_TCHAR(name.c_str()));
			return name;
		}

	}

	template<typename WaypointType>
	FString RegisterWaypoint(const FVector& position, const FString& name = TEXT("")) {
		FString tname = ANSI_TO_TCHAR(typeid(WaypointType).name());
		auto& map = waypointStore.FindOrAdd(tname);

		if (name.IsEmpty()) {
			int size = map.Num();
			map.Add(tname + TEXT("_") + FString::FromInt(size), position);
			UE_LOG(LogCore, Display, TEXT("Added waypoint of type: %s, name: %s"), *tname, *(tname + TEXT("_") + FString::FromInt(size)));
			return tname + TEXT("_") + FString::FromInt(size);
		}
		else {
			map.Add(name, position);
			UE_LOG(LogCore, Display, TEXT("Added waypoint of type: %s, name: %s"), *tname, *name);
			return name;
		}
	}

	template<typename WaypointType>
	void DeregisterWaypoint(const std::string& name) {
		waypointStore.FindOrAdd(ANSI_TO_TCHAR(typeid(WaypointType).name())).Remove(ANSI_TO_TCHAR(name.c_str()));
		UE_LOG(LogCore, Display, TEXT("Removed waypoint of type: %s, name: %s"), ANSI_TO_TCHAR(typeid(WaypointType).name()), ANSI_TO_TCHAR(name.c_str()));
	}

	template<typename WaypointType>
	void DeregisterWaypoint(const FString& name) {
		waypointStore.FindOrAdd(ANSI_TO_TCHAR(typeid(WaypointType).name())).Remove(name);
		UE_LOG(LogCore, Display, TEXT("Removed waypoint of type: %s, name: %s"), ANSI_TO_TCHAR(typeid(WaypointType).name()), *name);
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
