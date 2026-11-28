#include "CrowdAgentTrait.h"
#include "CrowdAgentFragment.h"
#include "CrowdGroundFragment.h"
#include "Mass/EntityFragments.h"
#include "MassCommonFragments.h"
#include "MassNavigationFragments.h"
//#include "Mass/EntityElementTypes.h"

void UCrowdAgentTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const {
	BuildContext.AddFragment<FCrowdAgentFragment>();
	BuildContext.AddFragment<FTransformFragment>();
	// Kept on the navmesh by UCrowdGroundProcessor
	BuildContext.AddFragment<FCrowdGroundFragment>();
	// Mass avoidance's view of this agent for the others: a circle that CrowdAvoidance::ApplyPersonalSpace sizes by its personal space
	// (the default body, the agent radius, until then)
	BuildContext.AddFragment_GetRef<FMassAvoidanceColliderFragment>() = FMassAvoidanceColliderFragment(FMassCircleCollider{ FAgentRadiusFragment().Radius });
}