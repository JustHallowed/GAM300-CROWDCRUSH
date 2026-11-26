#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Math/Interval.h"
#include "CrowdPersonality.h"
#include "CrowdPersonalityProfile.generated.h"

struct FPropertyTag;

USTRUCT(BlueprintType)
struct CROWDSIM_API FCrowdFloatRange {
	GENERATED_BODY()

	FCrowdFloatRange() : Min(0.f), Max(1.f) { }
	FCrowdFloatRange(float _Min, float _Max) : Min(FMath::Clamp(_Min, 0.f, 1.f)), Max(FMath::Clamp(_Max, 0.f, 1.f)) { }

	inline float GetRandomValue() const { return FMath::FRandRange(Min, Max); }
	inline float GetRandomValue(const FRandomStream& Random) const { return Random.FRandRange(Min, Max); }
	inline FFloatInterval ToFloatInterval() const { return FFloatInterval(Min, Max); }

	// Loads profiles saved while these were FFloatInterval (before 2026-11-02): without it their values were dropped
	// with a "struct type mismatch" warning and every profile got the defaults
	bool SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Min{ 0.0f };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Max{ 1.0f };
};

template<>
struct TStructOpsTypeTraits<FCrowdFloatRange> : public TStructOpsTypeTraitsBase2<FCrowdFloatRange> {
	enum { WithStructuredSerializeFromMismatchedTag = true };
};

/**
 * A kind of passenger (commuter, tourist, ...). A spawner with one set gives each agent it spawns a personality rolled
 * from these ranges (ASpawnerWaypoint::personality); agents of a spawner without one get the neutral FCrowdPersonality.
 * Traits are 0..1 and read by ST_Crowd's tasks and conditions; the stats are in real units.
 */
UCLASS()
class CROWDSIM_API UCrowdPersonalityProfile : public UDataAsset {
	GENERATED_BODY()
public:
	// How quickly it sets off: Pick Duration in Walk (a short hesitation). Not the walking speed, which is WalkSpeed
	UPROPERTY(EditAnywhere, Category = "Traits")
	FCrowdFloatRange Pace{ 0.4f, 0.7f };

	// Chance to stop (Linger) or look around (Wander) between steps
	UPROPERTY(EditAnywhere, Category = "Traits")
	FCrowdFloatRange Curiosity{ 0.2f, 0.6f };

	// Not used by ST_Crowd yet
	UPROPERTY(EditAnywhere, Category = "Traits")
	FCrowdFloatRange Sociability{ 0.f, 0.5f };

	// How long it lingers, and waits before trying again after a failed path (Retry)
	UPROPERTY(EditAnywhere, Category = "Traits")
	FCrowdFloatRange Patience{ 0.3f, 0.8f };

	// Not used by ST_Crowd yet
	UPROPERTY(EditAnywhere, Category = "Traits")
	FCrowdFloatRange Nervousness{ 0.1f, 0.5f };

	// How readily it breaks walking rules: walks against a lane zone's flow where the zone allows it (not "flow mandatory"),
	// rather than going round (the higher, the shorter a way round it takes instead) or waiting. 0: never
	UPROPERTY(EditAnywhere, Category = "Traits")
	FCrowdFloatRange Defiance{ 0.f, 0.f };

	// The chance (0..1) that an agent of this profile is disabled (FCrowdPersonality::bDisabled). 0: none are (and no random number is
	// drawn, so existing profiles roll as before)
	UPROPERTY(EditAnywhere, Category = "Traits", meta = (ClampMin = "0", ClampMax = "1"))
	float DisabledChance{ 0.f };

	// What its disabled agents never go through, ticked per kind of zone (a standard gantry, an escalator): they use the accessible
	// gantry and the lift instead. Untick a kind to let them use it. Nothing is kept from the agents who are not disabled
	UPROPERTY(EditAnywhere, Category = "Traits", meta = (Bitmask, BitmaskEnum = "/Script/CrowdSim.ECrowdZoneKind"))
	uint8 BlockedZones{ uint8(ECrowdZoneKind::StandardGate) | uint8(ECrowdZoneKind::Escalator) };

	// Walking speed, m/s (Set Walk Speed; capped by the agent config's MaxSpeed). Measured adult averages are about
	// 1.3 m/s, older people around 1 m/s, hurrying commuters 1.5+. At least 0.3 m/s: slower than that, Walk To Destination
	// would take a freely walking agent for stuck (FWalkToDestinationTask::MinProgress)
	UPROPERTY(EditAnywhere, Category = "Stats", meta = (ClampMin = "0.3", ClampMax = "3.0", Units = "MetersPerSecond"))
	FFloatInterval WalkSpeed{ 1.2f, 1.45f };

	// Body radius it keeps clear of other agents, m (UCrowdCollisionProcessor: two agents stay at least the sum of their
	// radii apart). 0.28 m is the Crowd & Ambient Settings default, about 4 people/m² packed
	UPROPERTY(EditAnywhere, Category = "Stats", meta = (ClampMin = "0.15", ClampMax = "1.0", Units = "Meters"))
	FFloatInterval PersonalSpace{ 0.26f, 0.3f };

	// Name shown by the agent debug view (crowd.debug.agents); the asset name without "PP_" if empty
	UPROPERTY(EditAnywhere, Category = "Debug")
	FString DisplayName;

	// Colour of this personality in the agent debug view
	UPROPERTY(EditAnywhere, Category = "Debug")
	FLinearColor DebugColor{ FLinearColor::White };

	// A personality drawn from Random (a spawner's stream: the same stream state rolls the same personality)
	FCrowdPersonality Roll(const FRandomStream& Random) const;

	// Same, unseeded
	FCrowdPersonality Roll() const;

	FString GetDisplayName() const;

	// Every profile in the asset registry (loaded), sorted by display name: what a spawner's Personality can be set to
	static TArray<TObjectPtr<UCrowdPersonalityProfile>> FindAll();
};
