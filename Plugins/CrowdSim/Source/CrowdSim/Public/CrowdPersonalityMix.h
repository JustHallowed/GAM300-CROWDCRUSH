#pragma once

#include "CoreMinimal.h"
#include "CrowdPersonalityMix.generated.h"

class UCrowdPersonalityProfile;

/** One personality in a spawner's mix: how much of its crowd is this profile. Weight is relative (0..100 for convenience): the share is the weight over the sum of all of them, so 50 and 20 are 71 % and 29 % */
USTRUCT()
struct CROWDSIM_API FPersonalityMixEntry {
	GENERATED_BODY()

	UPROPERTY(EditAnywhere)
	TObjectPtr<UCrowdPersonalityProfile> Profile;

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "100"))
	float Weight{ 0.f };

	bool operator==(const FPersonalityMixEntry& Other) const { return Profile == Other.Profile && Weight == Other.Weight; }
};

/** Which personality each agent of a mixed spawner gets: the pure part (no world, no assets) */
namespace CrowdPersonalityMix {
	// The weights of a mix, in order; an entry without a profile (its asset is gone) has none
	inline TArray<float, TInlineAllocator<16>> WeightsOf(const TArray<FPersonalityMixEntry>& Mix) {
		TArray<float, TInlineAllocator<16>> Weights;
		for (const FPersonalityMixEntry& Entry : Mix) Weights.Add(Entry.Profile ? Entry.Weight : 0.f);
		return Weights;
	}

	// The weights that count: a negative or not-a-number one is nothing
	CROWDSIM_API float Usable(float Weight);

	// The sum of the usable weights
	CROWDSIM_API float Total(TConstArrayView<float> Weights);

	// Which of the weights Unit (0..1, a random draw) falls in, each taking a share of 0..1 by its weight; INDEX_NONE when none has any weight. A zero weight is never
	// picked, whatever Unit is
	CROWDSIM_API int32 Pick(TConstArrayView<float> Weights, float Unit);

	// An entry's share of the whole, 0..1 (0 when the mix has no weight at all)
	CROWDSIM_API float ShareOf(TConstArrayView<float> Weights, int32 Index);
}
