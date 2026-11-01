#pragma once

#include "CoreMinimal.h"
#include "CrowdPersonality.generated.h"

UENUM()
enum class ECrowdTrait : uint8 { PACE, CURIOSITY, SOCIABILITY, PATIENCE, NERVOUSNESS };

USTRUCT()
struct CROWDSIM_API FCrowdPersonality {
	GENERATED_BODY()
	
	UPROPERTY()
	float Pace{ 0.5f };

	UPROPERTY()
	float Curiosity{ 0.5f };

	UPROPERTY()
	float Sociability{ 0.5f };

	UPROPERTY()
	float Patience{ 0.5f };

	UPROPERTY()
	float Nervousness{ 0.5f };

	float Get(ECrowdTrait Trait) const {
		switch (Trait) {
			case ECrowdTrait::PACE: return Pace;
			case ECrowdTrait::CURIOSITY: return Curiosity;
			case ECrowdTrait::SOCIABILITY: return Sociability;
			case ECrowdTrait::PATIENCE: return Patience;
			case ECrowdTrait::NERVOUSNESS: return Nervousness;
		}

		return 0.5f;
	}
};
