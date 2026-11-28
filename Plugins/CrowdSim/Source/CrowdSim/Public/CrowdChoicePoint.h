#pragma once

#include "CoreMinimal.h"
#include "CrowdChoicePoint.generated.h"

// What a choice point is: a place an agent's route picks between ways (a lane-only zone: which gantry or escalator) or hands it over (a lift's lobby)
UENUM()
enum class ECrowdChoiceKind : uint8 {
	None,
	Zone,
	Lift
};

/**
 * A choice point an agent is heading for: its kind and the id within it (a zone's or a lift's). Equality is both, so a zone and a lift of the same number are
 * different points. A new kind of point (a doorway, a stair) is a new kind here, not a new range of numbers.
 */
USTRUCT()
struct CROWDSIM_API FCrowdChoicePoint {
	GENERATED_BODY()

	UPROPERTY()
	ECrowdChoiceKind Kind{ ECrowdChoiceKind::None };

	UPROPERTY()
	int32 Id{ INDEX_NONE };

	bool IsValid() const { return Kind != ECrowdChoiceKind::None; }
	bool operator==(const FCrowdChoicePoint& Other) const { return Kind == Other.Kind && Id == Other.Id; }

	static FCrowdChoicePoint Zone(int32 ZoneId) { return { ECrowdChoiceKind::Zone, ZoneId }; }
	static FCrowdChoicePoint Lift(int32 LiftId) { return { ECrowdChoiceKind::Lift, LiftId }; }

	// A number to hash an agent's seed with, different for every point
	int32 HashKey() const { return int32(HashCombine(GetTypeHash(uint8(Kind)), GetTypeHash(Id))); }
};
