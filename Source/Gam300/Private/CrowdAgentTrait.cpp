#include "CrowdAgentTrait.h"
#include "CrowdAgentFragment.h"

void UCrowdAgentTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const {
	BuildContext.RequireFragment<FCrowdAgentFragment>();
}