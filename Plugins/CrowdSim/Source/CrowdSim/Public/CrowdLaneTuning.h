#pragma once

#include "CoreMinimal.h"
#include "Math/RandomStream.h"
#include "CrowdLaneTuning.generated.h"

namespace CrowdTuning {
	// A range of a setting at a personality Trait (0..1): from its first end (trait 0) to its second (trait 1)
	inline double ByTrait(const FFloatInterval& Range, float Trait) {
		return FMath::Lerp(double(Range.Min), double(Range.Max), double(FMath::Clamp(Trait, 0.f, 1.f)));
	}

	// How much of a hurry an agent is in (0..1): brisk (Pace) and impatient (1 - Patience). The same measure that sends agents
	// up an escalator rather than standing on it (FCrowdBeltTuning::WalksOnBelts) and that route choice weighs time and effort by
	inline double Hurry(float Pace, float Patience) {
		return double(FMath::Clamp(Pace, 0.f, 1.f)) * (1. - double(FMath::Clamp(Patience, 0.f, 1.f)));
	}
}

/**
 * How lane zones work, in one struct per concern (hybrid navigation). UCrowdLaneSettings (Project Settings -> Game -> Crowd
 * Lanes) holds the values every zone uses; the zone subsystem, its route planning and the zone agent processor read them
 * there and hand each part of the logic the struct it needs (CrowdLaneRouting, CrowdZoneFlow, FCrowdStuckMemory, ...),
 * which reads nothing global itself. A zone or an agent can later be given its own struct (a gantry with its own flow
 * timings) without the logic changing.
 *
 * The fields are plain EditAnywhere: the settings' struct members are what is Config (each saved as one ini key, with
 * all its fields) and what gives the Project Settings section.
 */

// How a zone's lanes are laid out
USTRUCT()
struct CROWDSIM_API FCrowdLaneLayoutTuning {
	GENERATED_BODY()

	// Width of a lane when a zone has as many as fit (its lane count 0): about one person and the room round them
	UPROPERTY(EditAnywhere, meta = (ClampMin = "30", Units = "Centimeters"))
	float LaneWidth{ 75.f };

	// Lanes keep this far off each side of a zone: the navmesh's agent radius, so lanes (and their portals) stay on the
	// navmesh, which ends that far from walls (a lane off it is never taken)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float WallClearance{ 40.f };

	// The narrowest lane a set lane count makes (fewer lanes than asked for if they'd be narrower): about a person's shoulders
	UPROPERTY(EditAnywhere, meta = (ClampMin = "20", Units = "Centimeters"))
	float MinLaneWidth{ 45.f };

	// A point further above or below a zone's line than this is on another floor (not in the zone)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "10", Units = "Centimeters"))
	float FloorTolerance{ 100.f };

	// How far out from the walkway of an object with walls (an escalator's sides, a gantry's cabinets: their inner faces)
	// the hidden nav edges stand that keep agents off them (the walls themselves are left out of the navmesh). The navmesh
	// ends the agent radius, rounded up to its cells, short of an edge (40 cm in 19 cm cells: 57 cm; Project Settings ->
	// Navigation Mesh, and the runtime navmesh's 40 cm): 35 cm out, it ends 22 cm inside the walls, and Recast's cells take
	// up to 19 cm more (measured on a 2 m escalator: 22 to 41 cm in, depending on how it lines up), so two agents fit side by
	// side on a 2 m walkway (17 cm, an agent radius in, left a strip as narrow as 92 cm there: agents jammed at the foot) and
	// a body (its personal space, 25-28 cm) at most brushes a wall. A narrow walkway's edges stand further out
	// (MinNavPassage). Applies to objects placed or moved after a change
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float NavEdgeGap{ 35.f };

	// The narrowest an object's two nav edges (inner faces) may be apart: further out than NavEdgeGap if its walkway is
	// narrow. Recast blocks every cell an edge touches (up to a cell, 19 cm, nearer) and then erodes the agent radius (3
	// cells): 171 cm leaves at least two walkable cells between them however the object lines up with the navmesh's cells
	// (any less, a 1 m gantry's passage could have no navmesh at all). To change with the navmesh's radius and cell size
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float MinNavPassage{ 171.f };

	// How far out from a walkway Width (cm) wide its nav edges stand: NavEdgeGap, or further if the walkway is narrower
	// than MinNavPassage allows
	double NavEdgeGapFor(double Width) const { return FMath::Max(double(NavEdgeGap), 0.5 * (double(MinNavPassage) - Width)); }
};

// How agents' routes use lanes
USTRUCT()
struct CROWDSIM_API FCrowdRouteTuning {
	GENERATED_BODY()

	// A path that runs along a zone for less than this walks the navmesh there: crossing a corridor, not going along it. For a lane-only
	// zone (gantry, escalator) at most half its length (CrowdZones::MinStretchOf), or a short gantry could never be run along
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float MinLaneStretch{ 150.f };

	// A route's corridor keeps out of the lane-only zones it isn't routed along (a gantry, an escalator beside its path): they are kept out
	// of by this much (cm, each side) more than the zone is wide: polygons are told apart by their centres, which a polygon reaching past a
	// zone's edge has outside it
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float CorridorKeepOutMargin{ 60.f };

	// ... and a corridor that still goes through one (its polygons are not all in the zone) is made again this wide (cm: tight round
	// the path, which was searched round the zone), much narrower than the engine's default corridor (ControllerPath::CorridorWidth)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "10", Units = "Centimeters"))
	float TightCorridorWidth{ 120.f };

	// Zones one route goes through along their lanes at most (more are walked on the navmesh)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1"))
	int32 MaxZonesPerRoute{ 4 };

	// Zones closed to an agent, or whose mandatory flow a planned route went against, that one route goes round at most (each one more path
	// search; more and it waits)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	int32 MaxClosedZonesPerRoute{ 4 };

	// How far an agent walks in from a zone's mouth (on its own line across it) before it has merged into its lane, and
	// how far before the end it starts spreading out again (FCrowdLaneFunnel)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float MergeLength{ 300.f };

	// An agent less than this far into a zone from the end it would go in by is at its entrance, not in it: a zone closed to
	// its way doesn't let it through (deeper in, it's let out, or it would be stuck)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float EntranceDepth{ 200.f };

	// ... but at most this share of a zone's length, so a short gantry still has an inside past both entrances
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "0.5"))
	float EntranceDepthMaxShare{ 0.25f };

	// A zone's entrance depth: EntranceDepth, at most EntranceDepthMaxShare of its length (2D, cm)
	double EntranceDepthFor(double ZoneLength2D) const { return FMath::Min(double(EntranceDepth), ZoneLength2D * EntranceDepthMaxShare); }
};

// How agents spread over the lanes going their way
USTRUCT()
struct CROWDSIM_API FCrowdLaneChoiceTuning {
	GENERATED_BODY()

	// How much further an agent goes (joining plus leaving a lane) to have one agent fewer in its lane; 0: always the
	// nearest lane. An agent's own FCrowdLanePreference can set its own (phase 4: from personality)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float DetourPerAgent{ 75.f };

	// A lane claim lasts the walk to and along the lane at the agent's speed, but at least as slow as this, so a stopped
	// agent's claim still ends. An alternating zone's claims always assume this pace (a crowd is slower than agents' own)
	// Also the slowest pace agents walk up a gantry queue at, and that a queuing agent judging another gantry assumes
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1", Units = "CentimetersPerSecond"))
	float MinClaimSpeed{ 50.f };
};

// One-way and alternating zones: who gets through, when an alternating zone turns, who goes against a flow
USTRUCT()
struct CROWDSIM_API FCrowdFlowTuning {
	GENERATED_BODY()

	// A request for an alternating zone's other way (agents waiting for it) counts for this long after the last one asked:
	// those still waiting ask again well within it; once they've all gone another way, its current way isn't held up
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1", Units = "Seconds"))
	float OppositeRequestLapseSeconds{ 10.f };

	// After turning, an alternating zone keeps its new way at least this long (at most its own hold) before the old way can
	// turn it back, so the agents who waited for it get in
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float MinOpenSeconds{ 5.f };

	// An agent moving slower than this is standing (lingering, or nudged about where it waits), not going through a zone:
	// it doesn't keep an alternating zone from turning
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "CentimetersPerSecond"))
	float MinMovingSpeed{ 10.f };

	// How much further the least defiant agent that ever goes against a zone's flow walks round instead (the most defiant:
	// none). See FCrowdLanePreference::FromPersonality
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float MaxAgainstFlowDetour{ 5000.f };

	// An agent never walks against a belt faster than this share of its walking speed: it would hardly move, or be carried
	// back (and stuck, then try the same again)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float MaxBeltShareAgainst{ 0.75f };
};

// Zones with a Max inside (a gantry: 1): where agents queue to go in, how long a place or a spot in the queue lasts
// (FCrowdZoneGate). The spacing in the queue, how fast agents walk up it and how long they wait come from each agent's
// personality (personal space, walking speed, Patience, Pace): how it lines up, steps up and cuts in
USTRUCT()
struct CROWDSIM_API FCrowdGateTuning {
	GENERATED_BODY()

	// The front of a zone's queue stands this far before its mouth (where the first one waits; the others line up behind,
	// each its own personal space plus the one ahead's apart). Also how far into the zone an agent not let in (pushed in) is
	// still sent back out to its place
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float HoldDistance{ 100.f };

	// How far (cm, centre to centre, along the zone) behind the agent ahead of it in the zone the next one is let in at the
	// least, wherever it stands (on top of the zone's pass depth): let in once the one ahead was past the paddles, one the
	// crowd had pushed up to the mouth went in practically touching it, one at its place a metre back with room (2026-11-17)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float EntrySpacing{ 150.f };

	// Agents whose route goes into a zone join its queue this close to the back of the queue (or to the mouth, with nobody
	// queued), along the zone or to the side of the line
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float AskDistance{ 300.f };

	// Agents this close to the back of a full zone's queue (or its mouth) on their way into it are queuing for it: their walk
	// doesn't count them as stuck (they'd give up and go round)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float QueueReach{ 600.f };

	// An agent let in keeps its place for as long as it takes to walk to the mouth at its own walking speed, plus this; not
	// in by then (it went another way), it gives it back
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.1", Units = "Seconds"))
	float AdmitSeconds{ 3.f };

	// A queued agent that hasn't asked to go in for this long has left the queue (queued agents ask every frame)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.05", Units = "Seconds"))
	float AskLapseSeconds{ 0.5f };

	// How long a queue that hasn't moved (nobody let in or come out: someone stands in the zone, or anything else keeps it
	// from emptying) is waited for before an agent gives up and goes round another way: the least patient (personality
	// Patience 0) after the first, the most patient (1) after the second. Longer than a slow queue's wait for one agent to go
	// through
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1", Units = "Seconds"))
	FFloatInterval GiveUpSeconds{ 15.f, 60.f };

	// How much each new measure of the time between letting queued agents in counts (0..1; the rest is the gate's earlier
	// estimate). An agent judging whether another gantry is quicker estimates its wait with it (FCrowdZoneGate::EstimateWait)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.01", ClampMax = "1"))
	float ServiceSmoothing{ 0.3f };

	// A queuing agent goes to another zone with a Max inside (the next gantry) if it gets through it this much sooner (its
	// expected wait here against its walk there plus the wait there): the least patient (personality Patience 0) for the
	// first, the most patient (1) for the second. Judged at its walk's progress checks (once a second)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	FFloatInterval SwitchSavingSeconds{ 3.f, 20.f };

	// Only zones whose mouth is this close to the queuing agent, ...
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float SwitchReach{ 1500.f };

	// ... and that run within this angle of the way it goes in (the gantries of one bank), are other ways in
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "90", Units = "Degrees"))
	float SwitchMaxAngle{ 30.f };

	// How deep (cm) an agent let into a zone with a Max inside goes before the next one is let in, for a lane zone that
	// doesn't say (ACrowdLaneZone::GetPassDepth; an object such as a gantry gives its own, its paddles). At most half the
	// zone's length; 0: once it's out
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float DefaultPassDepth{ 100.f };

	// How queues look and move (each agent its own, by its personality; ranges are at trait 0 → at trait 1). Set the ranges
	// to 0 for a queue in single file on the zone's line, every agent stepping up at once (a machine's)

	// How far to either side of the zone's line a queued agent stands, at most: each its own lean, half towards the one
	// ahead's, the front one a third of it, all of it from the third back (a queue fans out)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float QueueSway{ 60.f };

	// The gap a queued agent keeps behind the one ahead, on top of their personal spaces, by Patience: the impatient tailgate.
	// Each agent's own share of it varies by GapVariation either way
	UPROPERTY(EditAnywhere, meta = (Units = "Centimeters"))
	FFloatInterval GapByPatience{ 5.f, 70.f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float GapVariation{ 0.6f };

	// How far ahead its place must have moved before a queued agent steps up to it, by Patience: the impatient close every
	// small gap, the patient wait for a real one
	UPROPERTY(EditAnywhere, meta = (Units = "Centimeters"))
	FFloatInterval StepUpDistanceByPatience{ 15.f, 60.f };

	// How long a queued agent takes to react before stepping up (s), by Pace; each time different by ReactionVariation
	// either way
	UPROPERTY(EditAnywhere, meta = (Units = "Seconds"))
	FFloatInterval ReactionByPace{ 1.2f, 0.25f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float ReactionVariation{ 0.4f };

	// How fast a queued agent steps up, as a share of its walking speed, by Pace (further off than StepUpWalkDistance, as
	// when it joins at the back, it walks at its walking speed). The engine's movement slows it down as it arrives
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.05"))
	FFloatInterval StepUpSpeedByPace{ 0.5f, 0.95f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float StepUpWalkDistance{ 150.f };

	// A queued agent this close to its spot is there: it stands instead of walking to it
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float QueueArriveDistance{ 10.f };

	// How often a queued agent looks whether its queue is jammed for its patience, or another gantry gets it through sooner
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.1", Units = "Seconds"))
	float QueueLookSeconds{ 1.f };

	// The chance a joining agent cuts in, for the least patient (Patience 0) and briskest (Pace 1); none for the patient or
	// the slow (it's this times (1 - Patience) times Pace). One that does takes a turn up to CutSeconds earlier than it came,
	// going ahead of those who joined in that time before it, never of the front one
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float CutChance{ 0.3f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float CutSeconds{ 6.f };

	// A joining agent that cuts in takes a turn this share of CutSeconds earlier, picked per agent (its own random numbers)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	FFloatInterval CutShare{ 0.3f, 1.f };

	// How much sooner an agent with this Patience (0..1) must get through another gantry to go there
	double SwitchSaving(float Patience) const {
		const double Least{ FMath::Min(SwitchSavingSeconds.Min, SwitchSavingSeconds.Max) };
		const double Most{ FMath::Max(SwitchSavingSeconds.Min, SwitchSavingSeconds.Max) };
		return FMath::Lerp(Least, Most, double(FMath::Clamp(Patience, 0.f, 1.f)));
	}

	// How long an agent with this Patience (0..1) waits for a queue that doesn't move (at least a second, whatever the
	// settings' two ends)
	double GiveUpAfter(float Patience) const {
		const double Least{ FMath::Max(1., double(FMath::Min(GiveUpSeconds.Min, GiveUpSeconds.Max))) };
		const double Most{ FMath::Max(Least, double(FMath::Max(GiveUpSeconds.Min, GiveUpSeconds.Max))) };
		return FMath::Lerp(Least, Most, double(FMath::Clamp(Patience, 0.f, 1.f)));
	}
};

// Escalators and travelators
USTRUCT()
struct CROWDSIM_API FCrowdBeltTuning {
	GENERATED_BODY()

	// On a two-way belt, an agent nearer one way's lane than the other's by less than this share of the lane's width is on
	// neither (right between the two ways, swaying across the line, it isn't carried one way then the other)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "2"))
	float BeltDeadBandShare{ 0.5f };

	// Escalator etiquette (as in Singapore): on a belt, the left half of the lanes going each way is for standing (the belt
	// alone carries them), the rest for walking up or down it. An agent walks on belts if its Pace × (1 − Patience) is at
	// least this (the brisk and impatient, in a hurry); the others stand. At 0.77, about 3 in 10 of PP_Commuter's agents walk
	// (Pace 0.9–1, Patience 0.1–0.33), none of the default (0.5, 0.5)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float WalkerThreshold{ 0.77f };

	// How many more agents heading into its own side (standing or walking) it takes before an agent uses the other side's
	// lane instead: a long line on the left still doesn't send people to the right, only a very long one (rush hour, those
	// then stand on the right too). Lane claims last as long as walking the lane takes, so a stander's (carried at the belt's
	// speed alone) ends before it's off: the standing side counts fewer than stand on it, and the line that sends people
	// across is longer than this. Standers move only with the belt: a belt under 0.3 m/s (Walk To Destination's
	// progress check, 30 cm per second) takes them for stuck
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	int32 EtiquetteLoad{ 60 };

	// How far (cm, across the ground) before a belt's end a stander starts walking off, still carried: the belt's movement
	// isn't in its velocity, so one that stood to the end would stop dead there and start from nothing, and the next one,
	// delivered at the belt's speed, would run into it (agents jammed at escalators' ends, 2026-11-17). About a second of
	// a 1 m/s belt: up to speed as it leaves
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float StepOffDistance{ 100.f };

	// Keeping to its lane on a belt (going its way along its route's lane; its sideways velocity is always taken away): how
	// far (cm) across from the lane's line it may be before it's pulled back
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float LaneKeepBand{ 8.f };

	// How fast (cm/s) one beyond LaneKeepBand is pulled back towards its lane's line
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "CentimetersPerSecond"))
	float LaneKeepSpeed{ 60.f };

	// Waiting to get on a belt (UCrowdZoneSubsystem::IsWaitingForBelt): up to this far (cm) before the mouth its lane goes in by
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float BeltQueueReach{ 400.f };

	// ... up to this far (cm) beyond the escalator's sides
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float BeltQueueAside{ 150.f };

	// ... or up to this far (cm) inside its mouth
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float BeltQueueDepth{ 150.f };

	// How many progress checks (1 s apart) in a row one waiting to get on a belt may barely move before it counts as stuck
	// (others: 3). The belt keeps taking people, so a crowd at its mouth is a queue; one that hasn't moved for this long is
	// in a real jam
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1"))
	int32 BeltQueueStuckChecks{ 15 };

	// How far (cm) beyond an escalator's parts its slope allow zone reaches (UNavRefinementSubsystem::AddAllowZone: the max
	// slope never blocks a slope at least half in it). Where a landing meets the ramp Recast makes polygons much steeper than
	// the ramp (62 degrees on a 29 degree escalator), and blocking them cut the escalator off at its foot. Read as an
	// escalator begins play
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float SlopeAllowZoneMargin{ 50.f };

	// Whether an agent with this Pace and Patience (0..1) walks on belts (WalkerThreshold)
	bool WalksOnBelts(float Pace, float Patience) const {
		return CrowdTuning::Hurry(Pace, Patience) >= double(WalkerThreshold);
	}
};

// Agents a closed zone refuses: where they wait, and for how long they count as waiting
USTRUCT()
struct CROWDSIM_API FCrowdWaitTuning {
	GENERATED_BODY()

	// How far back (cm) from a closed zone's mouth an agent's waiting spot is, picked per agent in this range
	UPROPERTY(EditAnywhere)
	FFloatInterval WaitSetback{ 100.f, 400.f };

	// How far out (cm) beyond the zone's side an agent's waiting spot is, picked per agent in this range
	UPROPERTY(EditAnywhere)
	FFloatInterval WaitAside{ 50.f, 250.f };

	// After its route was refused (a zone closed to it, no path), an agent doesn't plan again for this long (s), by Patience:
	// Walk To Destination waits it out itself, whatever the StateTree does after the failure, so a refused agent plans at
	// most once per pause, never every frame
	UPROPERTY(EditAnywhere, meta = (Units = "Seconds"))
	FFloatInterval RouteRetryByPatience{ 0.5f, 1.5f };

	// How far round (cm, each axis) a waiting spot is looked for on the navmesh
	UPROPERTY(EditAnywhere)
	FVector WaitSpotSearch{ 150., 150., 200. };

	// Within this much of its spot, an agent is there (it waits where it is)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float WaitSpotReached{ 150.f };

	// A wall closer than this beyond the zone's side leaves no room to wait on that side
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float WaitBesideRoom{ 25.f };

	// A waiting spot is kept this far off a wall it's brought in from
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float WaitWallMargin{ 30.f };

	// An agent walks to its waiting spot only if that's at most this far along its path; further, it waits where it is
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float MaxWalkToSpot{ 2000.f };

	// ... and no more than this many times the straight line plus WaitDetourSlack (a spot reached round into another room
	// isn't)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1"))
	float WaitDetourFactor{ 2.f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float WaitDetourSlack{ 500.f };

	// A waiting agent stays registered as waiting (the zone is asked for it) this long after it last asked itself, plus its
	// walk to its spot; one that gave up (its step changed, it despawned) drops out then
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1", Units = "Seconds"))
	float WaiterRegistrationSeconds{ 20.f };

	// How often registered waiters' asks are repeated for them (keeping a hold going, turning an emptied zone for them)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.05", Units = "Seconds"))
	float WaiterAskInterval{ 0.5f };

	// An agent's setback and aside, picked from its own stream (the same each time); a range entered backwards still works
	double PickSetback(FRandomStream& Pick) const { return PickIn(WaitSetback, Pick); }
	double PickAside(FRandomStream& Pick) const { return PickIn(WaitAside, Pick); }

private:
	static double PickIn(const FFloatInterval& Range, FRandomStream& Pick) {
		return Pick.FRandRange(FMath::Min(Range.Min, Range.Max), FMath::Max(Range.Min, Range.Max));
	}
};

/**
 * How agents weigh the cost of a path (smart pathing, CrowdRouteChoice, FCrowdAgentCostFilter). The path search of each agent
 * finds the path that costs it least, in seconds as it feels them: the time it takes, the wait in queues, the effort of
 * climbing, and the crowd it walks through, each times a weight from its personality. A gantry's queue, an escalator's belt, a
 * ramp's climb are only things that change what a stretch costs: nothing says a path must or must not go through any of them.
 *
 * Ranges are the value at trait 0 → at trait 1 (so a falling range is backwards on purpose, e.g. EffortWeightByHurry).
 */
USTRUCT()
struct CROWDSIM_API FCrowdRouteChoiceTuning {
	GENERATED_BODY()

	// Off: every agent's path is the shortest (the navmesh's own costs), as before smart pathing
	UPROPERTY(EditAnywhere)
	bool bEnabled{ true };

	// The queues, loads and gates the cost function sees (the zone cost snapshot) are looked at again after this long. Costs
	// nothing per path search; a longer time makes agents see a queue later
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.05", Units = "Seconds"))
	float ZoneCostRefreshSeconds{ 0.5f };

	// A gate's turn that hasn't been measured yet takes the walk through its zone at this pace (the zone cost snapshot is the same
	// for every agent, so it can't use the asker's own)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1", Units = "CentimetersPerSecond"))
	float UnmeasuredTurnSpeedCmPerSecond{ 150.f };

	// An agent that stands in a zone it may not walk against (pushed in, or recovering from a failed walk) can back out against its flow
	// this far (cm along it) from where it is, to leave by the end it is nearest: not through the whole zone
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float ZoneBackOutCm{ 80.f };

	// Walking into a zone against its flow (a one-way zone the other way): a path never goes that way if the zone's flow is mandatory
	// (Flow mandatory). Where it isn't, it is nearly as bad: an agent only ever considers it with a small chance by its Defiance (0 at
	// Defiance 0: never; the range's other end for the most defiant). Whether it does is its own for each zone for as long as its
	// decision seed stays (a hash of the seed and the zone, as how it misjudges a zone: the same all walk, no random numbers used, and
	// a replay, which restores the seed, judges the same); an agent that doesn't treats the zone as a mandatory flow. (An alternating
	// zone facing the other way is only waited for: SwitchWaitSeconds)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	FFloatInterval AgainstFlowChanceByDefiance{ 0.f, 0.03f };

	// ... and when it does consider it, it costs this many seconds of waiting (before the weight of waiting): a way round that is not
	// much longer is taken instead
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float AgainstFlowSeconds{ 120.f };

	// The room one agent takes in a line (centre to centre, cm): a lane passes one agent every Headway / speed seconds, and a
	// stretch of lane holds its length / Headway of them before the rest queue at its mouth
	UPROPERTY(EditAnywhere, meta = (ClampMin = "20", Units = "Centimeters"))
	float HeadwayCm{ 80.f };

	// How many of the agents heading into a lane count as ahead of an agent at its mouth, each costing it a headway's time to go in
	// (0..1): the wait starts with the first, so a crowd spreads over escalators before the nearest is full. At 0 only the agents
	// beyond what the lane holds make it wait
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float QueueAheadShare{ 0.75f };

	// Climbing under one's own power (stairs, a ramp, walking up an escalator) costs this many seconds per metre gained, before
	// the weight below. A belt carries part of the way, so walking on one costs the share of steps it still takes
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	float ClimbEffortSecondsPerMetre{ 6.f };

	// Going down costs this share of going up
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float DescentEffortShare{ 0.25f };

	// The slowest an agent walking against a belt is costed as getting along, as a share of its own pace: its time is the
	// stretch over this, and the steps it takes per cm gained up to its pace over this (4 times the stairs' at 0.25: more steps
	// for each metre, on purpose). Tuned on its own, not derived from Flow's MaxBeltShareAgainst, which limits the real agents
	// (about the same, 1 - 0.75)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.05", ClampMax = "1"))
	float MinNetSpeedShare{ 0.25f };

	// Walking through a crowd costs this many extra seconds per second spent in a lane full to what its stretch holds (less
	// when it's emptier), before the weight below: the discomfort of a crowd, over and above what it delays (that is the wait)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	float CrowdDiscomfortShare{ 0.5f };

	// Crowds on open floor (smart pathing sees them where there is no lane to count): agents are counted into a grid of cells this
	// big (cm), each spread over the four cells round it, and a step's polygon reads the cell under it. Lanes keep their own loads
	// (the routes' claims), not this
	UPROPERTY(EditAnywhere, meta = (ClampMin = "50", Units = "Centimeters"))
	float DensityCellCm{ 200.f };

	// How often the agents are counted again
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.1", Units = "Seconds"))
	float DensitySampleSeconds{ 0.5f };

	// A count older than this many sample times is not used (nobody is counted while there are no agents, so an old one would
	// describe a crowd that has gone)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1"))
	float DensityMaxAgeSamples{ 4.f };

	// Floors this far apart (cm) are not the same crowd: a concourse isn't crowded by the platform under it. Floors are centred on
	// multiples of this, so the ground at height 0 is the middle of one
	UPROPERTY(EditAnywhere, meta = (ClampMin = "100", Units = "Centimeters"))
	float DensityFloorHeightCm{ 300.f };

	// The density (people per m²) at which a crowd on open floor is as uncomfortable as it gets (about Fruin's level of service
	// C-D: a walkway where passing others is hard), and the one at which walking is slowest (a jam), where it is MinDensitySpeedShare
	// of the agent's pace. The nervous (CrowdWeightByNervousness) feel the first more, everyone the second
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.1"))
	float CrowdedDensityPerM2{ 2.f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.2"))
	float JamDensityPerM2{ 5.f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.05", ClampMax = "1"))
	float MinDensitySpeedShare{ 0.3f };

	// Choosing among the members of a SET step (CrowdDestinationChoice): the agent weighs this many of the nearest by what getting to
	// each costs it (one path search each), not any of them at random
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1"))
	int32 DestinationCandidates{ 4 };

	// How much further away a destination counts for each cm of height it differs by, when the nearest are picked: a level up or down
	// is a ramp or an escalator away, not a straight line. 1: straight-line distance
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1"))
	float DestinationHeightFactor{ 3.f };

	// Destinations that cost no more than the cheapest times (1 + this) plus the slack are the same to it, and it takes one of them at
	// random: a crowd spreads over them instead of all taking the one that is a little cheaper. 0 and 0: always the cheapest
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	float DestinationToleranceShare{ 0.15f };

	// ... in cm of walking at its pace (the unit of a path's cost): 300 cm is about two seconds of walking
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float DestinationToleranceSlackCm{ 300.f };

	// Limited vision: an agent only knows the queues, lane loads and crowds it can see. Within this far (cm) of a zone, or of a stretch
	// of open floor, it sees it as it is; over the next VisionFadeCm less and less (it guesses it empty); beyond, not at all. So an agent
	// far from the escalators heads for the nearest as it would without knowing, and finds the queue as it comes into view (it
	// reconsiders its route as it walks, ReconsiderSeconds). Seen from where it plans. 0: sees all of it, as every agent did before
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float VisionReachCm{ 2500.f };

	// Over how far beyond VisionReachCm what it sees fades to nothing
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1", Units = "Centimeters"))
	float VisionFadeCm{ 2000.f };

	// Reconsidering a route while walking: about every this many seconds (each agent its own, by a hash of its seed) an agent looks
	// again at the queues of the zones it still heads into, one lookup each in the cost snapshot and no path search. It plans a new
	// route only if the wait it expects there is more than when it chose, by more than its margin (by Patience: the patient put
	// up with more); the margin is also what stops it changing its mind back and forth. Not near a zone's mouth: there it has
	// committed (it queues, or is in)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.5", Units = "Seconds"))
	float ReconsiderSeconds{ 5.f };

	// How much each agent's interval between looks varies, either way (0..1; a hash of its seed). Looks come with the 1 s progress
	// checks, so an interval is at least that
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float ReconsiderJitter{ 0.4f };

	// How many more seconds of waiting it must expect at its zones than when it chose, at Patience 0 → 1, before it plans again
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	FFloatInterval ReconsiderMarginByPatience{ 3.f, 10.f };

	// Within this far of a zone it heads into, it has committed to its route (no looks)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float ReconsiderCommitCm{ 400.f };

	// What a second of walking is worth to an agent, by how much of a hurry it's in (Pace × (1 - Patience))
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	FFloatInterval TimeWeightByHurry{ 0.8f, 1.6f };

	// What a second of waiting in a queue is worth: the hurried feel it longer
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	FFloatInterval WaitWeightByHurry{ 1.f, 2.5f };

	// What effort is worth: the slow and patient would rather not climb (they stand on an escalator, wait for the lift), the
	// brisk and impatient (commuters) will spend it to save time
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	FFloatInterval EffortWeightByHurry{ 2.f, 0.4f };

	// What a crowd is worth avoiding: the nervous avoid one
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	FFloatInterval CrowdWeightByNervousness{ 0.5f, 2.f };

	// The share of a zone's cost an agent gets wrong (it doesn't see the queue, or knows the way badly), by Curiosity: each zone by
	// its own factor within 1 plus or minus this, the same for that agent all walk (CrowdRouteChoice::NoiseFactor). So agents
	// with the same weights don't all choose alike when two ways cost nearly the same. 0 at both ends: every zone is as it is.
	// At most MaxPerceptionNoise (a factor never reaches 0: FFloatInterval can't be clamped per end, so the code does)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "0.9"))
	FFloatInterval PerceptionNoiseByCuriosity{ 0.f, 0.3f };

	static constexpr float MaxPerceptionNoise{ 0.9f };

	// A belt that climbs more than this (cm) from end to end is an escalator (ECrowdZoneKind::Escalator, which a personality may be
	// kept out of); a flatter one is a travelator
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float EscalatorMinRiseCm{ 40.f };

	// How long (s) an alternating zone (an accessible gantry) is expected to take to turn to an agent's way when it faces the
	// other way now: its hold, and the time to empty. A path through it for then costs this much waiting at its way in (a way that
	// stays closed, a one-way zone the other way, is AgainstFlowChanceByDefiance's and AgainstFlowSeconds')
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float SwitchWaitSeconds{ 20.f };
};

// How the lift runs and what a ride costs an agent deciding whether to take it (CrowdLift, ACrowdLift). The lift's own numbers (how many
// people the cabin holds, how fast it travels, which floors it serves) are on the lift object
USTRUCT()
struct CROWDSIM_API FCrowdLiftTuning {
	GENERATED_BODY()

	// The doors opening and closing (s); the cabin never moves with them open
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float DoorOpenSeconds{ 1.5f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float DoorCloseSeconds{ 1.5f };

	// The doors stay open at least this long at a stop (s) while people get out and in, and for as long as anyone is still walking
	// in (up to MaxDwellSeconds)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float MinDwellSeconds{ 3.f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float MaxDwellSeconds{ 10.f };

	// How long each person takes to board (s): a queue ahead of an agent delays it this much per person
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float BoardSecondsPerPerson{ 1.f };

	// Speeding up and slowing down (s added to every trip, whatever its length)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float AccelerationSeconds{ 1.5f };

	// A stop on the way for somebody else (doors open, close and the dwell, s)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float IntermediateStopSeconds{ 8.f };

	// The share of the riders already in the cabin who get out before an agent's stop: the room it finds when it opens there
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float RidersLeavingShare{ 0.5f };

	// How full the cabin (0..1) is before it feels crowded to an agent, and what a full one costs it (s of discomfort, times its
	// Crowd weight: the nervous mind it most)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float CrowdedShare{ 0.6f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float FullCabinDiscomfortSeconds{ 25.f };

	// What a lift costs an agent who could do without it, on top of the wait and ride (s): lifts are for those who need them, and
	// people who can use an escalator or the stairs mostly do. Not for a disabled agent
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float OthersReluctanceSeconds{ 20.f };

	// Whether agents' routes go by lifts: the walk task takes a route's lift leg (walk to the lobby, queue, ride, plan again from the exit). Off, a
	// lift's link is no way for a path search and a lift in a layout leads nobody astray
	UPROPERTY(EditAnywhere)
	bool bRoutesUseLifts{ true };

	// How many people a cabin holds per square metre of its floor (a standing crowd: 3 is comfortable, 4 is packed)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.5"))
	float PeoplePerSquareMetre{ 3.f };

	// The lobby in front of each door (a pad of floor at every stop above the first: the lift builds it, with no navmesh under-fill so it
	// can sit over the floor below): how far it reaches from the cabin's door (cm), and the height of the cabin drawn (cm)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "50", Units = "Centimeters"))
	float LobbyDepthCm{ 200.f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "100", Units = "Centimeters"))
	float CabinHeightCm{ 240.f };

	// A disabled agent boards before the others waiting (priority for those who need it): only the disabled ahead of it count
	UPROPERTY(EditAnywhere)
	bool bDisabledBoardFirst{ true };

	// An agent whose route goes by a lift calls the cabin once it is this close (cm) to the lobby, so it is there when it arrives instead of
	// starting only then
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "10000"))
	float PreCallDistanceCm{ 1500.f };

	// How long (s) the doors wait at a stop for an agent that called the cabin there and is still on its way to the lobby (they are held open for it
	// from the call, up to MaxDwellSeconds; an agent still not there by then is forgotten)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "60"))
	float ApproachHoldSeconds{ 3.f };

	// An agent walking up to a lift's lobby counts as nearly there, so the doors wait for it, once it is this close (cm: about four seconds' walk)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "3000"))
	float DoorsWaitDistanceCm{ 700.f };

	// Nobody more is let in once the doors have this little of their longest wait (MaxDwellSeconds) left: one that could not get in before they shut would be
	// put back, so the queue waits for the cabin to come again
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "30"))
	float AdmitCutoffSeconds{ 4.f };

	// How much longer (s) than MaxDwellSeconds the doors stay open for someone already walking in or out of them, so nobody is shut out and put back
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "60"))
	float DoorwayGraceSeconds{ 12.f };

	// The chance that an agent queued at a stop goes in while some of those leaving are still in the cabin or its doorway: (1 - its Patience) times the
	// room those leaving leave (1 less their share of the cabin), times this. So the patient mostly wait for everyone to get out, and the less patient
	// are the likelier to push in the fewer are left inside. 1: as that says; 0: nobody pushes in
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float RushChanceScale{ 1.f };

	// Those waiting for the lift stand on whatever floor there is around its door, nearest first, outside the lane between the door and the lobby that those
	// getting out use. How far apart they stand (cm), how far from the lobby they may stand, and how long (cm from the lobby) and how much wider than the
	// doorway (cm each side) that lane is
	UPROPERTY(EditAnywhere, meta = (ClampMin = "30", ClampMax = "200"))
	float WaitingSpacingCm{ 70.f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "100", ClampMax = "3000"))
	float WaitingReachCm{ 900.f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1000"))
	float ExitLaneLengthCm{ 300.f };

	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "200"))
	float ExitLaneMarginCm{ 30.f };

	// How far beside the doorway (cm) the floor pad in front of a lift's upper door reaches on each side, for those waiting there to stand on
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "300"))
	float WaitingSideCm{ 70.f };

	// Those getting out leave one at a time, the nearest the door first: each starts walking out only once every rider nearer the door has started and this
	// long (s) after the last one did, so eight people do not meet in the doorway at once
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "3"))
	float LeaveStaggerSeconds{ 1.f };

	// An agent whose route goes by a lift joins its queue once it is this close (cm) to the lobby, and walks to its own place beside the doorway,
	// instead of walking to the middle of the lobby (the doorway's line) first
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "2000"))
	float QueueJoinDistanceCm{ 500.f };

	// How close (cm) a rider gets to its place in the cabin, or to the lobby it walks out to, before it counts as there
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1", ClampMax = "100"))
	float RiderReachCm{ 15.f };

	// How far (cm) the places in the cabin are kept from its walls
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "100"))
	float CabinMarginCm{ 30.f };
};

// Agents walking towards each other on open floor: each steers to its own left, so they pass (UCrowdPassingProcessor, CrowdPassing)
USTRUCT()
struct CROWDSIM_API FCrowdPassingTuning {
	GENERATED_BODY()

	// Off: only Mass avoidance, which is symmetric (two agents head on may mirror each other and stop)
	UPROPERTY(EditAnywhere)
	bool bEnabled{ true };

	// The side agents pass on: their own left (as people keep left in Singapore, and as lanes do), or right
	UPROPERTY(EditAnywhere)
	bool bKeepLeft{ true };

	// How far ahead an oncoming agent starts to ask this one to give way: linked to the agent's avoidance (DA_CrowdAgent's Obstacle
	// Avoidance): the distance it walks in this share of the avoidance's Predictive Avoidance Time at its speed (a fast agent looks
	// further), never more than the avoidance's Obstacle Detection Distance and never less than MinReachCm. One place to tune how far
	// agents look when steering round people
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float HorizonShare{ 0.7f };

	// ... and at least this far, for a slow agent
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float MinReachCm{ 150.f };

	// Added to the width of an agent's two bodies (taken as the same size): how far to the side an oncoming agent can be and still be in the way
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float WidthMarginCm{ 40.f };

	// An agent meaning to walk slower than this (its move target's desired speed, not its actual speed: one braked to a stand-off
	// still passes) has no heading to pass on, and one this slow isn't passed (never counted below 1)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1", Units = "CentimetersPerSecond"))
	float MinSpeedCmPerSecond{ 30.f };

	// How far against each other two headings must be to count as oncoming (1: exactly opposite)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float MinOpposition{ 0.5f };

	// The sideways acceleration at a full ask (one oncoming agent close and right in the way): gentle, a drift to the side rather than a
	// shove (avoidance's own forces are of the same order)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "CentimetersPerSecondSquared"))
	float MaxSideAccelerationCmPerSecond2{ 220.f };

	// Several oncoming agents ask for more, up to this many times the single one
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	float MaxAsk{ 1.5f };

	// Each agent looks for oncoming agents once in this many frames (staggered by agent), with that many times the force on the frames it
	// does: the same push on average, if the force lasts one frame (it is one frame's worth of acceleration), for a fraction of the
	// neighbour lookups. 1: every frame. Halves the effect at 2 (measured), so only for a crowd the lookups are too much for
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1", ClampMax = "4"))
	int32 FrameStride{ 1 };

	// How much less way a fully defiant agent (personality Defiance 1) gives: 0 gives the same as anyone, 1 none
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float DefianceDamping{ 0.5f };
};

// Agents that stopped making progress in or at a zone
USTRUCT()
struct CROWDSIM_API FCrowdStuckTuning {
	GENERATED_BODY()

	// How long an agent remembers the zones it got stuck at (and goes round them, or takes other lanes)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Seconds"))
	float StuckMemorySeconds{ 30.f };

	// A way round a zone an agent got stuck at that's longer than this isn't taken (it goes through again, other lanes)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float MaxStuckDetour{ 3000.f };

	// How many agents' worth of load a lane it got stuck on counts for it (it takes another lane if there is one)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	int32 StuckLaneLoad{ 6 };

	// Stuck this close in front of an end (beyond half its width) of a zone its route goes through, it's stuck at it
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float StuckNearZone{ 300.f };
};

// Where and for how long agents stop between steps (the Dwell task): pausing where they are, stepping aside out of the way, or going somewhere to stand.
// All of it is judged from numbers here and from what the agent is like (Curiosity: how far it goes; Pace and Patience: how much walking is worth it, how
// crowded a place it puts up with, how long it stays)
USTRUCT()
struct CROWDSIM_API FCrowdDwellTuning {
	GENERATED_BODY()

	// How many places besides where it stands an agent weighs
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "32"))
	int32 Candidates{ 8 };

	// How far (cm) from where it stands it looks for a place, by Curiosity
	UPROPERTY(EditAnywhere, meta = (Units = "Centimeters"))
	FFloatInterval ReachByCuriosity{ 300.f, 1200.f };

	// A place is never within this (cm) of a lane-only zone's strip (a gantry, an escalator, a one-way zone) or a lift's lobby; the margin is what stands for the
	// queue that forms at them (a lift's waiting places can reach further than this from its lobby: Crowd Lanes -> Lift -> WaitingReachCm)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float KeepClearCm{ 450.f };

	// People like to stand by a wall, out of the way: a place within WallComfortCm of one has the whole of the wall's appeal, none from WallReachCm out
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float WallComfortCm{ 120.f };
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float WallReachCm{ 600.f };

	// How much each counts in a place's worth (its appeal is 0..1 for each): the wall, the crowd there (people per m² against what the agent puts up with:
	// DensityToleranceByPatience), and the walk (against its reach), the walk's by Hurry (Pace and impatience: the hurried won't go far to stand)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	float WallWeight{ 1.f };
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	float DensityWeight{ 1.5f };
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	FFloatInterval WalkWeightByHurry{ 0.2f, 1.2f };

	// How crowded (people per m²) a place an agent will stop in may be, by Patience: more than this and it isn't a place to stand (and it leaves one that got so)
	UPROPERTY(EditAnywhere)
	FFloatInterval DensityToleranceByPatience{ 0.4f, 1.2f };

	// Places whose score is within this of the best's are as good as it: it takes one of them at random. In score units (a place's score runs from about
	// -(DensityWeight + WalkWeight) to WallWeight), so it moves with the weights
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	float ChoiceTolerance{ 0.15f };

	// It leaves a place only once the crowd there is this share more than it puts up with (a place chosen just under its limit isn't left at the first look)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	float DensityLeaveMargin{ 0.25f };

	// How far (cm) a random place may be snapped onto the navmesh horizontally; one with no floor that near is dropped
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float ProjectionToleranceCm{ 100.f };

	// How long it stays (s) at a place, by Patience, and how much that varies from agent to agent (a share of it)
	UPROPERTY(EditAnywhere, meta = (Units = "Seconds"))
	FFloatInterval StaySecondsByPatience{ 3.f, 20.f };
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float StayVariation{ 0.4f };

	// How fast it walks to a place, a share of its walking speed, by Pace (it isn't in a hurry: it is stopping)
	UPROPERTY(EditAnywhere)
	FFloatInterval WalkSpeedShareByPace{ 0.6f, 0.9f };

	// Within this (cm) of its place it is there
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float ArriveCm{ 80.f };

	// It gives up a walk that takes longer than this many times the time it should (it was held up: it stands where it is)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1"))
	float WalkTimeoutShare{ 3.f };

	// How often (s) it looks at where it stands to see whether it should go on
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0.1", Units = "Seconds"))
	float LookSeconds{ 1.5f };
};

// Stopping to look before a choice point (CrowdHesitate): an unsure agent heading for a gantry, an escalator or a lift stops a moment outside where people queue,
// and plans again after it
USTRUCT()
struct CROWDSIM_API FCrowdHesitateTuning {
	GENERATED_BODY()

	// Off: nobody hesitates
	UPROPERTY(EditAnywhere)
	bool bEnabled{ true };

	// How far (cm) from the choice point's strip an agent may stop: beyond the margin Dwell keeps clear of it (FCrowdDwellTuning::KeepClearCm, the queue's
	// room), and no further than where it can see the choice it faces
	UPROPERTY(EditAnywhere, meta = (Units = "Centimeters"))
	FFloatInterval BandCm{ 600.f, 1400.f };

	// The chance (0..1) an agent stops at a choice point, by Nervousness (rolled once for each choice point of a walk)
	UPROPERTY(EditAnywhere)
	FFloatInterval ChanceByNervousness{ 0.f, 0.6f };

	// A crowd at the place makes the unsure stop: the chance rises by this share at the most crowded an agent puts up with (0: the crowd makes no difference)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0"))
	float CrowdChanceGain{ 1.f };

	// How long it stops (s), by Nervousness, and how much that varies from agent to agent (a share of it)
	UPROPERTY(EditAnywhere, meta = (Units = "Seconds"))
	FFloatInterval PauseSecondsByNervousness{ 1.f, 4.f };
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float PauseVariation{ 0.4f };
};

// Running late (CrowdHurry): on some steps an agent is in a hurry. Who, and what it does to them, all from here and their own traits
USTRUCT()
struct CROWDSIM_API FCrowdHurryTuning {
	GENERATED_BODY()

	// Off: nobody hurries
	UPROPERTY(EditAnywhere)
	bool bEnabled{ true };

	// The chance an agent is hurried on a step (decided afresh at each step, by a hash of its seed), by how hurried it is by nature: its CrowdTuning::Hurry measure,
	// Pace x (1 - Patience), the one route choice and the belts use (not the same thing as being hurried on a step). The defaults hurry about two in five of the
	// brisk, impatient agents that most profiles make, and almost none of the patient and slow
	UPROPERTY(EditAnywhere)
	FFloatInterval ChanceByHurry{ 0.05f, 0.7f };

	// A hurried agent is briefer: its Pace goes this share of the way to 1 (0..1)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float PaceShareToOne{ 0.5f };

	// ... and less patient: its Patience falls by this share of itself (0..1). Together they send it the quicker way, up an escalator rather than standing on it, into a
	// queue ahead of others more readily, to a gap sooner, and away from a queue that doesn't move earlier
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float PatienceLossShare{ 0.6f };

	// How many times faster it walks than it otherwise would (1 = no faster), by its Pace; never faster than the agents' top speed
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1"))
	FFloatInterval SpeedFactorByPace{ 1.1f, 1.35f };
};

// Giving way to those who need room (CrowdYield, UCrowdYieldProcessor): a wheelchair user, or someone in a great hurry, walking up to agents in its path: they
// step aside, gently, to the side they are already on. Who needs room and how much is here; how readily an agent gives way is its own Patience
USTRUCT()
struct CROWDSIM_API FCrowdYieldTuning {
	GENERATED_BODY()

	// Off: nobody gives way (only Mass avoidance and passing)
	UPROPERTY(EditAnywhere)
	bool bEnabled{ true };

	// How much room a disabled agent needs (0..1: the share of the full push it asks of those in its way), and a hurried one (0: none; it is a small ask: most
	// agents in a hurry are walking with the crowd)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float NeedDisabled{ 1.f };
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float NeedHurried{ 0.f };

	// How far ahead of the agent that needs room it asks (cm), and how far to the side of its line an agent can be and still be in the way (added to the width
	// of the two bodies, taken as the same size)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float ReachCm{ 450.f };
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "Centimeters"))
	float WidthMarginCm{ 40.f };

	// Neither asks nor is asked below this speed: a standing agent has no heading, and one standing (waiting, in a queue) is not pushed about
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1", Units = "CentimetersPerSecond"))
	float MinSpeedCmPerSecond{ 30.f };

	// The sideways acceleration an agent in the way is given at a full ask (gentle: a step aside, not a shove; avoidance's own forces are of the same order)
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", Units = "CentimetersPerSecondSquared"))
	float MaxSideAccelerationCmPerSecond2{ 260.f };

	// How readily an agent gives way (0..1: the share of the ask it follows), by its Patience; and how much less so a defiant one (Defiance 1) does
	UPROPERTY(EditAnywhere)
	FFloatInterval ConsiderationByPatience{ 0.4f, 1.f };
	UPROPERTY(EditAnywhere, meta = (ClampMin = "0", ClampMax = "1"))
	float DefianceDamping{ 0.6f };
};
