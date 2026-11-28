#pragma once
#include "CoreMinimal.h"
#include "MassStateTreeTypes.h"
#include "StateTreeExecutionContext.h"
#include "Mass/EntityHandle.h"
#include "CrowdPersonality.h"
#include "CrowdMovementTask.generated.h"

class UMassSignalSubsystem;
struct FCrowdAgentFragment;
struct FTransformFragment;
struct FAgentRadiusFragment;
struct FAgentHeightFragment;
struct FMassMoveTargetFragment;
struct FMassMovementParameters;
struct FMassNavMeshCachedPathFragment;
struct FMassNavMeshShortPathFragment;

/**
 * What the StateTree tasks that move a crowd agent about (Walk To Destination, Queue At Gate, Dwell) have in common: the nine pieces of the agent they read and
 * write (its personality, position, size, move target, movement parameters, path and the signal subsystem), linked and declared as dependencies in one place,
 * and the few things they all do with them: stand, ask to be woken, say how fast the agent walks, and walk to a spot on a plain navmesh path. A task that moves
 * agents derives from this and adds only what is its own (a further handle, its dependencies on subsystems, its instance data).
 *
 * Declares no property of its own, so the saved StateTree sees no change.
 */
USTRUCT()
struct CROWDSIM_API FCrowdMovementTask : public FMassStateTreeTaskBase {
	GENERATED_BODY()

	virtual bool Link(FStateTreeLinker& Linker) override;
	virtual void GetDependencies(UE::MassBehavior::FStateTreeDependencyBuilder& Builder) const override;

	TStateTreeExternalDataHandle<FCrowdAgentFragment> CrowdHandle;
	TStateTreeExternalDataHandle<FTransformFragment> TransformHandle;
	TStateTreeExternalDataHandle<FAgentRadiusFragment> AgentRadiusHandle;
	TStateTreeExternalDataHandle<FAgentHeightFragment> AgentHeightHandle;
	TStateTreeExternalDataHandle<FMassMoveTargetFragment> MoveTargetHandle;
	TStateTreeExternalDataHandle<FMassMovementParameters> MovementParamsHandle;
	TStateTreeExternalDataHandle<FMassNavMeshCachedPathFragment> CachedPathHandle;
	TStateTreeExternalDataHandle<FMassNavMeshShortPathFragment> ShortPathHandle;
	TStateTreeExternalDataHandle<UMassSignalSubsystem> SignalsHandle;

protected:
	// The agent this StateTree runs for
	static FMassEntityHandle GetEntity(const FStateTreeExecutionContext& Context);

	// Stands the agent where it is
	void Stand(FStateTreeExecutionContext& Context) const;

	// Wakes its StateTree after Seconds (a Mass StateTree only ticks when signalled)
	void WakeIn(FStateTreeExecutionContext& Context, float Seconds) const;

	// Whether the agent is in a hurry on this step (CrowdHurry)
	bool IsHurried(FStateTreeExecutionContext& Context) const;

	// The personality it walks with now: its own, shifted if it is hurried (briefer, less patient). Read this, not Crowd.Personality, for how it walks, queues and
	// chooses a route
	FCrowdPersonality GetTraits(FStateTreeExecutionContext& Context) const;

	// Its own walking speed (cm/s): its personality's, or the movement default (faster if it is hurried). Not its move target's, which is 0 while it stands on a belt and a queue's step-up
	// speed after Queue At Gate
	float GetWalkSpeed(FStateTreeExecutionContext& Context) const;

	// Walks it from where it is to Spot at Speed on a plain navmesh path (no lanes: nobody is taken along a zone to a place that isn't along one); bKeepOutOfZones:
	// the path also goes round every lane-only zone, or there is none. If there is no path it stands where it is. True if it is walking
	bool WalkTo(FStateTreeExecutionContext& Context, const FVector& Spot, float Speed, bool bKeepOutOfZones) const;
};
