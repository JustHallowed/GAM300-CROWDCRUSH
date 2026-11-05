#include "CrowdZoneFlow.h"

namespace CrowdZoneFlow {
	ECrowdZoneAccess DecideAccess(const FCrowdZoneSettings& Settings, int32 LanesDirection, FCrowdAlternatingState& State,
		int32 Direction, bool bInIt, int32 OthersInIt, double Now) {
		// Already in it (or through it on its last route): let out whichever way, or it would be stuck there
		if (bInIt || Settings.Flow == ECrowdLaneFlow::TwoWay) return ECrowdZoneAccess::Allowed;
		if (Settings.Flow == ECrowdLaneFlow::OneWay) return Direction == LanesDirection ? ECrowdZoneAccess::Allowed : ECrowdZoneAccess::WrongWay;

		// Waiters who stopped asking went another way: they hold nothing up
		if (State.OppositeLastWaited < 0. || Now - State.OppositeLastWaited > WaitingLapseSeconds) State.OppositeWaitingSince = -1.;

		// Its way now: new ones only until others have waited MaxHoldSeconds (those in it are let through above)
		if (Direction == State.Direction) {
			const bool bHoldOver{ State.OppositeWaitingSince >= 0. && Now - State.OppositeWaitingSince >= Settings.MaxHoldSeconds };
			return State.bSwitchRequested || bHoldOver ? ECrowdZoneAccess::Wait : ECrowdZoneAccess::Allowed;
		}
		// The other way: wait (the hold starts), and switch once it's empty, unless it has only just turned this way
		if (State.OppositeWaitingSince < 0.) State.OppositeWaitingSince = Now;
		State.OppositeLastWaited = Now;
		const bool bJustTurned{ Now - State.TurnedAt < FMath::Min(MinOpenSeconds, double(Settings.MaxHoldSeconds)) };
		if (OthersInIt == 0 && !bJustTurned) State.bSwitchRequested = true;
		return ECrowdZoneAccess::Wait;
	}

	void OnBuilt(FCrowdAlternatingState& State, int32 Direction, int32 PreviousDirection, double Now) {
		State.Direction = Direction;
		State.bSwitchRequested = false;
		// Those waiting for this way are let in now; the others start waiting when they ask again
		State.OppositeWaitingSince = State.OppositeLastWaited = -1.;
		if (Direction != PreviousDirection) State.TurnedAt = Now;
	}
}
