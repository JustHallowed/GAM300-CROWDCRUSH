#include "CrowdAgentTrait.h"
#include "CrowdAgentFragment.h"
#include "CrowdGroundFragment.h"
#include "Mass/EntityFragments.h"
//#include "Mass/EntityElementTypes.h"

void UCrowdAgentTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const {
	BuildContext.AddFragment<FCrowdAgentFragment>();
	BuildContext.AddFragment<FTransformFragment>();
	// Kept on the navmesh by UCrowdGroundProcessor
	BuildContext.AddFragment<FCrowdGroundFragment>();
}