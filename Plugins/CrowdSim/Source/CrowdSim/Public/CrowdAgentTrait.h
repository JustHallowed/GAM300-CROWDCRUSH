#pragma once

#include "CoreMinimal.h"
#include "MassEntityTraitBase.h"
#include "MassEntityTemplateRegistry.h"
#include "CrowdAgentTrait.generated.h"

UCLASS()
class GAM300_API UCrowdAgentTrait : public UMassEntityTraitBase {
	GENERATED_BODY()
	
public:
	virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
};
