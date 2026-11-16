#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"
#include "CrowdLaneClaims.h"

/**
 * The lane zones each agent avoids for a while (hybrid navigation): where it got stuck (UCrowdZoneSubsystem::ReportStuck,
 * from Walk To Destination's stuck check), and the gantries it left a queue at for a quicker one (ChooseOtherGate). Its
 * routes go round those zones where the way round isn't much longer (FCrowdStuckTuning::MaxStuckDetour; further, through
 * them after all), and take other lanes than the ones it got stuck on, so it doesn't plan straight back into the same jam
 * or queue. How long it remembers is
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

	// Agent avoids these zones too, until Until at the least (what it remembered, lanes and all, is kept); nothing if Zones is
	// empty
	void Avoid(FMassEntityHandle Agent, TConstArrayView<int32> Zones, double Now, double Until);

	// What Agent remembers, null if nothing or it has ended by Now
	const FEntry* Find(FMassEntityHandle Agent, double Now) const;

	// A zone was rebuilt (its lane indices may now be other lanes: those are forgotten) or removed (forgotten altogether)
	void DropZone(int32 ZoneId, bool bRemoved);

	// Forgets everything (the world is ending)
	void Reset() { Entries.Reset(); }

private:
	TMap<FMassEntityHandle, FEntry> Entries;
};
