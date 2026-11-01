#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "ControllerIndexFragment.generated.h"

USTRUCT()
struct CROWDSIM_API FControllerIndexFragment : public FMassFragment
{
	GENERATED_BODY()

	// Position of the entity's current controller within the shared controller sequence
	UPROPERTY()
	int32 Index = 0;

	UPROPERTY()
	bool bDone = false;
};