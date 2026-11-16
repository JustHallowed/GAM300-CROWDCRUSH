// Fill out your copyright notice in the Description page of Project Settings.

#include "MassEntitySubsystem.h"    // UMassEntitySubsystem
#include "MassEntityManager.h"      // FMassEntityManager
#include "MassCommonFragments.h"    // FTransformFragment
#include "NavigationSystem.h"       // UNavigationSystemV1, FNavigationSystem, FNavLocation
#include "CrowdAgentFragment.h"
#include "QueueWaypoint.h"

AQueueWaypoint::AQueueWaypoint()
{
	PrimaryActorTick.bCanEverTick = true;

	// After Mass's processing phases: creating entities while Mass processes asserts (crashed the .exe). Same as ADensityHeatmap.
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	// Movable so the gizmo can move the spawner while playing
	USceneComponent* root{ CreateDefaultSubobject<USceneComponent>(TEXT("Root")) };
	root->SetMobility(EComponentMobility::Movable);
	SetRootComponent(root);
}

// Registers in UWaypointHandlerSubsystem through ABaseWaypoint
void AQueueWaypoint::BeginPlay()
{
	Super::BeginPlay();
}

void AQueueWaypoint::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);
}

void AQueueWaypoint::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	const float QueueArrivalTolerance{ 10.f };
	const FVector QueueNavExtent{ 100.f, 100.f, 300.f };

	QueueCooldown = FMath::Max(QueueCooldown - DeltaTime, 0.f);
	if (AgentQueue.IsEmpty()) return;

	UMassEntitySubsystem* entitySubsystem{ GetWorld()->GetSubsystem<UMassEntitySubsystem>() };
	if (!entitySubsystem) return;

	FMassEntityManager& entityManager{ entitySubsystem->GetMutableEntityManager() };
	if (entityManager.IsProcessing()) return;

	// Drop agents that no longer exist. TDeque can't erase from the middle, so rebuild it, and only when something was lost
	bool bShifted{ false };
	{
		TDeque<FMassEntityHandle> alive;
		for (int32 i{}; i < AgentQueue.Num(); ++i) {
			if (entityManager.IsEntityValid(AgentQueue[i])) alive.PushLast(AgentQueue[i]);
		}
		if (alive.Num() < AgentQueue.Num()) {
			AgentQueue = MoveTemp(alive);
			bShifted = true;
		}
	}

	// Slots are numbered by position in the line, so losing agents shortens the slot list from the back
	if (QueuePosition.Num() > AgentQueue.Num()) QueuePosition.SetNum(AgentQueue.Num());
	if (AgentQueue.IsEmpty()) return;

	// The front agent only counts once it stands on its slot (slot 0, the waypoint itself)
	if (QueueCooldown == 0.f) {
		const FTransformFragment* transform{ entityManager.GetFragmentDataPtr<FTransformFragment>(AgentQueue.First()) };
		if (transform && FVector::Dist2D(transform->GetTransform().GetLocation(), QueuePosition[0]) <= QueueArrivalTolerance) {
			FCrowdAgentFragment* crowd{ entityManager.GetFragmentDataPtr<FCrowdAgentFragment>(AgentQueue.First()) };
			crowd->FinishedQueue = true;

			AgentQueue.PopFirst();
			QueuePosition.Pop();
			QueueCooldown = QueueSpeed;
			bShifted = true;
		}
	}

	// Everyone behind moves up one slot (or more, if agents ahead of them disappeared)
	if (bShifted) {
		const UNavigationSystemV1* navSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()) };
		for (int32 i{}; i < AgentQueue.Num(); ++i) {
			FCrowdAgentFragment* crowd{ entityManager.GetFragmentDataPtr<FCrowdAgentFragment>(AgentQueue[i]) };
			if (!crowd) continue;

			FNavLocation onNavmesh;
			crowd->Destination = (navSys && navSys->ProjectPointToNavigation(QueuePosition[i], onNavmesh, QueueNavExtent))
				? onNavmesh.Location : QueuePosition[i];
		}
	}
}

// Naive implementation for now, the queue does not bend if there is an object in the way.
FVector AQueueWaypoint::GetQueueLocation(FMassEntityHandle agent) {
	// The queue extends behind the waypoint, so each slot is further back along -forward (kept flat on the floor)
	const FVector behind{ -GetActorForwardVector().GetSafeNormal2D() };

	// The slot is the number of agents already queued: the first agent stands at the waypoint itself
	const FVector location{ GetActorLocation() + behind * QueueDistance * 100.f * QueuePosition.Num() };

	UE_LOG(LogTemp, Log, TEXT("agent going to location: %s"), *location.ToString());

	AgentQueue.PushLast(agent);
	QueuePosition.Add(location);
	return location;
}
