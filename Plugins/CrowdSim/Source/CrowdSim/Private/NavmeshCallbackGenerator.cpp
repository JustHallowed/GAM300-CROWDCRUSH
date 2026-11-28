// Fill out your copyright notice in the Description page of Project Settings.


#include "NavmeshCallbackGenerator.h"
#include "MassEntitySubsystem.h"
#include "MassNavigationFragments.h"
#include "MassExecutionContext.h"
#include "NavRefinementSubsystem.h"
#include "NavigationSystem.h"

// Sets default values
ANavmeshCallbackGenerator::ANavmeshCallbackGenerator()
{
 	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = false;

}

// Called when the game starts or when spawned
void ANavmeshCallbackGenerator::BeginPlay()
{
	Super::BeginPlay();
	// No longer listens: UWaypointHandlerSubsystem re-plans walking agents after a navmesh rebuild (GetNavVersion, read by
	// FWalkToDestinationTask in ST_Crowd). Setting every agent to Stand here as well froze the crowd on each rebuild, and
	// queried Mass from a delegate that can fire while Mass is processing. Kept so levels that place it (Prototype2) still load
	/*
	UNavigationSystemV1* navSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (navSys)
		navSys->OnNavigationGenerationFinishedDelegate.AddDynamic(this, &ANavmeshCallbackGenerator::NavmeshGenerationCallback);
	*/
}

void ANavmeshCallbackGenerator::NavmeshGenerationCallback(ANavigationData*) {

	UWorld* world{ GetWorld() };
	
	UMassEntitySubsystem* entitySubsystem{ GetWorld()->GetSubsystem<UMassEntitySubsystem>() };
	FMassEntityManager& entityManager{ entitySubsystem->GetMutableEntityManager() };

	FMassEntityQuery query{ entityManager.AsShared() };
	query.AddRequirement<FMassMoveTargetFragment>(EMassFragmentAccess::ReadWrite);

	FMassExecutionContext context{ entityManager };
	query.ForEachEntityChunk(context, [&](FMassExecutionContext& ctx) {
		auto moveTargets{ ctx.GetMutableFragmentView<FMassMoveTargetFragment>() };
		for (FMassMoveTargetFragment& target : moveTargets) {
			target.DistanceToGoal = -1.f;
			target.CreateNewAction(EMassMovementAction::Stand, *world);
		}

		});

	UE_LOG(LogTemp, Display, TEXT("[NAVMESH LOG] Navmesh updated, all previous movetargets invalidated!"));
}