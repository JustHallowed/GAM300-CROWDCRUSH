#pragma once

#include <string>
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "WaypointHandlerSubsystem.generated.h"

UCLASS()
class GAM300_API UWaypointHandlerSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	template<typename WaypointType>
	std::string RegisterWaypoint(AActor* waypoint, const std::string& name) {
		FString tname = ANSI_TO_TCHAR(typeid(WaypointType).name());
		auto& map = waypointStore.FindOrAdd(tname);
		if (name.empty()) {
			int size = map.Num();
			map.Add(tname + TEXT("_") + FString::FromInt(size), waypoint);
			UE_LOG(LogCore, Display, TEXT("Added waypoint of type: %s, name: %s"), *tname, *(tname + TEXT("_") + FString::FromInt(size)));
			return std::string(typeid(WaypointType).name()) + "_" + std::to_string(size);
		}
		else {
			map.Add(ANSI_TO_TCHAR(name.c_str()), waypoint);
			UE_LOG(LogCore, Display, TEXT("Added waypoint of type: %s, name: %s"), *tname, ANSI_TO_TCHAR(name.c_str()));
			return name;
		}

	}

	template<typename WaypointType>
	FString RegisterWaypoint(AActor* waypoint, const FString& name) {
		FString tname = ANSI_TO_TCHAR(typeid(WaypointType).name());
		auto& map = waypointStore.FindOrAdd(tname);

		if (name.IsEmpty()) {
			int size = map.Num();
			map.Add(tname + TEXT("_") + FString::FromInt(size), waypoint);
			UE_LOG(LogCore, Display, TEXT("Added waypoint of type: %s, name: %s"), *tname, *(tname + TEXT("_") + FString::FromInt(size)));
			return tname + TEXT("_") + FString::FromInt(size);
		}
		else {
			map.Add(name, waypoint);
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
	const TMap<FString, AActor*>* GetWaypointsOfType() const {
		return waypointStore.Find(ANSI_TO_TCHAR(typeid(WaypointType).name()));
	}

	template <typename WaypointType>
	const TMap<FString, AActor*>* GetWaypointsOfSet(const std::string& setName) const {
		return GetWaypointsOfSet<WaypointType>(FString(ANSI_TO_TCHAR(setName.c_str())));
	}

	template <typename WaypointType>
	const TMap<FString, AActor*>* GetWaypointsOfSet(const FString& setName) const {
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
		const FString TypeName{ ANSI_TO_TCHAR(typeid(WaypointType).name()) };

		auto const* Registered{ waypointStore.Find(TypeName)};
		if (!Registered) { UE_LOG(LogCore, Warning, TEXT("CreateWaypointSet: no waypoints registered for type %s"), *TypeName) };

		auto& map = setStore.FindOrAdd(setName + TypeName);
		map.Empty(nameList.Num());

		for (FString& name : nameList) {
			if(AActor* const* Actor = Registered->Find(name)) map.Add(name, *Actor);
			else UE_LOG(LogCore, Warning, TEXT("CreateWaypointSet: waypoint '%s' not found for type %s"), *name, *TypeName);
		}
	}

private:
	//   type          name     pointr
	TMap<FString, TMap<FString, AActor*>> waypointStore;

	//   type + setname     waypoint names
	TMap<FString, TMap<FString, AActor*>> setStore;

};
