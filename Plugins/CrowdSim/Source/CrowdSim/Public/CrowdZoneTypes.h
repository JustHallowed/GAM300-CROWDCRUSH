#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "CrowdZoneTypes.generated.h"

// An agent as UCrowdZoneAgentProcessor sees it each frame (UCrowdZoneSubsystem::CountAgents)
struct FCrowdZoneAgentSample {
	FMassEntityHandle Entity;
	FVector Location{ FVector::ZeroVector };
	// Walking, not standing (or nudged about where it waits)
	bool bMoving{ false };
	// cm/s (zero where unknown)
	FVector Velocity{ FVector::ZeroVector };
};

// Which ways a corridor zone's lanes go (hybrid navigation, ACrowdLaneZone). How agents are let through: CrowdZoneFlow
UENUM()
enum class ECrowdLaneFlow : uint8 {
	// Half the lanes each way, walkers keeping left
	TwoWay,
	// Every lane along the zone's arrow; agents going the other way find another route, or wait
	OneWay,
	// Every lane one way at a time, like a gantry: it switches once the zone has emptied, and stops taking agents its current
	// way MaxHoldSeconds after agents start waiting for the other way, so it does empty
	Alternating,
};

/**
 * The kinds of zone a personality can be kept out of: a profile ticks the ones its disabled agents never use
 * (UCrowdPersonalityProfile::BlockedZones), so who may use what is data, not code. What kind a zone is comes from how it is set up
 * (CrowdZoneFlow::KindsOf), and an accessible zone is none of them.
 */
UENUM(meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class ECrowdZoneKind : uint8 {
	None = 0,
	// A gate (it lets a few agents in at a time, a Max inside) that is not accessible: the standard fare gantry
	StandardGate = 1 << 0,
	// A belt that climbs (more than FCrowdRouteChoiceTuning::EscalatorMinRiseCm): an escalator, not a flat travelator
	Escalator = 1 << 1,
};
ENUM_CLASS_FLAGS(ECrowdZoneKind);

// How a corridor zone works: its flow and lanes, a moving walkway or escalator, and how many agents it takes at a time
USTRUCT()
struct FCrowdZoneSettings {
	GENERATED_BODY()

	UPROPERTY()
	ECrowdLaneFlow Flow{ ECrowdLaneFlow::TwoWay };

	// How many lanes (lines of traffic) it has: 0 as many as fit its width (UCrowdLaneSettings' LaneWidth apart); more,
	// that many sharing its width (a two-way zone at least one each way)
	UPROPERTY()
	int32 LaneCount{ 0 };

	// One-way or alternating: nobody goes against its flow (a gantry). Off, agents whose personality lets them
	// (FCrowdLanePreference::AgainstFlowDetour, from Defiance) may walk against it rather than go a long way round or wait
	UPROPERTY()
	bool bFlowMandatory{ true };

	// Escalator or travelator: agents in the zone are carried along the lane they're on at this speed, on top of their own
	// walking (so walking against it, they're slowed by as much). 0: an ordinary corridor. cm/s (ACrowdLaneZone shows it
	// in m/s)
	UPROPERTY()
	float BeltCmPerSecond{ 0.f };

	// Alternating only: how long (s) it keeps taking agents its current way once others are waiting for the other way
	UPROPERTY()
	float MaxHoldSeconds{ 10.f };

	// How many agents may be in it at a time (a gantry: 1); others wait at its mouth (FCrowdZoneGate). 0: no limit
	UPROPERTY()
	int32 MaxAgentsInside{ 0 };

	// Built for everyone, wheelchairs included (the accessible gantry, the lift): not a standard gate or an escalator whatever its
	// Max inside or belt (CrowdZoneFlow::KindsOf). From the zone's class (ACrowdLaneZone::IsAccessible), not saved
	UPROPERTY()
	bool bAccessible{ false };

	// With a Max inside: how deep (cm) an agent let in goes before it makes room for the next one (FCrowdZoneGate::Update),
	// the zone's own (ACrowdLaneZone::GetPassDepth: an object such as a gantry knows where its paddles are). 0: once it's out
	UPROPERTY()
	float PassDepth{ 0.f };

	bool operator==(const FCrowdZoneSettings&) const = default;
};
