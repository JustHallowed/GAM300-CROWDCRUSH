#pragma once

#include "CoreMinimal.h"
#include "CrowdZoneTypes.h"
#include "CrowdPersonality.generated.h"

UENUM()
enum class ECrowdTrait : uint8 { PACE, CURIOSITY, SOCIABILITY, PATIENCE, NERVOUSNESS, DEFIANCE };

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

	// How readily it breaks walking rules: 0 never; above, it may walk against a lane zone's flow where the zone allows it
	// (FCrowdLanePreference::FromPersonality). 0 by default: an agent without a profile keeps to the rules
	UPROPERTY()
	float Defiance{ 0.f };

	// A disabled agent (a wheelchair user, someone who can't use stairs or a narrow gate): rolled from
	// UCrowdPersonalityProfile::DisabledChance. It boards a lift first and has no reluctance to take one. Which zones it never uses is
	// BlockedZones
	UPROPERTY()
	bool bDisabled{ false };

	// The kinds of zone (ECrowdZoneKind flags) it never goes through, whatever the way round costs it: the profile's BlockedZones for a
	// disabled agent, none for the rest
	UPROPERTY()
	uint8 BlockedZones{ 0 };

	ECrowdZoneKind GetBlockedZones() const { return ECrowdZoneKind(BlockedZones); }

	// Stats in real units, rolled from UCrowdPersonalityProfile. 0 = not set (no profile): Set Walk Speed then uses the
	// movement default, UCrowdCollisionProcessor the Crowd & Ambient Settings personal space
	UPROPERTY()
	float WalkSpeed{ 0.f };	// cm/s

	UPROPERTY()
	float PersonalSpace{ 0.f };	// body radius kept clear of others, cm

	// The body radius this agent keeps clear, cm: its own, or DefaultCm (the Crowd & Ambient Settings personal space) without one
	float GetPersonalSpace(float DefaultCm) const { return PersonalSpace > 0.f ? PersonalSpace : DefaultCm; }

	// Its own walking speed (cm/s): its profile's, or DefaultSpeed (the agent config's) without one, never above MaxSpeed.
	// Set Walk Speed, Walk To Destination, Queue At Gate and the belts all walk it at this
	float GetWalkSpeed(float DefaultSpeed, float MaxSpeed) const { return FMath::Min(WalkSpeed > 0.f ? WalkSpeed : DefaultSpeed, MaxSpeed); }

	float Get(ECrowdTrait Trait) const {
		switch (Trait) {
			case ECrowdTrait::PACE: return Pace;
			case ECrowdTrait::CURIOSITY: return Curiosity;
			case ECrowdTrait::SOCIABILITY: return Sociability;
			case ECrowdTrait::PATIENCE: return Patience;
			case ECrowdTrait::NERVOUSNESS: return Nervousness;
			case ECrowdTrait::DEFIANCE: return Defiance;
		}
		return 0.5f;
	}
};
