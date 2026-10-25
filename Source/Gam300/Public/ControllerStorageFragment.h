#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "SpawnerWaypoint.h"
#include "ControllerStorageFragment.generated.h"

USTRUCT()
struct FControllerStorageFragment : public FMassConstSharedFragment
{
	GENERATED_BODY()

	TArray<FControllerEntry> ControllerList;
};
