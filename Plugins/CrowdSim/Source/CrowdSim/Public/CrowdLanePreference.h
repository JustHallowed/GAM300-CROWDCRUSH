#pragma once

#include "CoreMinimal.h"
#include "CrowdZoneTypes.h"
#include "CrowdZoneTypes.h"

struct FCrowdPersonality;
struct FCrowdFlowTuning;
struct FCrowdBeltTuning;

/**
 * How one agent goes through lane zones (hybrid navigation): among the lanes going its way, the nearest one or one further
 * from its path that fewer agents are heading into; whether it goes against a zone's flow; and whether it walks or stands on
 * escalators. Carried by FCrowdRouteAgent;
 * Walk To Destination makes it with FromPersonality. Phase 4 (personality-driven queueing) adds its fields here: how long
 * an agent waits, whether it cuts in.
 */
struct CROWDSIM_API FCrowdLanePreference {
	// How much further (cm, joining plus leaving) it goes to have one agent fewer in its lane; 0: always the nearest lane.
	// Negative (the default): the settings' DetourPerAgent (FCrowdLaneChoiceTuning), resolved by DetourOr where lanes are
	// costed (CrowdLaneRouting::LaneCost). Phase 4: an impatient agent sets its own, moving to the emptiest lane
	float DetourPerAgent{ -1.f };

	// How much further (cm) it walks round a one-way or alternating zone rather than go against its flow, where the zone
	// allows that (FCrowdZoneSettings::bFlowMandatory off). With no way round it goes against it rather than wait.
	// Negative: never goes against a flow (goes round, or waits). CrowdZoneFlow::ShouldGoAgainstFlow decides
	float AgainstFlowDetour{ -1.f };

	// Whether it walks on belts (escalators, travelators: their walking lanes) rather than standing on their left
	// (FCrowdBeltTuning::WalksOnBelts, from its Pace and Patience). Lane choice prefers its side's lanes
	// (FCrowdBeltTuning::EtiquetteLoad); on the belt, StandsOnBelt
	bool bWalksOnBelts{ false };

	// Whether it stands still on a belt, letting it carry it: only on the lane its route took there (bOnRouteLane), going
	// the belt's way (one going against it, or crossing it, walks as usual) and not yet at its end (bAtEnd: within
	// FCrowdBeltTuning::StepOffDistance, it walks off), and then on a standing lane, or wherever it is if it isn't one to
	// walk on belts
	bool StandsOnBelt(bool bOnRouteLane, bool bStandingLane, bool bGoingItsWay, bool bAtEnd) const {
		return bOnRouteLane && bGoingItsWay && !bAtEnd && (bStandingLane || !bWalksOnBelts);
	}

	// The kinds of zone it never goes through (FCrowdPersonality::BlockedZones): they are closed to its routes, and it queues only at
	// gates it may use
	ECrowdZoneKind BlockedZones{ ECrowdZoneKind::None };

	// Whether it ever goes against a zone's flow
	bool MayGoAgainstFlow() const { return AgainstFlowDetour >= 0.f; }

	// Its detour per agent: its own if it has one, else SettingsDetour (the settings' DetourPerAgent)
	float DetourOr(float SettingsDetour) const { return DetourPerAgent >= 0.f ? DetourPerAgent : SettingsDetour; }

	// The usual preference (the settings' lane choice; never against a flow)
	static FCrowdLanePreference Default() { return FCrowdLanePreference(); }

	// An agent's preference from its personality: Defiance 0 never goes against a flow; above, the higher, the shorter a
	// way round it takes instead (Flow's MaxAgainstFlowDetour at the least defiant, none at 1). Pace and Patience: whether
	// it walks on belts (Belts' WalksOnBelts)
	static FCrowdLanePreference FromPersonality(const FCrowdPersonality& Personality, const FCrowdFlowTuning& Flow, const FCrowdBeltTuning& Belts);
};
