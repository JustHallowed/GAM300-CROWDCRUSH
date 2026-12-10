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
		// Boarding: it has got to the door (the lobby), or nearer its place than the lobby is, and goes on to its place: those let in from beside or
		// far off come in through the doorway, not across the cabin's wall
		bool bAtDoor{ false };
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
		// Its turn to leave has come (those nearer the door aboard go first, one at a time): it starts walking out once the doors are open at its stop and
		// this is so
		bool bMayLeave{ true };
	};

	struct FRiderStep {
		// Where the agent is this frame
		FVector Location{ FVector::ZeroVector };
		// It is out of the lift's hands now (walked out, or the cabin left without it): the agent is its own again
		bool bRelease{ false };
	};

	// What an agent whose route goes by a lift knows of its lift (UCrowdLiftSubsystem)
	struct FLegFacts {
		// It asked the lift (it walked to the lobby and is queued, was let in, or is aboard)
		bool bHasRide{ false };
		bool bIsRider{ false };
		// It was let in and hasn't boarded yet
		bool bAdmitted{ false };
		// It is queued at the stop
		bool bQueued{ false };
	};

	// What the walk task does next on a route's lift leg
	enum class ELegStep : uint8 {
		// It has no ride: it walks its route as ever
		NotOnALift,
		// Aboard: nothing to do but wait to be let go
		Riding,
		// Let in: it boards
		Board,
		// Queued: the Queue state has it
		Queued,
		// At the lobby with a leg and not yet asked: it asks to board
		Ask
	};

	CROWDSIM_API ELegStep DecideLegStep(const FLegFacts& Facts);

	// A leg step's snake_case name ("not_on_a_lift", "riding", "boarding", "queued", "asking"), for debugging tools
	CROWDSIM_API const TCHAR* GetLegStepName(ELegStep Step);

	/**
	 * The places those waiting for a lift stand, nearest the door first (the n-th in the queue takes the n-th): the points of a grid (Spacing cm apart, out to
	 * Reach from the lobby) that have floor under them (IsFloor), outside the lane people get out by (the doorway's width, HalfDoor either side, and a margin,
	 * out to LaneLength from the lobby), at most MaxSpots. Whatever floor there is around the door is used, in whatever shape: wide, a strip, round a corner. Ties
	 * go to alternate sides, so a pair stands side by side. Inward: the way from the lobby into the cabin
	 */
	CROWDSIM_API void MakeWaitingSpots(const FVector& Lobby, const FVector& Inward, double HalfDoorCm, double LaneLengthCm, double LaneMarginCm, double SpacingCm,
		double ReachCm, int32 MaxSpots, TFunctionRef<bool(const FVector&)> IsFloor, TArray<FVector>& OutSpots);

	// A time long enough ago (s into the open doors' phase) that a gap after it is always over: no rider has started walking out yet
	constexpr float NeverDeparted{ -1000.f };

	/**
	 * The gap (s) between one rider starting to walk out and the next: Stagger, shortened so that Riders leaving one after another finish within BudgetSeconds
	 * (the doors can only be held so long: a big cabin with a long gap would shut on those still aboard)
	 */
	inline float LeaveGapSeconds(float Stagger, int32 Riders, float BudgetSeconds) { return FMath::Min(Stagger, BudgetSeconds / float(FMath::Max(Riders, 1))); }

	// Whether a rider may start walking out: no rider nearer the exit is still in its place (RidersAhead), and Gap has passed since the last one started
	inline bool CanLeaveNow(int32 RidersAhead, float PhaseSeconds, float LastDepartureAt, float Gap) { return RidersAhead == 0 && PhaseSeconds - LastDepartureAt >= Gap; }

	/**
	 * Whether agents waiting at the open stop are let in now: within WindowSeconds of the last rider getting out (LastLeavingAt, seconds into the open doors'
	 * phase; a slow exit doesn't use the window up), and before HardStopSeconds (the doors' longest hold, less the time to walk in)
	 */
	inline bool IsAdmitting(float PhaseSeconds, float LastLeavingAt, float WindowSeconds, float HardStopSeconds) { return PhaseSeconds - LastLeavingAt < WindowSeconds && PhaseSeconds < HardStopSeconds; }

	// Whether Rider takes room in the cabin: aboard or walking in (one walking out is leaving)
	inline bool TakesRoom(const FRider& Rider) { return Rider.Phase != ERiderPhase::Alighting; }

	// Whether Rider keeps the doors open: walking out, aboard and waiting its turn to at its stop, or walking in while the cabin stands open at its first stop (CabinStop)
	inline bool HoldsDoors(const FRider& Rider, int32 CabinStop) {
		return Rider.Phase == ERiderPhase::Alighting || (Rider.Phase == ERiderPhase::Riding && CabinStop == Rider.ToStop) || (Rider.Phase == ERiderPhase::Boarding && CabinStop == Rider.FromStop);
	}

	/**
	 * Where the Slot-th place in the cabin is, from the cabin's centre: x towards the door (negative: the back), y to the left of it (cm).
	 * Capacity places spread over the floor (a margin from the walls), the back row first, so a cabin fills from the back as people do. A Slot
	 * past Capacity wraps
	 */
	CROWDSIM_API FVector2D SlotOffset(int32 Slot, int32 Capacity, const FVector2D& CabinSizeCm, float MarginCm);

	/**
	 * The place a rider coming in takes: of those not in Taken, the one farthest from the door it comes in by (bFromRear: the back end's door, otherwise the
	 * front's), so the cabin fills from the far end whichever door is used; of equal ones, the lowest. INDEX_NONE when none is free
	 */
	CROWDSIM_API int32 ChooseSlot(const TSet<int32>& Taken, int32 Capacity, const FVector2D& CabinSizeCm, float MarginCm, bool bFromRear);

	/**
	 * Advances Rider (its phase) by DeltaSeconds from Location. Boarding: walks to its place; the cabin leaving first puts it back at its lobby and
	 * releases it. Riding: stays in its place, at the cabin's height, until the doors open at its stop. Alighting: walks out to the lobby and is
	 * released within ReachCm of it
	 */
	CROWDSIM_API FRiderStep StepRider(FRider& Rider, const FVector& Location, const FRiderContext& Context, float DeltaSeconds, float ReachCm);
}
