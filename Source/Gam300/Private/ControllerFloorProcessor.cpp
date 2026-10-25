// Fill out your copyright notice in the Description page of Project Settings.

#include "ControllerFloorProcessor.h"
#include "WaypointHandlerSubsystem.h"
#include "CrowdSettingsSubsystem.h"
#include "ControllerStorageFragment.h"
#include "ControllerIndexFragment.h"
#include "ControllerFloorFragment.h"
#include "CrowdAgentFragment.h"
#include "MassCommonFragments.h"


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
				if (moveFrag.DistanceToGoal == 0.f) {
					AActor* destination = waypoint->ChooseRandomWaypoint(controllerStorage.ControllerList[controllerIndex[i].Index]);
					waypoint->AddAgentToWaypoint(destination, entityHandles[i]);
					crowdFragments[i].Destination = destination->GetActorLocation();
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

		const FCrowdSettings& settings{ UCrowdSettingsSubsystem::Get(world) };

		for (int32 i{}; i < numEntities; ++i) {

			FMassMoveTargetFragment& moveFrag = moveTargets[i];

			// If no route/waypoint relocated, requestpath again
			if (moveFrag.GetCurrentAction() == EMassMovementAction::Stand) {
				if (moveFrag.DistanceToGoal == 0.f || moveFrag.DistanceToGoal == -1.f) {

					bool bPathFound{ RequestPath(*world, *navSys,
						transforms[i].GetTransform().GetLocation(), crowdFragments[i].Destination,
						radii[i].Radius, heights[i].Height, settings.WalkingSpeed * 100.f, 
						cachedPaths[i], shortPaths[i], moveTargets[i])};

					if (bPathFound)
						crowdFragments[i].bMovingToWaypoint = true;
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

	entityQuery.ForEachEntityChunk(context, [&](FMassExecutionContext& context) {

		auto controllerIndex{ context.GetMutableFragmentView<FControllerIndexFragment>() };
		auto& controllerStorage{ context.GetConstSharedFragment<FControllerStorageFragment>() };
		auto moveTargets{ context.GetMutableFragmentView<FMassMoveTargetFragment>() };
		auto entityHandles{ context.GetEntities() };
		int32 numEntities{ context.GetNumEntities() };

		for (int32 i{}; i < numEntities; ++i) {
			if (controllerIndex[i].bDone) {

				controllerIndex[i].bDone = false;
				controllerIndex[i].Index++;

				moveTargets[i].DistanceToGoal = 0.f;
				moveTargets[i].CreateNewAction(EMassMovementAction::Stand, *world);

				context.Defer().PushCommand<FMassDeferredAddCommand>([entityHandle = entityHandles[i], scriptStruct = controllerStorage.ControllerList[controllerIndex[i].Index].Fragment.GetScriptStruct()](FMassEntityManager& entityManager) {
					entityManager.RemoveFragmentFromEntity(entityHandle, FControllerFloorFragment::StaticStruct());
					entityManager.AddFragmentToEntity(entityHandle, scriptStruct);

					UE_LOG(LogTemp, Display, TEXT("[CONTROLLER LOG] Changing to fragment: %s"), *scriptStruct->GetName());
					});
				
			}
		}
		});
}
