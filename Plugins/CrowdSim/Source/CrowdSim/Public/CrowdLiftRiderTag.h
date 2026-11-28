#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "CrowdLiftRiderTag.generated.h"

// On every agent a lift has aboard (walking in, standing in the cabin, walking out): UCrowdLiftRiderProcessor moves it, and the processors that keep
// agents on the navmesh and push them apart (ground, collision, passing, belts) leave it alone, as the cabin is not on the navmesh and the lift
// decides where each stands. A tag, so an agent without it costs those queries nothing
USTRUCT()
struct CROWDSIM_API FCrowdLiftRiderTag : public FMassTag {
	GENERATED_BODY()
};
