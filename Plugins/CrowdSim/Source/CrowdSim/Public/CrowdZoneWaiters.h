#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"

/**
 * The agents waiting for a lane zone closed to them (hybrid navigation): refused at an alternating zone going the other way
 * or a one-way zone with no way round, and waiting (in Retry, or walking to their waiting spot beside its mouth). While
 * they wait they keep asking the zone (UCrowdZoneSubsystem's Tick re-asks for them every WaiterAskInterval), so an
 * alternating zone's hold and its switch don't depend on when each one's Retry ends; when the zone is rebuilt (turned)
 * they plan again at once. An entry ends at the time it's given (UCrowdZoneSubsystem: FCrowdWaitTuning's
 * WaiterRegistrationSeconds after the agent last asked itself, plus its walk to its spot), so one that stopped trying
 * (its step changed, it despawned) drops out; or when its walk arrives. Needs no world: the time is passed in. Game
 * thread only.
 */
class CROWDSIM_API FCrowdZoneWaiters {
public:
	// One waiting agent: the zone it waits for, the way it wants through, until when it counts as waiting
	struct FWaiter {
		int32 ZoneId{ INDEX_NONE };
		// The way it wants through the zone (+1 along its line, -1 against)
		int32 Direction{ 1 };
		double Until{};
	};

	// Agent waits for a zone going Direction, replacing what it waited for before, and counts as waiting until Until (world
	// seconds)
	void Wait(FMassEntityHandle Agent, int32 ZoneId, int32 Direction, double Until);

	// Agent stopped waiting (it's planning again, or it arrived)
	void Remove(FMassEntityHandle Agent) { Waiters.Remove(Agent); }

	// The agents still waiting at Now (those that lapsed are forgotten)
	TArray<TPair<FMassEntityHandle, FWaiter>> Current(double Now);

	// The agents waiting for a zone, forgotten (it was rebuilt or removed: they plan again)
	TArray<FMassEntityHandle> TakeZone(int32 ZoneId);

	// Forgets everyone (the world is ending)
	void Reset() { Waiters.Reset(); }

private:
	TMap<FMassEntityHandle, FWaiter> Waiters;
};
