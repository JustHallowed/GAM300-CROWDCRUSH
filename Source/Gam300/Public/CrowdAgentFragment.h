#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"

#include "CrowdAgentFragment.generated.h"

USTRUCT()
struct GAM300_API FCrowdAgentFragment : public FMassFragment { 
	GENERATED_BODY()

	UPROPERTY()
	FVector SpawnOrigin = FVector::ZeroVector;

	UPROPERTY()
	int32 CrowdID{};

	UPROPERTY()
	float WanderRadius{};
};
