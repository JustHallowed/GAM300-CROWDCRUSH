// What validate_layout and explain_route share: the agents a route check walks as, the check itself, and the names of zones and lifts
#include "AgentTools.h"

#include "BaseControllerProcessor.h"
#include "CrowdLaneSettings.h"
#include "CrowdLaneZone.h"
#include "CrowdLiftActor.h"
#include "CrowdPersonalityProfile.h"
#include "CrowdRouteExplanation.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "LayoutEditorSystem.h"
#include "NavigationSystem.h"
#include "SpawnerWaypoint.h"

using namespace AgentTools;

namespace {
	// The agent a route check walks as: the navmesh's agent radius (Mass agents are 40 cm) and a standing height
	constexpr float CheckAgentRadiusCm = 40.f;
	constexpr float CheckAgentHeightCm = 180.f;
	// The walking speed of a checked agent without a personality, about the agent config's default. It only weighs time against queues
	// and climbing in the agent's costs: whether a route is found doesn't depend on it
	constexpr float DefaultWalkSpeedCmPerSecond = 150.f;
}

FZoneAndLiftLabels::FZoneAndLiftLabels(UWorld& World, const ULayoutEditorSystem& Layout) {
	for (TActorIterator<ACrowdLaneZone> It(&World); It; ++It) {
		if (It->GetZoneId() != INDEX_NONE) ZoneLabelById.Add(It->GetZoneId(), GetActorLabel(Layout, *It));
	}
	for (TActorIterator<ACrowdLift> It(&World); It; ++It) {
		if (It->GetLiftId() != INDEX_NONE) LiftLabelById.Add(It->GetLiftId(), GetActorLabel(Layout, *It));
	}
}

FString FZoneAndLiftLabels::GetZoneLabel(int32 ZoneId) const {
	const FString* Label = ZoneLabelById.Find(ZoneId);
	return Label ? *Label : FString::Printf(TEXT("zone %d"), ZoneId);
}

FString FZoneAndLiftLabels::GetLiftLabel(int32 LiftId) const {
	const FString* Label = LiftLabelById.Find(LiftId);
	return Label ? *Label : FString::Printf(TEXT("lift %d"), LiftId);
}

void AgentTools::AddRouteCheckAgents(const UCrowdPersonalityProfile* Profile, TArray<FRouteCheckAgent>& Out) {
	const UCrowdLaneSettings& Settings = UCrowdLaneSettings::Get();
	if (!Profile) {
		FRouteCheckAgent& Agent = Out.AddDefaulted_GetRef();
		Agent.Label = TEXT("(no personality)");
		Agent.Preference = FCrowdRoutePreference::FromEffectiveTraits(FCrowdPersonality(), DefaultWalkSpeedCmPerSecond, 0, Settings);
		return;
	}
	const FString Name = Profile->GetDisplayName();
	auto Add = [&](bool bDisabled) {
		const FCrowdPersonality Traits = Profile->Typical(bDisabled);
		FRouteCheckAgent& Agent = Out.AddDefaulted_GetRef();
		Agent.Label = bDisabled && Profile->DisabledChance < 1.f ? Name + TEXT(" (disabled)") : Name;
		Agent.Preference = FCrowdRoutePreference::FromEffectiveTraits(Traits, Traits.GetWalkSpeed(DefaultWalkSpeedCmPerSecond, TNumericLimits<float>::Max()), 0, Settings);
	};
	if (Profile->DisabledChance < 1.f) Add(false);
	if (Profile->DisabledChance > 0.f) Add(true);
}

TArray<FRouteCheckAgent> AgentTools::GetRouteCheckAgents(const ASpawnerWaypoint& Spawner) {
	TArray<FRouteCheckAgent> Agents;
	TArray<const UCrowdPersonalityProfile*> Profiles;
	for (const FPersonalityMixEntry& Entry : Spawner.personalityMix) {
		if (Entry.Profile && Entry.Weight > 0.f) Profiles.AddUnique(Entry.Profile.Get());
	}
	if (Profiles.IsEmpty()) Profiles.Add(Spawner.personality.Get());
	for (const UCrowdPersonalityProfile* Profile : Profiles) AddRouteCheckAgents(Profile, Agents);
	return Agents;
}

bool AgentTools::ExplainRoute(UWorld& World, const FVector& Start, const FVector& End, const FRouteCheckAgent& Agent, FCrowdRouteExplanation& Out) {
	UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
	if (!Nav) return false;
	UBaseControllerProcessor::ExplainPath(World, *Nav, Start, End, CheckAgentRadiusCm, CheckAgentHeightCm, Agent.Preference, Out);
	return true;
}

FString AgentTools::DescribeRouteProblem(const FCrowdRouteExplanation& Explanation) {
	if (Explanation.bReached) return FString();
	FString Where;
	if (!Explanation.bStartOnNavmesh) Where = TEXT(" Its start isn't on the navmesh.");
	else if (!Explanation.bEndOnNavmesh) Where = TEXT(" Its goal isn't on the navmesh.");
	FString Why;
	if (Explanation.Failure == ECrowdPathFailure::LiftsNotUsed || Explanation.Failure == ECrowdPathFailure::NoPathToLobby) {
		Why = CrowdPathFailure::Describe(Explanation.Failure);
	} else if (Explanation.bReachedWithoutBlockedZones) {
		Why = TEXT("Its only way goes through a kind of zone it never uses (a disabled agent: standard gantries, escalators): give it an accessible gantry or a working lift.");
	} else if (Explanation.bReachedIgnoringZoneRules) {
		Why = TEXT("Its only way goes against a mandatory one-way flow, or through a zone it may not take: check the zones' flows and directions.");
	} else {
		Why = TEXT("The navmesh doesn't connect the two (walled off, a gap under 0.9 m, a slope over the max slope, or a missing floor).");
	}
	return Why + Where;
}
