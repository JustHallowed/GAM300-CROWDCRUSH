#include "CrowdQueueOwner.h"

ICrowdQueueOwner* UCrowdQueueDirectory::FindOwnerOf(FMassEntityHandle Agent) const {
	for (ICrowdQueueOwner* Owner : Owners) {
		if (Owner->IsAgentQueued(Agent)) return Owner;
	}
	return nullptr;
}

bool UCrowdQueueDirectory::GetQueuePlace(FMassEntityHandle Agent, double Z, FVector& OutPlace, FVector& OutInward) const {
	// An owner that has it has its place: one pass over the owners
	for (const ICrowdQueueOwner* Owner : Owners) {
		if (Owner->GetAgentQueuePlace(Agent, Z, OutPlace, OutInward)) return true;
	}
	return false;
}

ECrowdQueueLook UCrowdQueueDirectory::LookAtQueue(FMassEntityHandle Agent, const FCrowdQueueLook& Look) const {
	ICrowdQueueOwner* Owner{ FindOwnerOf(Agent) };
	return Owner ? Owner->LookAtQueue(Agent, Look) : ECrowdQueueLook::Stay;
}

void UCrowdQueueDirectory::AbandonQueue(FMassEntityHandle Agent) const {
	for (ICrowdQueueOwner* Owner : Owners) Owner->AbandonQueue(Agent);
}

void UCrowdQueueDirectory::AbandonOtherQueues(FMassEntityHandle Agent) const {
	const ICrowdQueueOwner* Current{ FindOwnerOf(Agent) };
	for (ICrowdQueueOwner* Owner : Owners) {
		if (Owner != Current) Owner->AbandonQueue(Agent);
	}
}

float UCrowdQueueDirectory::GetKeepClearDistance(const FVector& Point) const {
	float Nearest{ TNumericLimits<float>::Max() };
	for (const ICrowdQueueOwner* Owner : Owners) Nearest = FMath::Min(Nearest, Owner->GetKeepClearDistance(Point));
	return Nearest;
}
