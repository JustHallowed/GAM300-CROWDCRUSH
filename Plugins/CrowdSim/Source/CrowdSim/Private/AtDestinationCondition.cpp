#include "AtDestinationCondition.h"
#include "CrowdAgentFragment.h"
#include "BaseWaypoint.h"
#include "WaypointHandlerSubsystem.h"
#include "MassCommonFragments.h"
#include "MassStateTreeDependency.h"
#include "StateTreeLinker.h"

bool FAtDestinationCondition::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	Linker.LinkExternalData(TransformHandle);
	return true;
}

void FAtDestinationCondition::GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const {
	Builder.AddReadOnly<FCrowdAgentFragment>();
	Builder.AddReadOnly<FTransformFragment>();
}

bool FAtDestinationCondition::TestCondition(FStateTreeExecutionContext& Context) const {
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	auto& Transform{ Context.GetExternalData(TransformHandle).GetTransform() };

	if (!Crowd.TargetWaypoint.IsValid()) return false;
	ABaseWaypoint* TargetWaypoint{ Cast<ABaseWaypoint>(Crowd.TargetWaypoint.Get()) };
	return TargetWaypoint && (Crowd.bArrivedInCrowd || TargetWaypoint->IsWithin(Transform.GetLocation(), Crowd.Destination));

	//return Crowd.TargetWaypoint.IsValid() && (Crowd.bArrivedInCrowd && IsWithin(Transform.GetLocation(), Context.GetInstanceData(*this).SameFloorHeight));
	//return Context.GetExternalData(CrowdHandle).IsAtDestination(Context.GetExternalData(TransformHandle).GetTransform().GetLocation());
}
