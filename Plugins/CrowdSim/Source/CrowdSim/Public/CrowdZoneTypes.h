#pragma once

#include "CoreMinimal.h"
#include "CrowdZoneTypes.generated.h"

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

// How a corridor zone works: its flow, and a moving walkway or escalator
USTRUCT()
struct FCrowdZoneSettings {
	GENERATED_BODY()

	UPROPERTY()
	ECrowdLaneFlow Flow{ ECrowdLaneFlow::TwoWay };

	// Escalator or travelator: agents in the zone are carried along its flow at this speed on top of their own walking
	// (along the way each walks in a two-way zone). 0: an ordinary corridor. cm/s (ACrowdLaneZone shows it in m/s)
	UPROPERTY()
	float BeltCmPerSecond{ 0.f };

	// Alternating only: how long (s) it keeps taking agents its current way once others are waiting for the other way
	UPROPERTY()
	float MaxHoldSeconds{ 10.f };

	bool operator==(const FCrowdZoneSettings&) const = default;
};
