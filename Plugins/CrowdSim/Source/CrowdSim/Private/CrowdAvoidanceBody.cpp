#include "CrowdAvoidanceBody.h"

#include "CrowdPersonality.h"
#include "CrowdSettingsSubsystem.h"
#include "MassCommonFragments.h"
#include "MassEntityView.h"
#include "MassNavigationFragments.h"

void CrowdAvoidance::ApplyPersonalSpace(FMassEntityView& Agent, const FCrowdPersonality& Personality, const UWorld& World) {
	FMassAvoidanceColliderFragment* Collider{ Agent.GetFragmentDataPtr<FMassAvoidanceColliderFragment>() };
	if (!Collider) return;
	const UCrowdSettingsSubsystem* Settings{ World.GetSubsystem<UCrowdSettingsSubsystem>() };
	const float DefaultBodyRadius{ (Settings ? Settings->GetSettings() : FCrowdSettings()).PersonalSpace * 100.f };
	const FAgentRadiusFragment* AgentRadius{ Agent.GetFragmentDataPtr<FAgentRadiusFragment>() };
	const float BaseRadius{ AgentRadius ? AgentRadius->Radius : FAgentRadiusFragment().Radius };
	const float Scale{ DefaultBodyRadius > 0.f ? FMath::Clamp(Personality.GetPersonalSpace(DefaultBodyRadius) / DefaultBodyRadius, MinBodyScale, MaxBodyScale) : 1.f };
	*Collider = FMassAvoidanceColliderFragment(FMassCircleCollider{ BaseRadius * Scale });
}
