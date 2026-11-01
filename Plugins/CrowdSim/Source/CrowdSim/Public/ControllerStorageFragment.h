#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "SpawnerWaypoint.h"
#include "ControllerStorageFragment.generated.h"

USTRUCT()
struct CROWDSIM_API FControllerStorageFragment : public FMassConstSharedFragment
{
	GENERATED_BODY()

	// A UPROPERTY so it counts in the CRC that GetOrCreateConstSharedFragment shares fragments by: without it every
	// spawner's list hashed the same, and all spawners in a level got the first spawner's steps
	UPROPERTY()
	TArray<FControllerEntry> ControllerList;
};
