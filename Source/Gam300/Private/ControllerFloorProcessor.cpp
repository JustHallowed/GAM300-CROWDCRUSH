// Fill out your copyright notice in the Description page of Project Settings.

#include "ControllerFloorProcessor.h"
#include "BaseWaypoint.h"
#include "WaypointHandlerSubsystem.h"
#include "CrowdSettingsSubsystem.h"
#include "ControllerStorageFragment.h"
#include "ControllerIndexFragment.h"
#include "ControllerFloorFragment.h"
#include "CrowdAgentFragment.h"
#include "MassCommonFragments.h"

namespace ControllerFloorStep {
	// Seconds between path requests to a target no path was found to
	constexpr float PathRetryDelay{ 0.5f };

	// An agent this close in height to its target (and within its radius sideways) is at it, not on a floor above or below, in cm
	constexpr double SameFloorHeight{ 100.0 };
}

UControllerFloorProcessor::UControllerFloorProcessor() {
}

void UControllerFloorProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& entityManager) {
	Super::ConfigureQueries(entityManager);

	entityQuery.AddRequirement<FControllerFloorFragment>(EMassFragmentAccess::ReadWrite);
}

void UControllerFloorProcessor::Execute(FMassEntityManager& entityManager, FMassExecutionContext& context) {
	UWorld* world{ context.GetWorld() };
	UNavigationSystemV1* navSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(world) };
	if (!world || !navSys) return;

	// Send agents to waypoints moved since last frame (see MovedWaypoint)
	if (UWaypointHandlerSubsystem* waypoints{ world->GetSubsystem<UWaypointHandlerSubsystem>() }) {
		waypoints->UpdateAgentsOfMovedWaypoints(entityManager);
	}

	RegisterStationaryAgents(entityManager, context, world, navSys);
	UpdateAllAgents(entityManager, context, world, navSys);
	DeregisterFinishedAgents(entityManager, context, world, navSys);
}

void UControllerFloorProcessor::RegisterStationaryAgents(FMassEntityManager& entityManager, FMassExecutionContext& context, UWorld* world, UNavigationSystemV1* navSys) {

	UWaypointHandlerSubsystem* waypoint = GetWorld()->GetSubsystem<UWaypointHandlerSubsystem>();
	entityQuery.ForEachEntityChunk(context, [&](FMassExecutionContext& context) {

		auto moveTargets{ context.GetMutableFragmentView<FMassMoveTargetFragment>() };
		auto controllerIndex{ context.GetMutableFragmentView<FControllerIndexFragment>() };
		auto& controllerStorage{ context.GetConstSharedFragment<FControllerStorageFragment>() };
		auto crowdFragments{ context.GetMutableFragmentView<FCrowdAgentFragment>() };
		auto entityHandles{ context.GetEntities() };
		int32 numEntities{ context.GetNumEntities() };

		for (int32 i{}; i < numEntities; ++i) {
			FMassMoveTargetFragment& moveFrag = moveTargets[i];

			if (moveFrag.GetCurrentAction() == EMassMovementAction::Stand) {
				if (moveFrag.DistanceToGoal == 0.f && !crowdFragments[i].TargetWaypoint.IsValid()) {	//Check waypoint once
					AActor* destination = waypoint->ChooseRandomWaypoint(controllerStorage.ControllerList[controllerIndex[i].Index]);
					// The target doesn't exist (deleted, or not placed yet): wait without one, and look again next frame
					if (!destination) continue;

					crowdFragments[i].TargetWaypoint = destination; //set agent target waypoint
					waypoint->AddAgentToWaypoint(destination, entityHandles[i]);	//register agent to waypoint
					// Where it settled, not where it is mid-drag: MovedWaypoint updates the agents once it's let go
					// (Only ABaseWaypoints register, so every target is one)
					const ABaseWaypoint* targetWaypoint{ CastChecked<ABaseWaypoint>(destination) };
					crowdFragments[i].Destination = targetWaypoint->GetSettledLocation();	//Target location, use for path and arrival check
				} 
			}
		}
		});
}

void UControllerFloorProcessor::UpdateAllAgents(FMassEntityManager& entityManager, FMassExecutionContext& context, UWorld* world, UNavigationSystemV1* navSys) {
	entityQuery.ForEachEntityChunk(context, [&](FMassExecutionContext& context) {

		auto radii{ context.GetFragmentView<FAgentRadiusFragment>() };
		auto heights{ context.GetFragmentView<FAgentHeightFragment>() };
		auto moveTargets{ context.GetMutableFragmentView<FMassMoveTargetFragment>() };
		auto cachedPaths{ context.GetMutableFragmentView<FMassNavMeshCachedPathFragment>() };
		auto shortPaths{ context.GetMutableFragmentView<FMassNavMeshShortPathFragment>() };
		auto controllerIndex{ context.GetMutableFragmentView<FControllerIndexFragment>() };
		auto crowdFragments{ context.GetMutableFragmentView<FCrowdAgentFragment>() };
		auto transforms{ context.GetFragmentView<FTransformFragment>() };
		auto& controllerStorage{ context.GetConstSharedFragment<FControllerStorageFragment>() };
		auto entityHandles{ context.GetEntities() };
		int32 numEntities{ context.GetNumEntities() };
		const float deltaTime{ context.GetDeltaTimeSeconds() };

		const FCrowdSettings& settings{ UCrowdSettingsSubsystem::Get(world) };

		for (int32 i{}; i < numEntities; ++i) {

			FMassMoveTargetFragment& moveFrag = moveTargets[i];
			FCrowdAgentFragment& crowd{ crowdFragments[i] };

			// If no route/waypoint relocated, requestpath again
			if (moveFrag.GetCurrentAction() == EMassMovementAction::Stand) {
				if (moveFrag.DistanceToGoal == 0.f || moveFrag.DistanceToGoal == -1.f) {
					// No target if it doesn't exist: wait, RegisterStationaryAgents looks for it again
					if (!crowd.TargetWaypoint.IsValid()) continue;

					// Already reach destination
					const FVector location{ transforms[i].GetTransform().GetLocation() };
					if (FVector::Dist2D(location, crowd.Destination) <= radii[i].Radius && 
						FMath::Abs(location.Z - crowd.Destination.Z) <= ControllerFloorStep::SameFloorHeight) {
						controllerIndex[i].bDone = true;
						continue;
					}

					// Unreachable target ask again later, not every frame
					if (crowd.PathRetryTimeLeft > 0.f) {
						crowd.PathRetryTimeLeft -= deltaTime;
						continue;
					}

					bool bPathFound{ RequestPath(*world, *navSys,
						location, crowd.Destination, radii[i].Radius, heights[i].Height, 150.f,
/* from junbo new
						transforms[i].GetTransform().GetLocation(), crowdFragments[i].Destination,
						radii[i].Radius, heights[i].Height, settings.WalkingSpeed * 100.f, 
						*/
						cachedPaths[i], shortPaths[i], moveTargets[i])};

					if (bPathFound)
						crowd.bMovingToWaypoint = true;
					else
						crowd.PathRetryTimeLeft = ControllerFloorStep::PathRetryDelay;
					continue;
				}
			}

			// Else, do normal pathfinding algorithm
			if (crowdFragments[i].bMovingToWaypoint) {
				if (!shortPaths[i].IsDone()) continue;

				if (shortPaths[i].bPartialResult) {
					ContinuePath(radii[i].Radius, cachedPaths[i], shortPaths[i]);
					continue;
				}

				// It's done moving, mark this fragment for deletion
				controllerIndex[i].bDone = true;
			}
			

		}
		});

}

void UControllerFloorProcessor::DeregisterFinishedAgents(FMassEntityManager& entityManager, FMassExecutionContext& context, UWorld* world, UNavigationSystemV1*) {

	UWaypointHandlerSubsystem* waypoints{ world->GetSubsystem<UWaypointHandlerSubsystem>() };
	entityQuery.ForEachEntityChunk(context, [&](FMassExecutionContext& context) {

		auto controllerIndex{ context.GetMutableFragmentView<FControllerIndexFragment>() };
		auto moveTargets{ context.GetMutableFragmentView<FMassMoveTargetFragment>() };
		auto crowdFragments{ context.GetMutableFragmentView<FCrowdAgentFragment>() };
		auto transforms{ context.GetFragmentView<FTransformFragment>() };
		auto& controllerStorage{ context.GetConstSharedFragment<FControllerStorageFragment>() };
		auto moveTargets{ context.GetMutableFragmentView<FMassMoveTargetFragment>() };
		auto entityHandles{ context.GetEntities() };
		int32 numEntities{ context.GetNumEntities() };

		for (int32 i{}; i < numEntities; ++i) {
			if (controllerIndex[i].bDone) {

				controllerIndex[i].bDone = false;
				controllerIndex[i].Index++;

				//Clear finish step state
				FCrowdAgentFragment& crowd{ crowdFragments[i] };
				crowd.bMovingToWaypoint = false;
				crowd.PathRetryTimeLeft = 0.f;
				
				//Tell old waypoint agent has left
				AActor* reached{ crowd.TargetWaypoint.Get() };
				if (reached && waypoints) {
					waypoints->RemoveAgentFromWaypoint(reached, entityHandles[i]);
				}
				crowd.TargetWaypoint.Reset();

				// Past the last step (a list that doesn't end with End): the agent is finished
				if (!controllerStorage.ControllerList.IsValidIndex(controllerIndex[i].Index)) {
					context.Defer().DestroyEntity(entityHandles[i]);
					continue;
				}

				//Look up the next step
				const FControllerEntry& nextEntry{ controllerStorage.ControllerList[controllerIndex[i].Index] };
				const UScriptStruct* nextStep{ nextEntry.Fragment.GetScriptStruct() };
				
				if (nextEntry.IsStep<FControllerFloorFragment>()) {
					// Another Floor step: keep the fragment (Mass runs deferred Adds before Removes, so removing and adding
					// it again would leave the agent without it) and stand still, which makes RegisterStationaryAgents pick the next target
					FMassMoveTargetFragment& moveFrag{ moveTargets[i] };
					moveFrag.Center = transforms[i].GetTransform().GetLocation();
					moveFrag.DistanceToGoal = 0.f;
					moveFrag.CreateNewAction(EMassMovementAction::Stand, *world);
					continue;
				}

				context.Defer().RemoveFragment<FControllerFloorFragment>(entityHandles[i]);
				context.Defer().PushCommand<FMassDeferredAddCommand>([entityHandle = entityHandles[i], scriptStruct = nextStep](FMassEntityManager& entityManager) {
				/* newly added from junbo
					moveTargets[i].DistanceToGoal = 0.f;
				moveTargets[i].CreateNewAction(EMassMovementAction::Stand, *world);

				context.Defer().PushCommand<FMassDeferredAddCommand>([entityHandle = entityHandles[i], scriptStruct = controllerStorage.ControllerList[controllerIndex[i].Index].Fragment.GetScriptStruct()](FMassEntityManager& entityManager) {
					entityManager.RemoveFragmentFromEntity(entityHandle, FControllerFloorFragment::StaticStruct());
					*/
					entityManager.AddFragmentToEntity(entityHandle, scriptStruct);

					UE_LOG(LogTemp, Display, TEXT("[CONTROLLER LOG] Changing to fragment: %s"), *scriptStruct->GetName());
					});
				
			}
		}
		});
}
