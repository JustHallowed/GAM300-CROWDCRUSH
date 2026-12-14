#pragma once

#include "CoreMinimal.h"
#include "CrowdLanePreference.h"
#include "CrowdLaneTuning.h"

struct FNavCorridor;
struct FNavCorridorPortal;
struct FZoneGraphStorage;

// Where a path runs along a zone and a lane it can take there (CrowdLaneRouting::LanesForRun)
struct FCrowdLaneCrossing {
	int32 ZoneId{ INDEX_NONE };
	int32 LaneIndex{ INDEX_NONE };
	// Where the lane is joined and left: the lane segment (from its first point) and the point on it
	int32 EntrySegment{};
	int32 ExitSegment{};
	FVector Entry{ FVector::ZeroVector };
	FVector Exit{ FVector::ZeroVector };
	// How far (cm) the lane is from the path where it's joined plus where it's left: the detour of taking it
	double PathDistance{};
};

/**
 * How one agent walks into and out of a lane stretch at the zone's ends: in across the mouth on its own line (where its
 * path comes into the zone), merging into the lane over MergeLength, and out again spreading to where its path goes.
 * Before, every agent aimed at the lane's end point, and in front of a one-lane gantry they jammed there.
 *
 * Every offset is in cm across the lane at that end, along the lane's right (Up x its direction): negative is left of it.
 * Left and Right are the room there (the lane's own edges at least, half its width either side); Across is where this
 * agent crosses the mouth, within the room. All zero (the default): a plain lane, aimed at its end point (joined or left
 * mid-zone, through a side door). UCrowdZoneSubsystem::FunnelFor fills it from the zone, the navmesh and the route tuning's MergeLength.
 */
struct FCrowdLaneFunnel {
	struct FEnd {
		double Left{};
		double Right{};
		double Across{};
	};
	FEnd Entry;
	FEnd Exit;
	// Over how far (cm) along the lane it narrows to the lane and widens again (at most half the stretch)
	double MergeLength{};
};

// Where a sampled path first runs along a zone: where it comes in and goes out, and which way along the zone's line
struct FCrowdZoneRun {
	FVector PathIn{ FVector::ZeroVector };
	FVector PathOut{ FVector::ZeroVector };
	// +1: along the zone's centre line (from its first point to its last), -1: against it
	int32 Direction{};
};

// Where a point is from the mouth of a zone (the end it goes in by; CrowdLaneRouting::OffsetFromMouth): how far in, along
// the zone's end stretch (negative before the mouth), how far off its line, the way in (flat, unit), and the mouth's middle
struct FCrowdMouthOffset {
	double Along{};
	double Beside{};
	FVector Inward{ FVector::ForwardVector };
	FVector Mouth{ FVector::ZeroVector };
};

/**
 * The geometry of hybrid routes, needing no world: where a path runs along a zone, which of its lanes go the path's way,
 * lane stretches as path corridor portals, where agents wait beside a zone. UCrowdZoneSubsystem puts it together with the
 * navmesh. It reads no settings: the distances it compares against (minimum stretch, floor tolerance, ...) are passed
 * in, by callers that take them from UCrowdLaneSettings.
 */
namespace CrowdLaneRouting {
	// ---- Paths and zones ----

	// The path's points PathSampleStep (25 cm) apart along it, for FindZoneRun
	CROWDSIM_API TArray<FVector> SamplePath(TConstArrayView<FVector> Path);

	// How far along Path (cm, 2D) its point nearest Point is
	CROWDSIM_API double DistanceAlong(TConstArrayView<FVector> Path, const FVector& Point);

	// The length (cm) of a walk through points
	CROWDSIM_API double Length(TConstArrayView<FVector> Points);

	// Where the sampled path first runs along a zone (its line and width) for at least MinStretch (cm) along its line, inside it
	// (IsInZone: between its ends, on its floor within FloorTolerance cm of its line). False if it runs along none (crossing
	// it, or cutting across a corner of it, isn't running along it)
	CROWDSIM_API bool FindZoneRun(TConstArrayView<FVector> Samples, TConstArrayView<FVector> CentreLine, float Width, double MinStretch,
		double FloorTolerance, FCrowdZoneRun& OutRun);

	// Whether Point is in a zone: within half its width of its line, on its floor (within FloorTolerance cm, measured from
	// the line, which can slope up an escalator), between its ends
	// How far (cm) Point is from the strip a lane zone covers (its centre Line, Width wide), beyond its sides and ends; negative inside it. Large
	// (TNumericLimits<float>::Max) if the strip is on another floor (further than FloorToleranceCm above or below its lowest and highest point)
	// OutAlongShare (if given): where along the line the nearest point is, 0 at its first point to 1 at its last, by length
	CROWDSIM_API float ClearanceFromStrip(const FVector& Point, TConstArrayView<FVector> Line, float Width, float FloorToleranceCm, float* OutAlongShare = nullptr);

	CROWDSIM_API bool IsInZone(TConstArrayView<FVector> CentreLine, float Width, const FVector& Point, double FloorTolerance);

	// Whether a navmesh polygon (its corners, convex) is in the zone: its centre is (IsInZone), or the zone's line runs through it, as
	// the polygon of a gantry's passage that is large and reaches past it has its centre outside while the passage is all in it (the
	// middle of the line, and a quarter and three quarters along it, inside the polygon's outline, on its floor), the polygon small (no corner
	// 5 m from that point: a big open polygon the line crosses is not in the zone)
	CROWDSIM_API bool IsPolygonInZone(TConstArrayView<FVector> Corners, const FVector& Centre, TConstArrayView<FVector> CentreLine, float Width, double FloorTolerance);

	// The part of a navmesh polygon inside a zone (between its ends, within half its width of its line, on its floor): whether there is one
	// (more than a centimetre each way: a polygon only meeting the zone's side has none) and how deep it reaches into the zone, cm along the
	// line from the zone's nearer end (at most half its length). Also the thin polygon along a navmesh tile's edge that runs from inside a
	// gantry's passage far out of it, which IsPolygonInZone says is not in it. AcrossCm: how wide the whole polygon is across the zone's line
	// (the widest across a segment it overlaps): the sliver is narrower than the zone, open floor a zone is painted on far wider
	struct FPolygonInZone {
		bool bOverlaps{ false };
		double DepthCm{};
		double AcrossCm{};
	};
	// One box per segment of the line: exact for a straight zone (gantries and escalators); at a bend of a lane zone the boxes overlap and leave a gap
	CROWDSIM_API FPolygonInZone MeasurePolygonInZone(TConstArrayView<FVector> Corners, TConstArrayView<FVector> CentreLine, float Width, double FloorTolerance);

	// The part of a step from A to B inside a zone (as MeasurePolygonInZone): how far it goes along the zone's line (cm, + along, - against),
	// how long it is, and how deep it reaches. A step through the zone goes as far along its line as it walks in it, one across it little
	struct FStepInZone {
		double AlongCm{};
		double InsideCm{};
		double DepthCm{};
	};
	CROWDSIM_API FStepInZone MeasureStepInZone(TConstArrayView<FVector> CentreLine, float Width, const FVector& A, const FVector& B, double FloorTolerance);

	// How deep (cm from its nearer end) a step or polygon must reach into a zone to go through it, not graze its mouth: ThroughDepthShare of
	// its length, at most MaxGrazeCm (anything going through a zone reaches its middle)
	constexpr double ThroughDepthShare{ 0.25 };
	constexpr double MaxGrazeCm{ 50. };
	CROWDSIM_API double ThroughDepthCm(TConstArrayView<FVector> CentreLine);

	// A step goes along a zone, not across it, when it goes along its line by at least this share of what it walks in it (cos 60 degrees)
	constexpr double AlongZoneCos{ 0.5 };

	// In a zone, or in front of one of its ends (within half its width plus NearEnd, cm)
	CROWDSIM_API bool IsAtZone(TConstArrayView<FVector> CentreLine, float Width, const FVector& Point, double NearEnd, double FloorTolerance);

	// How far (cm, along the line, 2D) Point is into a zone from the end a walker going Direction (+1 along the line, -1
	// against) comes in by
	CROWDSIM_API double DepthInZone(TConstArrayView<FVector> CentreLine, const FVector& Point, int32 Direction);

	// ---- Lanes ----

	// The zone's lanes going a run's way along at least half MinStretch (cm), best (nearest the path) first. None: none go
	// its way (a one-way zone against it)
	CROWDSIM_API TArray<FCrowdLaneCrossing> LanesForRun(const FCrowdZoneRun& Run, const FZoneGraphStorage& Storage, double MinStretch);

	// The way the lane nearest Point goes there (3D, unit: up or down an escalator), how much nearer (cm) that lane is than
	// the nearest lane going the other way (a two-way zone; infinite if none does: near 0, Point is at the line between the
	// two ways), and that lane's width (cm) and index. False if the storage has no lane
	CROWDSIM_API bool NearestLaneDirection(const FZoneGraphStorage& Storage, const FVector& Point, FVector& OutDirection, double* OutMargin = nullptr,
		double* OutLaneWidth = nullptr, int32* OutLaneIndex = nullptr);

	// Which lanes are for standing on a belt (escalator etiquette): the left half (rounded up) of the lanes going each way
	// along CentreLine, left of the way they go
	CROWDSIM_API TArray<bool> StandingLanes(const FZoneGraphStorage& Storage, TConstArrayView<FVector> CentreLine);

	// The way one lane goes at the point of it nearest Point (3D, unit), and that point if OutNearest is given. False if
	// there's no such lane
	CROWDSIM_API bool LaneDirectionAt(const FZoneGraphStorage& Storage, int32 LaneIndex, const FVector& Point, FVector& OutDirection,
		FVector* OutNearest = nullptr);

	// Keeping to a lane on a belt going BeltWay: the move (flat, cm) back towards the lane's line for one OffsetFromLane from
	// it (flat): none within Band, otherwise towards it by the excess, at most Speed (cm/s) × DeltaTime, never into the band
	CROWDSIM_API FVector LaneKeepStep(const FVector& OffsetFromLane, const FVector& BeltWay, double Band, double Speed, double DeltaTime);

	// Velocity with nothing left across BeltWay (flat): one keeping to its lane on a belt doesn't drift sideways
	CROWDSIM_API FVector WithoutAcross(const FVector& Velocity, const FVector& BeltWay);

	// Which way a lane runs along its zone's line: +1 along it, -1 against; 0 if there's no such lane
	CROWDSIM_API int32 LaneWayAlong(const FZoneGraphStorage& Storage, int32 LaneIndex, TConstArrayView<FVector> CentreLine);

	// Where Point is from the end of a zone it would go in by going Direction (+1 along its line: its first point). False if
	// Point isn't on that mouth's floor (within FloorTolerance cm)
	CROWDSIM_API bool OffsetFromMouth(TConstArrayView<FVector> CentreLine, int32 Direction, const FVector& Point, double FloorTolerance,
		FCrowdMouthOffset& OutOffset);

	// Whether a zone (its line) is another way in beside the mouth HereMouth that an agent at Location goes in by along Inward
	// (the next gantry of a bank): it runs within MinAlignment (a cosine) of Inward, and its mouth that way is beside
	// HereMouth (no further along the way in, or back from it, than MaxStagger cm: not a zone ahead or behind, end to end),
	// within Reach (cm) of Location and on its floor (FloorTolerance cm). OutWay: which way along its line that is (+1 along
	// it); OutMouth: that mouth
	CROWDSIM_API bool FindBankMouth(TConstArrayView<FVector> CentreLine, const FVector& Inward, const FVector& HereMouth, const FVector& Location,
		double MinAlignment, double Reach, double MaxStagger, double FloorTolerance, int32& OutWay, FVector& OutMouth);

	// The way across the lane (its right, unit) where a crossing joins it (or leaves it, bAtExit)
	CROWDSIM_API FVector StretchRight(const FZoneGraphStorage& Storage, const FCrowdLaneCrossing& Crossing, bool bAtExit);

	// ---- Choosing a lane ----

	// What taking a crossing's lane costs an agent with this preference when Load agents are heading into it (lower is
	// better): its detour, plus its detour per agent (its own, else Tuning's) for each of them
	CROWDSIM_API double LaneCost(const FCrowdLaneCrossing& Crossing, int32 Load, const FCrowdLanePreference& Preference,
		const FCrowdLaneChoiceTuning& Tuning);

	// Sorts crossings cheapest first (LaneCost, with each lane's load from LoadOf); ties keep their order (nearest first)
	CROWDSIM_API void SortByCost(TArray<FCrowdLaneCrossing>& InOutCrossings, TFunctionRef<int32(const FCrowdLaneCrossing&)> LoadOf,
		const FCrowdLanePreference& Preference, const FCrowdLaneChoiceTuning& Tuning);

	// How long (s) an agent's claim on a lane lasts: until it should be through it, having walked WalkBefore (cm: its route up
	// to the walk to this lane), then ToLane to the lane, then the lane's Stretch, at Speed (cm/s; at least MinSpeed, so a
	// stopped agent's claim still ends)
	CROWDSIM_API double ClaimSeconds(double WalkBefore, double ToLane, double Stretch, float Speed, float MinSpeed);

	// ---- Lane stretches as path corridors ----

	// A crossing's lane stretch as an agent walks it: a portal at each stretch point (and where the Funnel has narrowed to
	// the lane), its sides the lane's edges, wider towards the zone's ends; the first portal is where the agent walks in,
	// the last where it walks out (their Locations: the walk to the lane ends there, the walk on starts there)
	CROWDSIM_API TArray<FNavCorridorPortal> StretchPortals(const FZoneGraphStorage& Storage, const FCrowdLaneCrossing& Crossing,
		const FCrowdLaneFunnel& Funnel = FCrowdLaneFunnel());

	// Adds a stretch's portals (StretchPortals) to a path corridor. Where the corridor already ends where the stretch is
	// walked into (the navmesh path to it, ending in a point), that portal is given the stretch's first one's width
	CROWDSIM_API void AppendLaneStretch(TConstArrayView<FNavCorridorPortal> Walk, FNavCorridor& InOutCorridor);

	// Adds portals to a path corridor, joined where they meet (a portal at the last one's place, in 2D, is dropped)
	CROWDSIM_API void AppendPortals(TConstArrayView<FNavCorridorPortal> Portals, FNavCorridor& InOutCorridor);

	// The room (cm along Right from Point, a lane point; Left negative) a zone (its line, its width less the wall clearance
	// each side) gives at Point; bOwnSideOnly: only its half on Point's side of the line (a two-way zone's way)
	CROWDSIM_API void ZoneRoom(TConstArrayView<FVector> CentreLine, double UsableHalfWidth, bool bOwnSideOnly, const FVector& Point,
		const FVector& Right, double& OutLeft, double& OutRight);

	// ---- Waiting beside a zone ----

	// Where an agent waits for a zone closed to it: beside the mouth it would go in by (going Direction along the line), out
	// of the way of those coming out in front of it. Setback (cm) back from the end, Aside (cm) out beyond the zone's side,
	// Side +1 the right of the way in, -1 its left
	CROWDSIM_API FVector WaitingSpot(TConstArrayView<FVector> CentreLine, float Width, int32 Direction, double Setback, double Aside, int32 Side);

	// How far (cm) Point is across the mouth of a zone it would go into going Direction: right of the way in positive
	CROWDSIM_API double AcrossMouth(TConstArrayView<FVector> CentreLine, int32 Direction, const FVector& Point);
}
