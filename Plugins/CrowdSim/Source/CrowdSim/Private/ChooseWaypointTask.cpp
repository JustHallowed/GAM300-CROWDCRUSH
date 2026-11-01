#include "ChooseWaypointTask.h"
#include "CrowdSpawner.h"
#include "CrowdSettingsSubsystem.h"
#include "EngineUtils.h"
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
	if (!Spawner || !NavSys) return EStateTreeRunStatus::Failed;

	// Spawners placed at runtime (layout editor) have no list: use every waypoint in the level
	TArray<const AWaypoint*> Candidates;
	for (const AWaypoint* Waypoint : Spawner->Waypoints) {
		if (Waypoint) Candidates.Add(Waypoint);
	}
	if (Candidates.IsEmpty()) {
		for (TActorIterator<AWaypoint> It(World); It; ++It) {
			Candidates.Add(*It);
		}
	}
	if (Candidates.IsEmpty()) return EStateTreeRunStatus::Failed;

	// A few attempts, in case a picked waypoint isn't on the navmesh
	FNavLocation Destination;
	bool bFound{ false };
	for (int32 Attempt{}; Attempt < 4 && !bFound; ++Attempt) {
		const AWaypoint* Waypoint{ Candidates[FMath::RandRange(0, Candidates.Num() - 1)] };
		bFound = Waypoint && NavSys->ProjectPointToNavigation(Waypoint->GetActorLocation(), Destination, FVector(100.f, 100.f, 300.f));
	}
	if (!bFound) return EStateTreeRunStatus::Failed;

	Data.Destination.EndOfPathPosition = Destination.Location;
	return EStateTreeRunStatus::Succeeded;
}