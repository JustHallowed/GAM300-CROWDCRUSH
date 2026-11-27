#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"

/**
 * What a lift's rider does, with no world and no Mass: where each stands in the cabin, and the three stages of a ride (walking aboard, standing
 * in the cabin as it moves, walking out). UCrowdLiftSubsystem keeps the riders and UCrowdLiftRiderProcessor (Mass) applies each step to the agent
 * it belongs to; the rules are here so they are tested with explicit values.
 */
namespace CrowdLift {
	enum class ERiderPhase : uint8 {
		// Walking from the lobby to its place in the cabin (the doors are open at its stop)
		Boarding,
		// In its place: it moves with the cabin
		Riding,
		// The doors are open at its stop: walking out to the lobby
		Alighting
	};

	// An agent aboard, or on its way aboard or out
	struct FRider {
		FMassEntityHandle Agent;
		int32 FromStop{ 0 };
		int32 ToStop{ 0 };
		// Its place in the cabin (SlotOffset)
		int32 Slot{ 0 };
		ERiderPhase Phase{ ERiderPhase::Boarding };
		// Its walking speed (cm/s)
		float Speed{ 100.f };
	};

	// What a rider's step needs of the lift now
	struct FRiderContext {
		// Its place in the cabin and the lobby it gets out at (world, cm), and the lobby it came from (where it is put back if the cabin leaves
		// without it)
		FVector Slot{ FVector::ZeroVector };
		FVector Exit{ FVector::ZeroVector };
		FVector Entry{ FVector::ZeroVector };
		// The cabin's floor (cm)
		float CabinHeightCm{ 0.f };
		// The cabin is at the rider's first / last stop with its doors open
		bool bDoorsOpenAtFrom{ false };
		bool bDoorsOpenAtTo{ false };
	};

	struct FRiderStep {
		// Where the agent is this frame
		FVector Location{ FVector::ZeroVector };
		// It is out of the lift's hands now (walked out, or the cabin left without it): the agent is its own again
		bool bRelease{ false };
	};

	// Whether Rider takes room in the cabin: aboard or walking in (one walking out is leaving)
	inline bool TakesRoom(const FRider& Rider) { return Rider.Phase != ERiderPhase::Alighting; }

	// Whether Rider keeps the doors open: walking out, or walking in while the cabin stands open at its first stop (CabinStop)
	inline bool HoldsDoors(const FRider& Rider, int32 CabinStop) {
		return Rider.Phase == ERiderPhase::Alighting || (Rider.Phase == ERiderPhase::Boarding && CabinStop == Rider.FromStop);
	}

	/**
	 * Where the Slot-th place in the cabin is, from the cabin's centre: x towards the door (negative: the back), y to the left of it (cm).
	 * Capacity places spread over the floor (a margin from the walls), the back row first, so a cabin fills from the back as people do. A Slot
	 * past Capacity wraps
	 */
	CROWDSIM_API FVector2D SlotOffset(int32 Slot, int32 Capacity, const FVector2D& CabinSizeCm, float MarginCm);

	/**
	 * Advances Rider (its phase) by DeltaSeconds from Location. Boarding: walks to its place; the cabin leaving first puts it back at its lobby and
	 * releases it. Riding: stays in its place, at the cabin's height, until the doors open at its stop. Alighting: walks out to the lobby and is
	 * released within ReachCm of it
	 */
	CROWDSIM_API FRiderStep StepRider(FRider& Rider, const FVector& Location, const FRiderContext& Context, float DeltaSeconds, float ReachCm);
}
