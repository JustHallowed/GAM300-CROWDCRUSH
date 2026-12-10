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
#include "CrowdZoneGate.h"
#include "CrowdQueueOwner.h"
#include "CrowdChoicePoint.h"


#include "CrowdZoneSubsystem.generated.h"

struct FCrowdRoutePreference;
struct FCrowdZoneCostSnapshot;
struct FCrowdPolygonZones;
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
	// Who's in it and who waits at its mouth, with a Max inside (BuiltSettings.MaxAgentsInside). Under FlowLock
	FCrowdZoneGate Gate;

	// With a belt: which of its built lanes are for standing (CrowdLaneRouting::StandingLanes); empty without one
	TArray<bool> StandingLanes;
	bool IsStandingLane(int32 LaneIndex) const { return StandingLanes.IsValidIndex(LaneIndex) && StandingLanes[LaneIndex]; }

	// Its built centre line's box, grown by half its width across (not in height; BoundsOf): the per-agent, per-frame lookups
	// (CountAgents, FindGateAhead, GetBeltVelocity) skip a zone an agent is nowhere near on it before measuring along its line
	FBox BuiltBounds{ ForceInit };

	// The box of a zone along CentreLine, Width wide (cm): its line's points grown by half its width across
	static FBox BoundsOf(TConstArrayView<FVector> CentreLine, float Width) {
		return FBox(CentreLine.GetData(), CentreLine.Num()).ExpandBy(FVector(Width * 0.5, Width * 0.5, 0.));
	}

	// Whether Point may be in it, or within Reach (cm) of its sides or ends: false only if it can't be (outside its box,
	// further up or down than FloorTolerance)
	bool MayContain(const FVector& Point, double Reach, double FloorTolerance) const {
		return BuiltBounds.IsValid && BuiltBounds.ExpandBy(FVector(Reach, Reach, FloorTolerance)).IsInsideOrOn(Point);
	}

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
	// Its path was found by its own costs (smart pathing: FCrowdAgentCostFilter): a way against a zone's flow that it takes was weighed
	// there (never where the flow is mandatory, by its Defiance where it isn't), so BuildRoute doesn't judge it again by distance
	bool bPathByCost{ false };
	// The filter of its costs (smart pathing: FCrowdAgentCostFilter) its path was searched with: the navmesh paths the route is made of,
	// between and after the zones it goes along, are searched with it too, not with the shortest path's (which went through a gantry
	// against its flow, or past its queue). Null: the shortest
	FSharedConstNavQueryFilter CostFilter;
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

// What a zone with a Max inside or an alternating flow is doing now (UCrowdZoneSubsystem::GetZoneStatus), for debugging tools (the layout
// agent's get_layout): how many are in it (moving, past its entrances), its gate's load (in it or let in) and how many queue, the way it lets
// agents go now (+1 along its line, -1 against; an alternating zone's turns) and whether it is waiting to turn
struct FCrowdZoneStatus {
	int32 AgentsInside{ 0 };
	int32 GateLoad{ 0 };
	int32 QueuedCount{ 0 };
	int32 FlowDirection{ 1 };
	bool bSwitchRequested{ false };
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
class CROWDSIM_API UCrowdZoneSubsystem : public UTickableWorldSubsystem, public ICrowdQueueOwner {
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

	// The narrowest corridor (cm) Lanes lanes fit in (LaneCounts' rule: each MinLaneWidth, WallClearance each side), with a
	// centimetre to spare so rounding never takes one off
	static float MinWidthFor(int32 Lanes);

	// Where Path (points, cm) first runs along a zone (skipping SkipZones) and its lanes going that way there, best first
	// (the ZoneId is set on them). False if it runs along none
	bool FindZoneHit(TConstArrayView<FVector> Path, TConstArrayView<int32> SkipZones, FCrowdZoneHit& OutHit) const;


	// Whether Agent may go through a built zone going Direction (+1 along its line, -1 against) now: CrowdZoneFlow's
	// DecideAccess with who's in it (claims, and agents standing in it). bRouteEndsInZone: its route starts or ends in the
	// zone (it counts as in it, as it does if its last route goes through it). May ask an alternating zone to switch and
	// start its hold, unless bRecord is off (only asking: an agent that may go through against the flow instead would
	// otherwise hold the zone up for nobody). Allowed if there's no such zone
	ECrowdZoneAccess CheckAccess(int32 ZoneId, int32 Direction, FMassEntityHandle Agent, bool bRouteEndsInZone, double Now, bool bRecord = true);

	// Whether UCrowdZoneAgentProcessor should hand CountAgents the agents' locations (there are alternating zones, or zones
	// with a Max inside)
	bool WantsAgentLocations() const { return NumCountedZones > 0; }

	// Looks at this frame's agents in each alternating zone: counts those going through it (AgentsInside), and ends the
	// claims there of those that have come out of it. In each zone with a Max inside: who's in it, so its gate lets the
	// agents waiting at its mouth in as it empties (FCrowdZoneGate::Update)
	void CountAgents(TConstArrayView<FCrowdZoneAgentSample> Agents);

	// Whether any built zone has a Max inside
	bool HasGates() const { return NumGatedZones > 0; }

	// Asks for Agent at Location to walk on (UCrowdZoneAgentProcessor, every frame): not a query, it joins a gate's queue or
	// is let in (FCrowdZoneGate::AskToEnter). False while it's near the mouth or the queue of a zone with a Max inside that
	// its route goes into (within FCrowdGateTuning::AskDistance), and the zone is full or others are waiting: OutPlace is
	// then its place in the queue, and OutInward the way into the zone there: it's never let nearer the mouth than its place
	// (its StateTree's Queue At Gate walks it there and up the queue). PersonalSpace, Speed, Patience and Pace: its own (its
	// spacing and gap, how long a place let in is kept, whether it cuts in). An agent let into a zone with a Max inside and
	// standing in it is never held (it takes a place there: held, two such zones could wait on each other). Only agents
	// routed along the zone's lanes queue; ones walking the navmesh through it (against its flow, or wandering) don't, but
	// count in its load while in it
	bool AskToWalkOn(FMassEntityHandle Agent, const FVector& Location, float PersonalSpace, float Speed, FVector& OutPlace, FVector& OutInward,
		float Patience = 0.5f, float Pace = 0.5f);

	// ICrowdQueueOwner: the queues of zones with a Max inside (a gantry taken). Looking at the queue: not worth the wait (stuck there: the zone is avoided for a
	// while) gives up, a quicker gantry of the bank sends it elsewhere (ChooseOtherGate); abandoning lets go of its lanes
	virtual bool IsAgentQueued(FMassEntityHandle Agent) const override { return IsQueued(Agent); }
	virtual bool GetAgentQueuePlace(FMassEntityHandle Agent, double Z, FVector& OutPlace, FVector& OutInward) const override { return GetQueuePlace(Agent, Z, OutPlace, OutInward); }
	virtual ECrowdQueueLook LookAtQueue(FMassEntityHandle Agent, const FCrowdQueueLook& Look) override;
	virtual void AbandonQueue(FMassEntityHandle Agent) override { ReleaseLanes(Agent); }
	// The strips of the lane-only zones (a gantry, an escalator, a one-way zone: nobody stops in them)
	virtual float GetKeepClearDistance(const FVector& Point) const override;

	// The nearest lane-only zone Agent's route heads into and has not reached (its lane claimed, its strip still ahead of it), and how far (cm) from its strip
	// Location is: Out is that zone as a choice point (where it picks a gantry or an escalator; an agent hesitating at one asks). For a zone with a direction the
	// strip is ahead only while the agent's nearest point on it is in its entry half (a stale claim on a zone it has passed does not count). False if its route
	// takes no such zone; the outputs are written only on success
	bool GetChoicePointAhead(FMassEntityHandle Agent, const FVector& Location, FCrowdChoicePoint& OutPoint, float& OutDistanceCm) const;

	// Whether Agent waits in the queue of a zone with a Max inside (Queued At Gate)
	bool IsQueued(FMassEntityHandle Agent) const;

	// Agent's place in the queue it waits in (at height Z) and the way into that zone there; false if it waits in none
	// (let in, left, never queued). Read by its StateTree's Queue At Gate
	bool GetQueuePlace(FMassEntityHandle Agent, double Z, FVector& OutPlace, FVector& OutInward) const;

	// The agents whose StateTrees should look at their queue now (they joined one, their place moved, or they were let in),
	// added to Out; UCrowdZoneAgentProcessor signals them
	void TakeAgentsToWake(TArray<FMassEntityHandle>& Out);

	// Whether Agent at Location is queuing for a zone with a Max inside: its route goes into it, it's within
	// FCrowdGateTuning::QueueReach of the back of its queue (or its mouth), the zone is full or Agent waits to be let in,
	// and the queue hasn't stood still for longer than Agent's Patience (0..1) lets it wait (FCrowdGateTuning::GiveUpAfter).
	// Walk To Destination doesn't count such an agent's lack of progress as stuck
	bool IsQueuedAtGate(FMassEntityHandle Agent, const FVector& Location, float Patience) const;

	// Whether Agent at Location is waiting to get on a belt (an escalator) its route takes: before the mouth its lane goes in
	// by (within FCrowdBeltTuning::BeltQueueReach before it, BeltQueueAside beyond its sides) or just inside it
	// (BeltQueueDepth). The belt keeps taking people, so Walk To Destination gives such an agent longer before it counts as
	// stuck (BeltQueueStuckChecks)
	bool IsWaitingForBelt(FMassEntityHandle Agent, const FVector& Location) const;

	// Whether Agent at Location, queuing for a full zone with a Max inside (a gantry taken), is better off at another one
	// nearby (the next gantry of the bank: its mouth within FCrowdGateTuning::SwitchReach, running within SwitchMaxAngle of
	// this one, open its way): one it gets through sooner (its walk there at Speed plus the wait there, against its wait
	// here; FCrowdZoneGate::EstimateWait; agents on their way to the other one count as queued there) by more than its
	// Patience (0..1) lets it ignore (SwitchSaving). If so it avoids this zone, and any others no quicker than that one, for
	// its next routes (FCrowdStuckMemory::Avoid; GetAvoidedZones), so planning again takes it through that one; it leaves
	// this queue once its new route doesn't come through here (ClaimLanes), and keeps its place if it does (the way round
	// too long). False straight away for a zone it already left. Walk To Destination asks at its progress checks (once a
	// second) while it queues: no path is searched unless it goes
	bool ChooseOtherGate(FMassEntityHandle Agent, const FVector& Location, float Patience, float Speed, ECrowdZoneKind BlockedZones = ECrowdZoneKind::None);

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
	 * closed zone (the navmesh is left out by polygon centres, which a large polygon can get past). A route planned that still
	 * goes against a mandatory flow (FindCorridorAgainstFlow) is planned again with that zone avoided like a closed one, Blocked
	 * (and its claims dropped) if there is no way round: never a plain path. Nothing is claimed unless Planned
	 */
	ECrowdRouteResult BuildRoute(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FNavigationPath& NavPath, const FVector& End,
		const FNavCorridorParams& Params, FNavCorridor& OutCorridor, FNavPathSharedPtr& OutNavPath);

	// The filter a route's corridor is widened and pulled taut with: it keeps out of every lane-only zone (a gantry, a one-way zone, an
	// escalator) that Path doesn't run along, and of AlwaysExclude. Without it the corridor round a path (600 cm wide, pulled taut)
	// cuts through a gantry or escalator beside the path, against its flow and ungated: the path was searched round it, the corridor the
	// agent steers along went through. The zone filter of a zone the path does run along is not applied: its lanes are planned instead.
	// The navmesh's default filter if there is nothing to keep out
	FSharedConstNavQueryFilter MakeCorridorFilter(const ANavigationData& NavData, const FNavigationPath& Path, TConstArrayView<int32> AlwaysExclude = {}) const;

	// Params with the corridor made tight (FCrowdRouteTuning::TightCorridorWidth)
	FNavCorridorParams TightCorridorParams(const FNavCorridorParams& Params) const;

	// Out is Path's corridor, made with Filter (MakeCorridorFilter's) and Params, and checked: one whose pulled-taut route goes through a
	// lane-only zone Path doesn't run along is made again tight round Path (TightCorridorParams), as the filter keeps out of polygons by
	// their centres and a gantry's polygons are not always inside it
	// RoutedZones: the zones the route goes along (lanes planned): a piece that ends at one's mouth is not cutting it
	void BuildCorridorKeepingOut(FNavCorridor& Out, const FNavigationPath& Path, const FSharedConstNavQueryFilter& Filter, const FNavCorridorParams& Params,
		TConstArrayView<int32> RoutedZones = {}) const;

	// BuildRoute's check after planning: the id of the first mandatory-flow one-way zone Corridor's pulled-taut route goes through against
	// its flow (further than FCrowdRouteChoiceTuning::ZoneBackOutCm, which an agent standing in a zone may back out), INDEX_NONE if none does
	int32 FindCorridorAgainstFlow(const FNavCorridor& Corridor) const;

	// Whether Corridor's route goes through a lane-only zone that Path doesn't run along
	bool CorridorCutsZone(const FNavCorridor& Corridor, const FNavigationPath& Path, TConstArrayView<int32> RoutedZones = {}) const;

	// For a plain navmesh walk that takes no lanes (wandering, FCrowdPathFollowTask): Path as it is if it runs along no
	// lane-only zone (CrowdZoneFlow::IsLaneOnly), otherwise the way round all of them, with OutFilter the filter it was found
	// with (its corridor must be built with it too, or its portals can spread over the zones); null if there's no way round
	FNavPathSharedPtr KeepOutOfZones(const ANavigationData& NavData, const FNavAgentProperties& Properties, const FNavPathSharedPtr& Path,
		FSharedConstNavQueryFilter& OutFilter) const;

	// The way a zone's lanes go now: -1 for an alternating zone built going against its line, otherwise +1 (also for no
	// such zone)
	int32 GetFlowDirection(int32 ZoneId) const {
		const FCrowdZone* Zone{ Zones.Find(ZoneId) };
		return Zone && !Zone->bRemoved && CrowdZoneFlow::CanTurn(Zone->BuiltSettings.Flow) ? Zone->BuiltDirection : 1;
	}

	// Whether going through a zone Direction (+1 along its line, -1 against) goes against the way its lanes go now (a one-way or
	// alternating zone); false for a two-way zone or no such zone
	bool IsAgainstFlow(int32 ZoneId, int32 Direction) const {
		const FCrowdZone* Zone{ Zones.Find(ZoneId) };
		return Zone && !Zone->bRemoved && CrowdZoneFlow::IsDirectional(Zone->BuiltSettings.Flow) && Direction != GetFlowDirection(ZoneId);
	}

	// The way from Start to End round the LeftOut zones, as a route goes round zones closed to it (FindWayRound: a whole path that runs along
	// none of them), for an agent of Properties; null if there is none. A zone Start or End stands in isn't left out (a route starting or
	// ending in it may use it). Changes nothing: for route checks (UBaseControllerProcessor::ExplainPath)
	FNavPathSharedPtr FindPathRoundZones(const ANavigationData& NavData, const FNavAgentProperties& Properties, const FVector& Start, const FVector& End,
		TConstArrayView<int32> LeftOut) const;

	// What a zone is doing now (FCrowdZoneStatus); false for no such zone
	bool GetZoneStatus(int32 ZoneId, FCrowdZoneStatus& OutStatus) const;

	// Whether a built zone's flow is mandatory (no agent goes against it); false for no such zone
	bool IsFlowMandatory(int32 ZoneId) const {
		const FCrowdZone* Zone{ Zones.Find(ZoneId) };
		return Zone && !Zone->bRemoved && Zone->BuiltSettings.bFlowMandatory;
	}

	// What kinds of zone a built zone is (KindsOf); None for no such zone
	ECrowdZoneKind GetZoneKinds(int32 ZoneId) const {
		const FCrowdZone* Zone{ Zones.Find(ZoneId) };
		return Zone && !Zone->bRemoved ? KindsOf(*Zone) : ECrowdZoneKind::None;
	}

	// Whether any built zone has a belt (escalator, travelator)
	bool HasBelts() const { return NumBeltZones > 0; }

	// Which lane of a belt an agent is carried along (GetBeltVelocity's OutLane)
	struct FBeltLane {
		// It's its route's lane (otherwise the lane nearest it)
		bool bRouteLane{ false };
		// That lane is for standing (escalator etiquette, FCrowdZone::StandingLanes)
		bool bStanding{ false };
		// On its route's lane: how far (cm, across the ground) it is from the end of the zone that lane leaves by
		double DistanceToEnd{ TNumericLimits<double>::Max() };
		// On its route's lane: where it is from that lane's line (cm, flat)
		FVector OffsetFromLane{ FVector::ZeroVector };
	};

	// The belt carrying an agent at Location (cm/s velocity). An agent whose route takes a lane of that zone is carried the way
	// that lane goes, wherever it is across the zone: one coming in at the top of a two-way escalator, or pushed across by the
	// crowd, isn't carried back out by the other way's lanes (faster than it walks, it would never get on). Any other agent
	// (none given, no route through it) the way the lane it's nearest goes (in a two-way zone, the side it's on), whichever way
	// it walks, so one walking against it is slowed. False if it's on no belt. OutLane, if given: the lane it's carried along
	bool GetBeltVelocity(const FVector& Location, FVector& OutVelocity, FMassEntityHandle Agent = FMassEntityHandle(), FBeltLane* OutLane = nullptr) const;

	// How many agents other than Except are heading into or along a lane (planning load: their routes claimed it)
	int32 GetLaneLoad(int32 ZoneId, int32 LaneIndex, FMassEntityHandle Except = FMassEntityHandle()) const;

	// Agent stopped making progress at Location (Walk To Destination's stuck check): in a zone, or in front of one its route
	// goes through, it avoids those for a while (FCrowdStuckMemory: round them where that isn't much further, other lanes)
	void ReportStuck(FMassEntityHandle Agent, const FVector& Location);

	// The zones Agent avoids for now (ReportStuck, ChooseOtherGate), empty if none
	TArray<int32> GetAvoidedZones(FMassEntityHandle Agent) const;

	// Agent's route takes these lanes, in place of its earlier claims (BuildRoute does this for the routes it plans)
	void ClaimLanes(FMassEntityHandle Agent, TConstArrayView<FCrowdLaneClaim> Claims);

	// Which agents' routes take which lanes (planning load)
	const FCrowdLaneClaims& GetLaneClaims() const { return LaneClaims; }

	// Smart pathing. A navmesh query filter that makes an agent's path the one that costs it least (FCrowdAgentCostFilter): its
	// time, effort and the crowds and queues in its way, weighed by its personality (Preference), with the zones' belts, lane
	// loads and gates as they are (GetZoneCostSnapshot). Null if smart pathing is off or there are no zones: the default filter
	// then. The path it finds is planned along lanes by BuildRoute as any other: a zone it runs along is joined, one it doesn't
	// isn't, and nothing is forced either way
	// Origin: where it plans from (it sees what is near it, FCrowdRouteChoiceTuning::VisionReachCm)
	// Agent is the entity that will walk the path: the zones it already heads into (its last route's claims) don't count it as
	// part of their queue
	FSharedConstNavQueryFilter MakeAgentQueryFilter(const ANavigationData& NavData, const FCrowdRoutePreference& Preference, FMassEntityHandle Agent, const FVector& Origin);

	// Smart pathing, reconsidering a route while walking: the seconds of waiting Agent feels getting into the zones its route still
	// heads into, as the zone costs are now (one lookup per zone in the snapshot, no path search; its own claim not counted).
	// False (no number) when it is within the settings' ReconsiderCommitCm of one of them, or has none: it has committed, or
	// there is nothing to reconsider
	// Public for the tests (ShouldReconsiderRoute is what uses it). Committed to the route as a whole: close to any one of its zones
	bool GetRouteWaitSeconds(FMassEntityHandle Agent, const FVector& Location, const FCrowdRoutePreference& Preference, double& OutSeconds);

	// The debug view of the costs (CrowdCostDebug, console crowd.debug.costs), drawn every tick it is on: each zone's line coloured by
	// the wait getting in and a label of what the path search sees there. Nothing in Shipping
	void DrawCostDebug();

	// A line for Agent's label in that view, standing at Location: its weights and the wait it expects at each zone its route goes
	// through (the way GetRouteWaitSeconds judges it)
	FString DescribeRouteCosts(FMassEntityHandle Agent, const FVector& Location, const FCrowdRoutePreference& Preference);

	// Whether a look at Agent's route is due at Now (enabled, and its next look has come or it has none yet and heads into a zone):
	// cheap, so Walk To Destination asks it before it builds the preference ShouldReconsiderRoute needs
	bool IsReconsiderLookDue(FMassEntityHandle Agent, double Now) const;

	// Walk To Destination asks at each progress check whether Agent should plan its route again: its first look after a plan is
	// what it later compares with, and every ReconsiderSeconds (its own, jittered by its seed) it looks again and says yes if the
	// wait it feels at the zones it still heads into has grown by more than its margin (by Patience). One lookup per zone, no
	// search; yes forgets what it compared with, the new plan starts afresh. No for an agent that has committed to a zone
	// Now is the world's time (a parameter so a test can move it). Game thread only, like the state it keeps
	bool ShouldReconsiderRoute(FMassEntityHandle Agent, const FVector& Location, const FCrowdRoutePreference& Preference, float Patience, double Now);

	// What kinds of zone a built zone is (CrowdZoneFlow::KindsOf, with its climb from its line and the Route Choice's EscalatorMinRiseCm)
	ECrowdZoneKind KindsOf(const FCrowdZone& Zone) const;

	// Whether Agent queues at, or was let into, a zone with a Max inside (a gantry): its route stays as it is, which planning again
	// mustn't change by costs that shift (ChooseOtherGate moves it when that is worth it to it)
	bool IsAtGate(FMassEntityHandle Agent) const;

	// The zones' costs as the path searches see them now: the same snapshot until FCrowdRouteChoiceTuning::ZoneCostRefreshSeconds
	// have passed, the zones changed or the navmesh was rebuilt. Public for the tests
	// bMayBeStale: not made again just because lanes were claimed or released since (only when its time is up or the navmesh changed): for
	// a look that only reads (reconsidering a route), which mustn't make every claim cost a rebuild
	TSharedRef<const FCrowdZoneCostSnapshot> GetZoneCostSnapshot(bool bMayBeStale = false);

	// The next GetZoneCostSnapshot makes the costs again, whatever their age (what they depend on changed in a way the zones don't see: a lift's
	// cabin moved, a test changed a setting)
	void InvalidateCostSnapshot() {
		FScopeLock Lock(&CostSnapshotLock);
		bCostSnapshotStale = true;
	}

	// Agent arrived: it no longer waits for any zone (FCrowdZoneWaiters)
	void StopWaiting(FMassEntityHandle Agent) { Waiters.Remove(Agent); }


	// Drops Agent's lane claims (its walk ended; its next walk plans a new route anyway), and it leaves every gate it waited
	// at or was let into (a zone with a Max inside)
	void ReleaseLanes(FMassEntityHandle Agent);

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
	// Lane-only zones a route has closed only because none of their lanes could be taken (logged once each)
	TSet<int32> UntakenZonesLogged;

	FNavPathSharedPtr FindWayRound(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FVector& Start, const FVector& End,
		bool bPartialAllowed, TConstArrayView<int32> LeftOut, FSharedConstNavQueryFilter& OutFilter) const;
	// BuildRoute's one plan: Avoid are zones the route goes round first (as zones closed to it are)
	ECrowdRouteResult PlanRoute(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FNavigationPath& NavPath, const FVector& End,
		const FNavCorridorParams& Params, FNavCorridor& OutCorridor, FNavPathSharedPtr& OutNavPath, TConstArrayView<int32> Avoid);

	FRouteAttempt PlanAlong(const ANavigationData& NavData, const FCrowdRouteAgent& Agent, const FNavigationPath& NavPath, const FVector& End,
		const FNavCorridorParams& Params, const FSharedConstNavQueryFilter& Filter, TConstArrayView<int32> Closed, TConstArrayView<int32> AgainstFlow,
		double Now, FNavCorridor& OutCorridor);

	// Alternating zones that asked to switch way are turned round (their lanes rebuilt at the next ApplyChanges)
	void SwitchAlternatingZones();

	// The agents ahead of Agent at Zone's gate for a route that isn't queued there yet, and how long (s) one with Ahead before it
	// waits for the gate at Pace (cm/s). Under FlowLock
	int32 GateAhead(const FCrowdZone& Zone, int32 ZoneId, FMassEntityHandle Agent, double Now) const;
	double GateWaitSeconds(const FCrowdZone& Zone, int32 Ahead, double Pace) const;

	// The zones' costs as they are now, for GetZoneCostSnapshot: the zone line, belt, and per way the lane loads, the gate's wait
	// and whether the way is open
	TSharedRef<FCrowdZoneCostSnapshot> MakeZoneCostSnapshot(double Now);

	// The snapshot of the zones' costs the path searches share, and the lock around it and what goes with it. It is made again when
	// old, when agents claim or release lanes (the queues just changed: a batch of agents planning together must see each other),
	// and when the zones change (ApplyChanges)
	mutable FCriticalSection CostSnapshotLock;
	TSharedPtr<const FCrowdZoneCostSnapshot> CostSnapshot;
	bool bCostSnapshotStale{ true };
	// Which zone each navmesh polygon is in, found as searches reach polygons: it depends on the navmesh and the zones' shapes only,
	// so it outlives the snapshots, and starts again when the navmesh generation it was found on changes or the zones do
	TSharedPtr<FCrowdPolygonZones> PolygonZones;
	int32 PolygonZonesNavGeneration{ INDEX_NONE };

	// Guards the alternating zones' state, which routes change. Routes are planned during Mass's processing, by StateTree
	// tasks that their declared dependencies keep on the game thread today; the lock keeps that from mattering
	mutable FCriticalSection FlowLock;

	// How many built zones have a belt, how many need the agents in them counted (CrowdZoneFlow::CountsAgentsInside, or a
	// Max inside), how many have a Max inside
	int32 NumBeltZones{};
	int32 NumCountedZones{};
	int32 NumGatedZones{};

	// The zone with a Max inside at whose mouth or queue Agent at Location is, on its way in: up to MaxBefore cm behind the
	// back of its queue (or before the mouth, with nobody queued), no further than half its width plus MaxBeside off its
	// line, or up to MaxDepth inside it (pushed in). On its way in: by its route's lane there, or, queued at it already, the
	// way it queued (a rebuild drops its claims until it plans again). OutDirection: the way it goes in; OutOffset: where it
	// is from that mouth. INDEX_NONE if none, or if Agent was let into a zone with a Max inside and stands in it. Under
	// FlowLock
	int32 FindGateAhead(FMassEntityHandle Agent, const FVector& Location, double MaxBefore, double MaxBeside, double MaxDepth,
		int32& OutDirection, FCrowdMouthOffset& OutOffset) const;

	// A queued agent's place in the world: Spot from Mouth (the mouth it goes in by), at height Z
	static FVector PlaceInWorld(const FCrowdZone& Zone, const FCrowdMouthOffset& Mouth, const FCrowdQueueSpot& Spot, double Z);

	// Agent leaves the gates of zones with a Max inside except those in Keep (its new route's zones)
	void LeaveGates(FMassEntityHandle Agent, TConstArrayView<int32> Keep);

	// Agent's route's lane in a zone, from its claims (looked up once into Lanes, for a loop over zones); null if none
	const FCrowdLaneKey* FindOwnLane(TOptional<TArray<FCrowdLaneKey>>& Lanes, FMassEntityHandle Agent, int32 ZoneId) const;

#if WITH_EDITOR
	// Crowd Lanes settings edited while playing (editor only: the .exe has no settings page): every zone is rebuilt with
	// them, and walking agents plan again
	void OnLaneSettingsChanged(UObject* Settings, struct FPropertyChangedEvent& Event);
	FDelegateHandle LaneSettingsChangedHandle;
#endif

	// A change every walking agent's route has to be planned again for (a zone made, moved, changed or removed). An
	// alternating zone turning only re-plans the agents whose routes go through it (ReplanAgents)
	bool bRoutesChanged{ false };

	// The zones agents avoid for a while: where they got stuck (ReportStuck), gantries left for quicker ones
	// (ChooseOtherGate). A zone's lanes go when it's rebuilt or removed, as its claims do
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

	// What an agent compares with when it reconsiders its route while walking (ShouldReconsiderRoute): the wait it felt at its
	// zones when it first looked after planning, when it looks next, and how many times it has looked (its jitter). Dropped when it
	// claims a new route (ClaimLanes), releases its lanes and when the world goes. Not saved in replays: a restored agent starts afresh.
	// Game thread only (no lock)
	struct FReconsidering {
		double PlannedSeconds{};
		double NextLook{};
		int32 Looks{};
	};
	TMap<FMassEntityHandle, FReconsidering> Reconsidering;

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

	// CountAgents' working lists, kept between frames so it allocates nothing once warmed up
	TArray<FCrowdGateOccupant> CountScratchInside;
	TSet<FMassEntityHandle> CountScratchSeen;
};
