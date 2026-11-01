#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Math/Interval.h"
#include "CrowdPersonality.h"
#include "CrowdPersonalityProfile.generated.h"

UCLASS()
class CROWDSIM_API UCrowdPersonalityProfile : public UDataAsset {
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category = "Personality")
	FFloatInterval Pace{ 0.4f, 0.7f };

	UPROPERTY(EditAnywhere, Category = "Personality")
	FFloatInterval Curiosity{ 0.2f, 0.6f };

	UPROPERTY(EditAnywhere, Category = "Personality")
	FFloatInterval Sociability{ 0.f, 0.5f };

	UPROPERTY(EditAnywhere, Category = "Personality")
	FFloatInterval Patience{ 0.3f, 0.8f };

	UPROPERTY(EditAnywhere, Category = "Personality")
	FFloatInterval Nervousness{ 0.1f, 0.5f };

	FCrowdPersonality Roll() const;
};
