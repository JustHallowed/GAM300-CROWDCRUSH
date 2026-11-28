#pragma once

#include "CoreMinimal.h"
#include "CrowdDensityField.h"
#include "CrowdLaneTuning.h"
#include "CrowdRouteChoice.h"
#include "CrowdRoutePreference.h"
#include "CrowdZoneCostSnapshot.h"
#include "NavMesh/RecastQueryFilter.h"

class ANavigationData;

/**
 * A navmesh query filter that makes one agent's path the one that costs it least (smart pathing): what Detour asks about each
 * step it considers (getVirtualCost) is answered in what the step is worth to this agent (CrowdRouteChoice: its time, its effort
 * climbing, the crowd in a lane, and once where a queue forms, the wait), with the weights of its personality. The unit is
 * centimetres of walking on the flat at its pace: with every weight 1, nothing in the way and no climb, it's the navmesh's own cost.
 *
 * It knows nothing of gantries or escalators: a polygon in a zone (FCrowdZoneCostSnapshot) has the zone's belt, lane load and
 * gate queue under it, one outside has none. A path goes through a zone if that costs the agent less than another way, and not
 * otherwise; the lanes of a zone a path happens to run along are planned afterwards as ever (UCrowdZoneSubsystem::BuildRoute).
 * What a zone costs this agent as a whole (the pass: walking a belt or standing on it, the wait at its way in) is worked out
 * once when the filter is made, then each step only scales it. Each zone is misjudged by the agent a little, by its own factor
 * (FCrowdRoutePreference::PerceptionNoise).
 *
 * It sees only what is near it (Origin, FCrowdRouteChoiceTuning::VisionReachCm): a queue or crowd far away counts as not there.
 *
 * Per step: a lookup of the polygon's zone (one short lock; found once per polygon and kept) and a few multiplications; no claims
 * or gates are read.
 */
class FCrowdAgentCostFilter : public FRecastQueryFilter {
public:
	// OwnZones: the zones the agent already heads into (its last route's claims): it isn't its own queue there
	FCrowdAgentCostFilter(const FRecastQueryFilter& Default, TSharedRef<const FCrowdZoneCostSnapshot> InSnapshot, TSharedPtr<const FCrowdDensityField> InDensity,
		const FCrowdRoutePreference& InPreference,
		const FCrowdRouteChoiceTuning& InTuning, TConstArrayView<int32> OwnZones, const FVector& InOrigin);

	// Queries take copies of their filter
	virtual INavigationQueryFilterInterface* CreateCopy() const override { return new FCrowdAgentCostFilter(*this); }

	// The navigation data's default filter with this agent's costs; the default filter itself if it isn't a navmesh's
	static FSharedConstNavQueryFilter Make(const ANavigationData& NavData, TSharedRef<const FCrowdZoneCostSnapshot> Snapshot, TSharedPtr<const FCrowdDensityField> Density,
		const FCrowdRoutePreference& Preference, const FCrowdRouteChoiceTuning& Tuning, TConstArrayView<int32> OwnZones, const FVector& Origin);

protected:
	virtual dtReal getVirtualCost(const dtReal* pa, const dtReal* pb, const dtPolyRef PrevRef, const dtMeshTile* PrevTile, const dtPoly* PrevPoly,
		const dtPolyRef CurRef, const dtMeshTile* CurTile, const dtPoly* CurPoly, const dtPolyRef NextRef, const dtMeshTile* NextTile,
		const dtPoly* NextPoly) const override;

private:
	// What one zone is to this agent, worked out when the filter is made
	struct FZoneJudgement {
		// Its misjudging of the zone: every cost in it times this (near 1)
		double Noise{ 1. };
		// The agent stands in the zone (where it plans from) and how far along its line it is (cm from the start): it may back out
		// against the flow a little (ZoneBackOutCm), not walk through it
		bool bOriginInside{ false };
		double OriginAlong{};
		// Per way (0 along the zone's line, 1 against it): what getting through it is to this agent as a whole
		CrowdRouteChoice::FWayJudgement Ways[2];
	};

	// What a lift's link costs this agent going through it (cm of walking at its pace), up from the lower stop and down from the upper one, for
	// each link of the snapshot
	struct FLiftCost {
		double Of(CrowdLift::ELiftDirection Direction) const { return Cm[int32(Direction)]; }
		void Set(CrowdLift::ELiftDirection Direction, double Value) { Cm[int32(Direction)] = Value; }

	private:
		double Cm[2]{};
	};

	// Whether Poly (a link) is a lift's, and what it costs the agent to go from the point Start along it; false if it is not a lift's link
	bool LiftLinkCost(const dtReal* Start, const dtMeshTile* Tile, const dtPoly* Poly, double& OutCm) const;

	// The index in the snapshot's Zones of the zone a polygon is in (a polygon is in one if its centre is), INDEX_NONE for none
	int32 ZoneOf(dtPolyRef Ref, const dtMeshTile* Tile, const dtPoly* Poly) const;

	TSharedRef<const FCrowdZoneCostSnapshot> Snapshot;
	// How crowded the open floor is (null: no crowd known)
	TSharedPtr<const FCrowdDensityField> Density;
	FCrowdRoutePreference Preference;
	FCrowdRouteChoiceTuning Tuning;
	// Where the agent plans from: what it sees is what is near this (FCrowdRouteChoiceTuning::VisionReachCm)
	FVector Origin;
	TArray<FZoneJudgement> Judged;
	// Whether routes go by lifts (Crowd Lanes → Lift): off, a lift's link is no way at all
	bool bLiftsUsable{ false };
	TArray<FLiftCost> LiftCosts;
	// The least a centimetre of any step costs (the search's heuristic scale): a lift's link, which skips its distance, costs at least that much
	// for its length, or the search's guess of what is left could be more than what is
	double LeastCostPerCm{ 0. };
};
