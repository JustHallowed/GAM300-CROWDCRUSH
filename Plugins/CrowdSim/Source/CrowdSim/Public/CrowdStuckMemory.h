#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "CrowdLaneClaims.h"

/**
 * Where agents got stuck in a lane zone (hybrid navigation, UCrowdZoneSubsystem::ReportStuck, from Walk To Destination's
 * stuck check): for a while, an agent's routes go round those zones where the way round isn't much longer, and take other
 * lanes than the ones it was on, so its retry doesn't plan it straight back into the same jam. How long it remembers is
 * passed in (FCrowdStuckTuning, from UCrowdLaneSettings' Stuck section). Needs no world: the time is passed in. Game
 * thread only (routes are planned there).
 */
class CROWDSIM_API FCrowdStuckMemory {
public:
	// What an agent remembers: the zones it got stuck in, the lanes it was on there, until when
	struct FEntry {
		TArray<int32> Zones;
		TArray<FCrowdLaneKey> Lanes;
		double Until{};
	};

	// Agent got stuck in these zones, on these lanes (replacing what it remembered), and remembers it until Until (world
	// seconds); nothing if Zones is empty. Entries ended by Now are dropped
	void Remember(FMassEntityHandle Agent, TArray<int32> Zones, TArray<FCrowdLaneKey> Lanes, double Now, double Until);

	// What Agent remembers, null if nothing or it has ended by Now
	const FEntry* Find(FMassEntityHandle Agent, double Now) const;

	// A zone was rebuilt (its lane indices may now be other lanes: those are forgotten) or removed (forgotten altogether)
	void DropZone(int32 ZoneId, bool bRemoved);

	// Forgets everything (the world is ending)
	void Reset() { Entries.Reset(); }

private:
	TMap<FMassEntityHandle, FEntry> Entries;
};
