#include "CrowdZoneFlow.h"

namespace CrowdZoneFlow {
	ECrowdZoneAccess DecideAccess(const FCrowdZoneSettings& Settings, int32 LanesDirection, FCrowdAlternatingState& State,
		int32 Direction, bool bInIt, int32 OthersInIt, double Now, const FCrowdFlowTuning& Tuning) {
		// Already in it (or through it on its last route): let out whichever way, or it would be stuck there
		if (bInIt || Settings.Flow == ECrowdLaneFlow::TwoWay) return ECrowdZoneAccess::Allowed;
		if (Settings.Flow == ECrowdLaneFlow::OneWay) return Direction == LanesDirection ? ECrowdZoneAccess::Allowed : ECrowdZoneAccess::WrongWay;

		// Waiters who stopped asking went another way: they hold nothing up
		if (State.OppositeLastWaited < 0. || Now - State.OppositeLastWaited > Tuning.OppositeRequestLapseSeconds) State.OppositeWaitingSince = -1.;

		// Its way now: new ones only until others have waited MaxHoldSeconds (those in it are let through above)
		if (Direction == State.Direction) {
			const bool bHoldOver{ State.OppositeWaitingSince >= 0. && Now - State.OppositeWaitingSince >= Settings.MaxHoldSeconds };
			return State.bSwitchRequested || bHoldOver ? ECrowdZoneAccess::Wait : ECrowdZoneAccess::Allowed;
		}
		// The other way: wait (the hold starts), and switch once it's empty, unless it has only just turned this way
		if (State.OppositeWaitingSince < 0.) State.OppositeWaitingSince = Now;
		State.OppositeLastWaited = Now;
		const bool bJustTurned{ Now - State.TurnedAt < FMath::Min(double(Tuning.MinOpenSeconds), double(Settings.MaxHoldSeconds)) };
		if (OthersInIt == 0 && !bJustTurned) State.bSwitchRequested = true;
		return ECrowdZoneAccess::Wait;
	}

	bool ShouldGoAgainstFlow(const FCrowdZoneSettings& Settings, const FCrowdLanePreference& Preference, float Speed, double Stretch,
		bool bWayRound, double ExtraRound, const FCrowdFlowTuning& Tuning) {
		if (Settings.bFlowMandatory || !Preference.MayGoAgainstFlow() || Speed <= 0.f) return false;
		double BeltDelay{};
		if (Settings.BeltCmPerSecond > 0.f) {
			if (Settings.BeltCmPerSecond >= Speed * Tuning.MaxBeltShareAgainst) return false;
			// Walking the stretch at Speed - Belt instead of Speed: the time lost, as distance walked at Speed
			BeltDelay = Stretch * (Speed / (Speed - Settings.BeltCmPerSecond) - 1.);
		}
		if (!bWayRound) return true;
		return ExtraRound - BeltDelay > Preference.AgainstFlowDetour;
	}

	void OnBuilt(FCrowdAlternatingState& State, int32 Direction, int32 PreviousDirection, double Now) {
		State.Direction = Direction;
		State.bSwitchRequested = false;
		// Those waiting for this way are let in now; the others start waiting when they ask again
		State.OppositeWaitingSince = State.OppositeLastWaited = -1.;
		if (Direction != PreviousDirection) State.TurnedAt = Now;
	}
}
