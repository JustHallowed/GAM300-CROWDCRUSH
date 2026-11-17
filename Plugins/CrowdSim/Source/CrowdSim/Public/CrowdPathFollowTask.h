#pragma once

#include "CoreMinimal.h"
#include "Tasks/MassNavMeshPathfollowTask.h"
#include "CrowdPathFollowTask.generated.h"

/**
 * The engine's NavMesh Path Follow (same inputs, e.g. a wander point from Find Reachable Point), keeping out of lane-only
 * zones (CrowdZoneFlow::IsLaneOnly: gantries and other one-way or alternating zones, zones with a Max inside, escalators):
 * its path goes round them (UCrowdZoneSubsystem::KeepOutOfZones). With no way round it stands and succeeds (it doesn't
 * fail: a wander that failed straight back into itself would loop every frame). The engine's task ignores zones, so
 * wandering agents walked through gantries against their flow (2026-11-17). ST_Crowd's Wander uses it.
 */
USTRUCT(meta = (DisplayName = "Crowd Path Follow (keeps out of lane-only zones)"))
struct CROWDSIM_API FCrowdPathFollowTask : public FMassNavMeshPathFollowTask {
	GENERATED_BODY()

protected:
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	// The engine task's fragments (through Link) and the zone subsystem, which it reads
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;
};
