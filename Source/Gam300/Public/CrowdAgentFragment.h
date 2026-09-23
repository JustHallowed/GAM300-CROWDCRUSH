#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"

#include "CrowdAgentFragment.generated.h"

USTRUCT()
struct GAM300_API FCrowdAgentFragment : public FMassFragment { 
	GENERATED_BODY()
	
	UPROPERTY()
	int32 CrowdID = 0;

	UPROPERTY()
	FVector Destination = FVector::ZeroVector;
};
