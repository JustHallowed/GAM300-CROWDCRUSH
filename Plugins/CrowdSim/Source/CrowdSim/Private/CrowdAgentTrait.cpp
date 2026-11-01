#include "CrowdAgentTrait.h"
#include "CrowdAgentFragment.h"
#include "Mass/EntityFragments.h"
//#include "Mass/EntityElementTypes.h"

void UCrowdAgentTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const {
	BuildContext.AddFragment<FCrowdAgentFragment>();
	BuildContext.AddFragment<FTransformFragment>();
}