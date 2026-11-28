#pragma once

#include "CoreMinimal.h"
#include "Mass/EntityHandle.h"

// A lane of a corridor zone (UCrowdZoneSubsystem)
struct FCrowdLaneKey {
	int32 ZoneId{ INDEX_NONE };
	int32 LaneIndex{ INDEX_NONE };

	bool operator==(const FCrowdLaneKey&) const = default;
	friend uint32 GetTypeHash(const FCrowdLaneKey& Key) { return HashCombine(GetTypeHash(Key.ZoneId), GetTypeHash(Key.LaneIndex)); }
};

// An agent's route takes a lane until Ends (world seconds): when it should be through it
struct FCrowdLaneClaim {
	FCrowdLaneKey Lane;
	double Ends{};
};

/**
 * Which agents' routes are heading into or along each lane: the planning load lane choice spreads agents by (hybrid
 * navigation, UCrowdZoneSubsystem::BuildRoute). It's intent, not a measurement: phase 3's lane statistics (agents on a
 * lane, flow, queues) are measured from where agents are and are a separate thing.
 *
 * Each agent has one route's claims at a time: a new route's claims replace its old ones, and Release drops them when it
 * stops walking. Claims also end by time, so an agent that never released its claims (destroyed without leaving its walk)
 * stops counting. Needs no world: the time is passed in.
 *
 * Thread-safe: routes are planned by StateTree tasks, whose Mass processor may run off the game thread (its thread follows
 * the dependencies compiled into the StateTree asset), and more than one such processor could run at once. Each call is
 * atomic, not a route's read-then-claim: two agents planning at the same moment can both pick the same lane, which is fine
 * for a load estimate.
 */
class CROWDSIM_API FCrowdLaneClaims {
public:
	// Agent's route takes these lanes; its earlier claims go. An invalid agent's claims are kept until they end (nothing can
	// replace or release them)
	void Claim(FMassEntityHandle Agent, TConstArrayView<FCrowdLaneClaim> Claims, double Now);

	// Drops Agent's claims (its walk ended)
	void Release(FMassEntityHandle Agent);

	// How many agents other than Except have a claim on Lane that hasn't ended by Now
	int32 Load(const FCrowdLaneKey& Lane, double Now, FMassEntityHandle Except = FMassEntityHandle()) const;

	// How many claims by agents other than Except on any of a zone's lanes haven't ended by Now (an alternating zone is
	// empty at 0)
	int32 ZoneLoad(int32 ZoneId, double Now, FMassEntityHandle Except = FMassEntityHandle()) const;

	// Whether Agent's route goes through a lane of the zone (claimed and not ended by Now)
	bool IsInZone(FMassEntityHandle Agent, int32 ZoneId, double Now) const;

	// Drops Agent's claims on a zone's lanes (it has gone through the zone)
	void ReleaseZone(FMassEntityHandle Agent, int32 ZoneId);

	// The lanes Agent's current route takes, ended claims included
	TArray<FCrowdLaneKey> LanesOf(FMassEntityHandle Agent) const;

	// Whether Agent's route has any claim (no copy: a cheap look)
	bool HasClaims(FMassEntityHandle Agent) const;

	// The agents whose current route goes through a zone's lanes, ended claims included (an agent slower than planned is
	// still on its way): those to re-plan when the zone changes under them
	TArray<FMassEntityHandle> AgentsRoutedThrough(int32 ZoneId) const;

	// Drops every claim on a zone's lanes (rebuilt: its lane indices may now be other lanes; or removed)
	void DropZone(int32 ZoneId);

	// Drops every claim (the world is ending)
	void Reset();

private:
	struct FHolder {
		FMassEntityHandle Agent;
		double Ends{};
	};

	// Takes Agent's holds out of one lane's holders (callers hold the write lock)
	static void RemoveAgent(TArray<FHolder>& Holders, FMassEntityHandle Agent);

	// Who holds each lane, and until when
	TMap<FCrowdLaneKey, TArray<FHolder>> ByLane;

	// The lanes each (valid) agent holds, to replace or release them
	TMap<FMassEntityHandle, TArray<FCrowdLaneKey>> ByAgent;

	mutable FRWLock Lock;
};
