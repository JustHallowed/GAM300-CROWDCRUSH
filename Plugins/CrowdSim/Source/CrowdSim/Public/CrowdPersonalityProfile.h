#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Math/Interval.h"
#include "CrowdPersonality.h"
#include "CrowdPersonalityProfile.generated.h"

USTRUCT(BlueprintType)
struct FCrowdFloatRange {
	GENERATED_BODY()

	FCrowdFloatRange() : Min(0.f), Max(1.f) { }
	FCrowdFloatRange(float _Min, float _Max) : Min(FMath::Clamp(_Min, 0.f, 1.f)), Max(FMath::Clamp(_Max, 0.f, 1.f)) { }

	inline float GetRandomValue() const { return FMath::FRandRange(Min, Max); }
	inline FFloatInterval ToFloatInterval() const { return FFloatInterval(Min, Max); }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Min{ 0.0f };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Max{ 1.0f };
};

UCLASS()
class CROWDSIM_API UCrowdPersonalityProfile : public UDataAsset {
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category = "Personality")
	//FFloatInterval Pace{ 0.4f, 0.7f };
	FCrowdFloatRange Pace{ 0.4f, 0.7f };

	UPROPERTY(EditAnywhere, Category = "Personality")
	//FFloatInterval Curiosity{ 0.2f, 0.6f };
	FCrowdFloatRange Curiosity{ 0.2f, 0.6f };

	UPROPERTY(EditAnywhere, Category = "Personality")
	//FFloatInterval Sociability{ 0.f, 0.5f };
	FCrowdFloatRange Sociability{ 0.f, 0.5f };

	UPROPERTY(EditAnywhere, Category = "Personality")
	//FFloatInterval Patience{ 0.3f, 0.8f };
	FCrowdFloatRange Patience{ 0.3f, 0.8f };

	UPROPERTY(EditAnywhere, Category = "Personality")
	//FFloatInterval Nervousness{ 0.1f, 0.5f };
	FCrowdFloatRange Nervousness{ 0.1f, 0.5f };

	FCrowdPersonality Roll() const;
};
