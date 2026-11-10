#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "ZoneGraphTypes.h"
#include "AI/Navigation/NavigationTypes.h"
#include "Mass/EntityHandle.h"
#include "CrowdLaneClaims.h"
#include "CrowdStuckMemory.h"
#include "CrowdZoneWaiters.h"
#include "CrowdLaneRouting.h"
#include "CrowdZoneFlow.h"
#include "CrowdZoneSubsystem.generated.h"

class AZoneGraphData;
class ANavigationData;
class UZoneShapeComponent;
struct FNavCorridor;
struct FNavCorridorParams;
struct FNavigationPath;

// A corridor zone made at runtime: the line and width it was made from, its lane shape, the data its lanes are built into
USTRUCT()
struct FCrowdZone {
	GENERATED_BODY()

	// Centre line (cm, world), width (cm, wall to wall) and settings for the next build
	TArray<FVector> CentreLine;
	float Width{};
	FCrowdZoneSettings Settings;

	// What its lanes were last built from, which routes and belts read: they change together with the lanes
	TArray<FVector> BuiltCentreLine;
	float BuiltWidth{};
	FCrowdZoneSettings BuiltSettings;
	// The way a one-way or alternating zone's lanes go: +1 along its line, -1 against
	int32 BuiltDirection{ 1 };

	// An alternating zone's way now and its switching, and how many agents are going through it (moving, past its
	// entrances; CountAgents). Under UCrowdZoneSubsystem::FlowLock
	FCrowdAlternatingState Alternating;
	int32 AgentsInside{};
	// Every agent past its entrances last frame, moving or not: one that has gone from there went through, and its claims
	// here end
	TSet<FMassEntityHandle> SeenInside;

	// Removed: its actors go at the next build, with its lanes
	bool bRemoved{ false };

	UPROPERTY()
	TObjectPtr<AActor> ShapeActor;

	UPROPERTY()
	TObjectPtr<UZoneShapeComponent> Shape;

	UPROPERTY()
	TObjectPtr<AZoneGraphData> Data;
};

// Who a route is for: what its navmesh queries need, how fast it walks, how it picks lanes. Phase 4 (personality-driven
// queueing) adds to it, not to the route functions
struct FCrowdRouteAgent {
	FNavAgentProperties Properties;
	// cm/s: how long its lane claims last (not an alternating zone's: CrowdZones::ClaimSpeed)
	float Speed{};
	FCrowdLanePreference LanePreference;
	// Its lane claims are kept under this, replaced by its next route, released when its walk ends. Invalid: claims nobody
	// can replace, which only end by time
	FMassEntityHandle Entity;
};

// An agent as UCrowdZoneAgentProcessor sees it each frame (UCrowdZoneSubsystem::CountAgents)
struct FCrowdZoneAgentSample {
	FMassEntityHandle Entity;
	FVector Location{ FVector::ZeroVector };
	// Walking, not standing (or nudged about where it waits)
	bool bMoving{ false };
};

// What UCrowdZoneSubsystem::BuildRoute made of a navmesh path
enum class ECrowdRouteResult : uint8 {
	// A route (along lanes where it runs along zones)
	Planned,
	// No corridor came of the path: use the plain navmesh path
	NoRoute,
	// Its way goes through a zone closed to it (one-way the other way, or an alternating zone going the other way) with no
	// way round: no route for now (the agent waits and tries again)
	Blocked,
	// The same, but it walks to a waiting spot beside the zone's mouth first (its route: the navmesh path there), and tries
	// again from there
	ToWaitingSpot,
};

// Where a path first runs along a zone: the zone, the run, and its lanes going the run's way (none in a one-way zone the
// other way)
struct FCrowdZoneHit {
	int32 ZoneId{ INDEX_NONE };
	FCrowdZoneRun Run;
	TArray<FCrowdLaneCrossing> Lanes;
};

/**
 * Hybrid navigation: ZoneGraph lanes in corridors, gantries and escalators, made and rebuilt while the game runs, and routes
 * that walk the navmesh in open areas and the lanes through zones (Docs/MassCrowd.md, "Hybrid navigation").
 *
 * Lanes at runtime: the engine only builds ZoneGraph data in the editor (UZoneGraphSubsystem::RebuildGraph and the
 * builder's shape registration are WITH_EDITOR). FZoneGraphBuilder::Build itself isn't: a small builder of our own hands it
 * one zone's shape and builds it into that zone's own AZoneGraphData, so a change rebuilds only that zone's lanes. The data
 * leaves UZoneGraphSubsystem while its lanes change and is registered again after, so queries and Mass see the new lanes.
 *
 * Changes wait: AddCorridor, UpdateCorridor and RemoveZone take effect in this subsystem's tick (also while paused, when
 * the layout is edited), outside Mass's processing, which reads lanes on worker threads, or at once with ApplyChanges where
 * nothing is processing (tests). Applied changes re-route walking agents (as a navmesh rebuild does), except an alternating
 * zone turning (it's empty then). Game thread only.
 *
 * A corridor is a centre line and a width (wall to wall): lanes the settings' LaneWidth apart along it, kept their
 * WallClearance off each side (UCrowdLaneSettings, Project Settings -> Game -> Crowd Lanes, holds every tuning value; this
 * subsystem reads it and hands each part of the logic its section, FCrowdFlowTuning and the rest in CrowdLaneTuning.h),
 * half each way (at least one each way) in a two-way zone, all one way in a one-way or alternating one (FCrowdZoneSettings).
 * The line can slope (an escalator). Lane profiles are made to measure at runtime and put in the ZoneGraph settings, where
 * lanes look them up by ID; they're taken out again when the world ends.
 *
 * Flow (CrowdZoneFlow): an agent whose way through a zone is closed (a one-way zone the other way; an alternating zone
 * going the other way, emptying or switching) gets a route round that zone if there is one, or none for now (Blocked: it
 * waits and tries again). An agent already in a zone is always let out. An alternating zone switches way once empty (no
 * claims on it and nobody standing in it): its lanes are rebuilt the other way. A zone with a belt speed carries the agents
 * in it along (GetBeltVelocity); both through UCrowdZoneAgentProcessor.
 *
 * Routes: BuildRoute takes a navmesh path and, where it runs along a zone, joins the navmesh up to a lane going its way,
 * the lane, and the navmesh on from where it leaves the lane: one FNavCorridor, which the navmesh path follower follows
 * as it follows a plain navmesh path (same steering, avoidance, collision). Agents spread over the lanes going their way
 * by how many others are heading into each (FCrowdLaneClaims), weighed by their FCrowdLanePreference. The geometry is in
 * CrowdLaneRouting.
 */
UCLASS()
class CROWDSIM_API UCrowdZoneSubsystem : public UTickableWorldSubsystem {
	GENERATED_BODY()

public:
	// Registers this subsystem's type with Mass (StateTree tasks declare it as a dependency)
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	// Forgets everything and takes this world's lane profiles out of the ZoneGraph settings again
	virtual void Deinitialize() override;
	// Re-asks closed zones for the agents waiting for them, turns alternating zones that were asked to, and builds the zones
	// changed since the last tick (when Mass isn't processing)
	virtual void Tick(float DeltaTime) override;
	// The layout is edited while paused: zones changed then are built at once
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual TStatId GetStatId() const override;

	// Builds every zone changed since the last build now. Not while Mass is processing
	void ApplyChanges();

	// Makes a corridor zone (its lanes are built at the next tick or ApplyChanges). Returns its ID, INDEX_NONE if the centre
	// line has fewer than 2 distinct points. A one-way zone's lanes go from the line's first point to its last
	int32 AddCorridor(TConstArrayView<FVector> CentreLine, float Width, const FCrowdZoneSettings& Settings = FCrowdZoneSettings());

	// Moves, reshapes or reconfigures a corridor; only its lanes are rebuilt. False if there's no such zone or the line is
	// too short
	bool UpdateCorridor(int32 ZoneId, TConstArrayView<FVector> CentreLine, float Width, const FCrowdZoneSettings& Settings = FCrowdZoneSettings());

	// Removes a zone and its lanes (nothing if there's no such zone)
	void RemoveZone(int32 ZoneId);

	// The zone's built lanes, null if there's no such zone
	const FZoneGraphStorage* GetStorage(int32 ZoneId) const;

	// How many zones there are, built or being built (routes only look for lanes when there are some)
	int32 GetNumZones() const { return Zones.Num() + NewZones.Num(); }

	// Lanes each way for a corridor of Width (cm, wall to wall): as many as fit the settings' LaneWidth apart inside their
	// WallClearance. Two-way: half each way, at least one each way (a corridor too narrow for two then has lanes off the
	// navmesh, so it's walked on the navmesh). One-way or alternating: all forward, at least one.
	// LaneCount (FCrowdZoneSettings) above 0: that many instead, up to as many as fit MinLaneWidth apart (two-way: at least
	// one each way)
	static void LaneCounts(float Width, int32& OutForward, int32& OutBackward, ECrowdLaneFlow Flow = ECrowdLaneFlow::TwoWay, int32 LaneCount = 0);

	// How wide (cm) each of Lanes lanes is in a corridor of Width: the settings' LaneWidth, or with LaneCount set, the width
	// between the wall clearances shared out between them (at least MinLaneWidth)
	static float LaneWidthFor(float Width, int32 Lanes, int32 LaneCount);

	// Where Path (points, cm) first runs along a zone (skipping SkipZones) and its lanes going that way there, best first
	// (the ZoneId is set on them). False if it runs along none
	bool FindZoneHit(TConstArrayView<FVector> Path, TConstArrayView<int32> SkipZones, FCrowdZoneHit& OutHit) const;


	// Whether Agent may go through a built zone going Direction (+1 along its line, -1 against) now: CrowdZoneFlow's
	// DecideAccess with who's in it (claims, and agents standing in it). bRouteEndsInZone: its route starts or ends in the
	// zone (it counts as in it, as it does if its last route goes through it). May ask an alternating zone to switch and
	// start its hold, unless bRecord is off (only asking: an agent that may go through against the flow instead would
	// otherwise hold the zone up for nobody). Allowed if there's no such zone
	ECrowdZoneAccess CheckAccess(int32 ZoneId, int32 Direction, FMassEntityHandle Agent, bool bRouteEndsInZone, double Now, bool bRecord = true);

	// Whether UCrowdZoneAgentProcessor should hand CountAgents the agents' locations (there are alternating zones)
	bool WantsAgentLocations() const { return NumCountedZones > 0; }

	// Looks at this frame's agents in each alternating zone: counts those going through it (AgentsInside), and ends the
	// claims there of those that have come out of it
	void CountAgents(TConstArrayView<FCrowdZoneAgentSample> Agents);

	// Whether Agent's route has to be planned again because a zone it goes through changed (an alternating zone turned),
	// and forgets it (FWalkToDestinationTask asks while walking)
	bool TakeReplan(FMassEntityHandle Agent) { return ReplanAgents.Remove(Agent) > 0; }

	/**
	 * Plans Agent's route and claims its lanes: the route along NavPath (a navmesh path to End) with the stretches through
	 * zones on their lanes, as a path corridor, and the lanes it takes claimed for Agent (replacing its earlier claims)
	 * until it should be through them at its speed. Of the lanes going its way, the cheapest for its preference
	 * (CrowdLaneRouting::LaneCost: its detour and how many other agents are heading into it). A lane is only taken if its
	 * stretch is walkable on the navmesh (an obstacle placed in a zone blocks the lanes it crosses), and joined and left by
	 * navmesh paths; otherwise the next one, or the navmesh there.
	 * A zone closed to its way (CheckAccess) is gone round: the path is found again without it (and any others closed to
	 * it), OutNavPath then being the new navmesh path. Where the zone's flow isn't mandatory and the agent goes against
	 * flows (FCrowdLanePreference::AgainstFlowDetour), it goes through the zone against its flow instead if there's no way
	 * round or the way round is longer than it would walk. Blocked if there's no way round, or the way found still runs along a
	 * closed zone (the navmesh is left out by polygon centres, which a large polygon can get past). Nothing is claimed
	 * unless Planned
	 */
	ECrowdRouteResult BuildRoute(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FNavigationPath& NavPath, const FVector& End,
		const FNavCorridorParams& Params, FNavCorridor& OutCorridor, FNavPathSharedPtr& OutNavPath);

	// The way a zone's lanes go now: -1 for an alternating zone built going against its line, otherwise +1 (also for no
	// such zone)
	int32 GetFlowDirection(int32 ZoneId) const {
		const FCrowdZone* Zone{ Zones.Find(ZoneId) };
		return Zone && !Zone->bRemoved && CrowdZoneFlow::CanTurn(Zone->BuiltSettings.Flow) ? Zone->BuiltDirection : 1;
	}

	// Whether any built zone has a belt (escalator, travelator)
	bool HasBelts() const { return NumBeltZones > 0; }

	// The belt carrying an agent at Location (cm/s velocity). An agent whose route takes a lane of that zone is carried the way
	// that lane goes, wherever it is across the zone: one coming in at the top of a two-way escalator, or pushed across by the
	// crowd, isn't carried back out by the other way's lanes (faster than it walks, it would never get on). Any other agent
	// (none given, no route through it) the way the lane it's nearest goes (in a two-way zone, the side it's on), whichever way
	// it walks, so one walking against it is slowed. False if it's on no belt
	bool GetBeltVelocity(const FVector& Location, FVector& OutVelocity, FMassEntityHandle Agent = FMassEntityHandle()) const;

	// How many agents other than Except are heading into or along a lane (planning load: their routes claimed it)
	int32 GetLaneLoad(int32 ZoneId, int32 LaneIndex, FMassEntityHandle Except = FMassEntityHandle()) const;

	// Agent stopped making progress at Location (Walk To Destination's stuck check): in a zone, or in front of one its route
	// goes through, it avoids those for a while (FCrowdStuckMemory: round them where that isn't much further, other lanes)
	void ReportStuck(FMassEntityHandle Agent, const FVector& Location);

	// The zones Agent avoids for now (ReportStuck), empty if none (tests, debugging)
	TArray<int32> GetAvoidedZones(FMassEntityHandle Agent) const;

	// Agent's route takes these lanes, in place of its earlier claims (BuildRoute does this for the routes it plans)
	void ClaimLanes(FMassEntityHandle Agent, TConstArrayView<FCrowdLaneClaim> Claims);

	// Which agents' routes take which lanes (planning load)
	const FCrowdLaneClaims& GetLaneClaims() const { return LaneClaims; }

	// Agent arrived: it no longer waits for any zone (FCrowdZoneWaiters)
	void StopWaiting(FMassEntityHandle Agent) { Waiters.Remove(Agent); }


	// Drops Agent's lane claims (its walk ended; its next walk plans a new route anyway)
	void ReleaseLanes(FMassEntityHandle Agent) {
		LaneClaims.Release(Agent);
		ReplanAgents.Remove(Agent);
	}

private:
	// A lane profile with these lanes, made once and added to the ZoneGraph settings. Invalid if the settings can't take it
	FZoneLaneProfileRef GetLaneProfile(int32 Forward, int32 Backward, float Width);

	// Puts the corridor's line and lanes on its shape, and builds its lanes into its data
	void Build(FCrowdZone& Zone);

	// The centre line without points too close to the one before (a zero-length leg has no direction)
	static TArray<FVector> CleanLine(TConstArrayView<FVector> CentreLine);

	// The zone, made already or since the last ApplyChanges; null if there's none
	FCrowdZone* FindZone(int32 ZoneId);

	// What a route along one navmesh path makes: the corridor and the lanes to claim, or the first zone closed to it and
	// where the path runs along it
	struct FRouteAttempt {
		bool bPlanned{ false };
		int32 ClosedZone{ INDEX_NONE };
		FCrowdZoneRun ClosedRun;
		// Its wait at the closed zone wasn't recorded (CheckAccess bRecord off): BuildRoute does if it does wait
		bool bOnlyAsked{ false };
		TArray<FCrowdLaneClaim> Taken;
	};

	// The navmesh path to Agent's waiting spot beside the mouth of the zone that closed Route (CrowdLaneRouting::WaitingSpot:
	// on the side it comes from, its own distance back and out, the same each time), keeping out of that zone and the
	// Closed ones; null if it's there already, or there's no such spot, or no path to it, or one too long (it then waits
	// where it is)
	FNavPathSharedPtr PathToWaitingSpot(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FVector& Start,
		const FRouteAttempt& Route, TConstArrayView<int32> Closed) const;

	// A waiting spot beside a zone's mouth on the navmesh, on Side (CrowdLaneRouting::WaitingSpot), brought in short of a
	// wall that's closer (and none on that side if the wall leaves no room beside the mouth)
	TOptional<FVector> ClampSpotToNavmesh(const ANavigationData& NavData, const FCrowdZone& Zone, int32 Direction, double Setback, double Aside,
		int32 Side) const;

	// The way from Start to End without the LeftOut zones, and the filter it was found with: null if there's none, it stops
	// short (unless partial paths are fine), or it still runs along a left-out zone (they're left out by polygon centres,
	// and a large polygon reaching into one can take the path along it)
	FNavPathSharedPtr FindWayRound(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FVector& Start, const FVector& End,
		bool bPartialAllowed, TConstArrayView<int32> LeftOut, FSharedConstNavQueryFilter& OutFilter) const;
	FRouteAttempt PlanAlong(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FNavigationPath& NavPath, const FVector& End,
		const FNavCorridorParams& Params, const FSharedConstNavQueryFilter& Filter, TConstArrayView<int32> Closed, TConstArrayView<int32> AgainstFlow,
		double Now, FNavCorridor& OutCorridor);

	// Alternating zones that asked to switch way are turned round (their lanes rebuilt at the next ApplyChanges)
	void SwitchAlternatingZones();

	// Guards the alternating zones' state, which routes change. Routes are planned during Mass's processing, by StateTree
	// tasks that their declared dependencies keep on the game thread today; the lock keeps that from mattering
	mutable FCriticalSection FlowLock;

	// How many built zones have a belt, how many need the agents in them counted (CrowdZoneFlow::CountsAgentsInside)
	int32 NumBeltZones{};
	int32 NumCountedZones{};

#if WITH_EDITOR
	// Crowd Lanes settings edited while playing (editor only: the .exe has no settings page): every zone is rebuilt with
	// them, and walking agents plan again
	void OnLaneSettingsChanged(UObject* Settings, struct FPropertyChangedEvent& Event);
	FDelegateHandle LaneSettingsChangedHandle;
#endif

	// A change every walking agent's route has to be planned again for (a zone made, moved, changed or removed). An
	// alternating zone turning only re-plans the agents whose routes go through it (ReplanAgents)
	bool bRoutesChanged{ false };

	// Where agents got stuck (ReportStuck). A zone's lanes go when it's rebuilt or removed, as its claims do
	FCrowdStuckMemory StuckMemory;

	// The agents waiting for zones closed to them: asked again for them every WaiterAskInterval (Tick), planned
	// again when their zone is rebuilt (ApplyChanges)
	FCrowdZoneWaiters Waiters;
	double NextWaiterAsk{};

	// How Agent walks into and out of a crossing's lane stretch (Run: where its path comes into and goes out of the zone):
	// across the zone's mouths on its own line, in the room the zone and the navmesh give there; a plain lane at an end
	// that's further into the zone than the settings' MergeLength (a side door)
	FCrowdLaneFunnel FunnelFor(const ANavigationData& NavData, const FCrowdZone& Zone, const FZoneGraphStorage& Storage,
		const FCrowdLaneCrossing& Crossing, const FCrowdZoneRun& Run) const;

	// Agents whose routes go through a zone that was rebuilt (turned): they plan again (TakeReplan), so none walks in
	// against its new way. Their StateTrees are woken when they're added
	TSet<FMassEntityHandle> ReplanAgents;

	// The zones routes see. Changed only in ApplyChanges, outside Mass's processing (when routes are planned)
	UPROPERTY()
	TMap<int32, FCrowdZone> Zones;

	// Zones made since the last ApplyChanges, moved into Zones there (adding to Zones could reallocate it under a route)
	UPROPERTY()
	TMap<int32, FCrowdZone> NewZones;

	// The lane profiles this world added to the ZoneGraph settings, taken out again in Deinitialize
	TArray<FGuid> AddedProfiles;

	int32 NextZoneId{};

	// Zones whose lanes need building (made or changed since the last build)
	TSet<int32> ChangedZones;

	// Which agents' routes take which lanes. A zone's go when its lanes are rebuilt (lane indices may then be other lanes)
	// or removed
	FCrowdLaneClaims LaneClaims;
};
