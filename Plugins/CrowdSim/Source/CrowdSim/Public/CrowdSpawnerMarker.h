#pragma once

#include "CoreMinimal.h"

class AActor;
class USceneComponent;
class UStaticMeshComponent;

//Share by two spawners (ASpawnerWaypoint and the old ACrowdSpawner): their floor marker and default agent config.
namespace CrowdSpawnerMarker {
	//Agent config used when spwaner has none, load in beginplay not in ctor
	extern const TCHAR* const DefaultEntityConfigPath;

	//Creates the orange floor disc at Owner's pivot. Call from the constructor.
	//Visible in game so the spawner can be clicked; agents and the navmesh ignore it.
	UStaticMeshComponent* CreateMarker(AActor& Owner, USceneComponent* Parent);

	//Tints the marker translucent orange. Call from both OnConstruction and BeginPlay
	void ApplyTint(UStaticMeshComponent& Marker);
}
