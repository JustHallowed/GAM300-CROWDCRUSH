#include "ChooseWaypointTask.h"
#include "CrowdSpawner.h"
#include "CrowdSettingsSubsystem.h"
#include "NavigationSystem.h"
#include "StateTreeLinker.h"
#include "Waypoint.h"

bool FChooseWaypointTask::Link(FStateTreeLinker& Linker) {
	Linker.LinkExternalData(CrowdHandle);
	return true;
}

EStateTreeRunStatus FChooseWaypointTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const {
	FCrowdAgentFragment& Crowd{ Context.GetExternalData(CrowdHandle) };
	FInstanceDataType& Data{ Context.GetInstanceData(*this) };

	const ACrowdSpawner* Spawner{ Crowd.Spawner.Get() };
	UWorld* World{ Context.GetWorld() };
	UNavigationSystemV1* NavSys{ FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) };
	if (!Spawner || !NavSys || Spawner->Waypoints.IsEmpty()) return EStateTreeRunStatus::Failed;

	// A few attempts, in case a picked waypoint isn't on the navmesh
	FNavLocation Destination;
	bool bFound{ false };
	for (int32 Attempt{}; Attempt < 4 && !bFound; ++Attempt) {
		const AWaypoint* Waypoint{ Spawner->Waypoints[FMath::RandRange(0, Spawner->Waypoints.Num() - 1)] };
		bFound = Waypoint && NavSys->ProjectPointToNavigation(Waypoint->GetActorLocation(), Destination, FVector(100.f, 100.f, 300.f));
	}
	if (!bFound) return EStateTreeRunStatus::Failed;

	// Per-agent arrival scatter, so agents don't stack on the exact same point
	const float ArrivalSpread{ UCrowdSettingsSubsystem::Get(World).ArrivalSpread * 100.f };
	FNavLocation Spot;
	if (ArrivalSpread > 0.f && NavSys->GetRandomReachablePointInRadius(Destination.Location, ArrivalSpread, Spot)) {
		Destination = Spot;
	}

	Data.Destination.EndOfPathPosition = Destination.Location;
	return EStateTreeRunStatus::Running;
}