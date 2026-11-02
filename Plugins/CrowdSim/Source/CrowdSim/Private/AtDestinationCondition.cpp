#include "AtDestinationCondition.h"
#include "CrowdAgentFragment.h"
#include "MassCommonFragments.h"
#include "MassStateTreeDependency.h"
#include "StateTreeLinker.h"

bool FAtDestinationCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(TransformHandle);
	Linker.LinkExternalData(AgentRadiusHandle);
	return true;
}

void FAtDestinationCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadOnly<FCrowdAgentFragment>();
	Builder.AddReadOnly<FTransformFragment>();
	Builder.AddReadOnly<FAgentRadiusFragment>();
}

bool FAtDestinationCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	const FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	const FTransformFragment& Transform{ Context.GetExternalData(TransformHandle) };
	const FAgentRadiusFragment& AgentRadius{ Context.GetExternalData(AgentRadiusHandle) };

	const FVector Location{ Transform.GetTransform().GetLocation() }, Destination{ Crowd.Destination };

	const float HorizontalDistance{ static_cast<float>(FVector::Dist2D(Location, Destination)) }, 
		VerticalDistance{ static_cast<float>(FMath::Abs(Location.Z - Destination.Z)) };

	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	return HorizontalDistance <= AgentRadius.Radius && VerticalDistance <= Data.SameFloorHeight;
}