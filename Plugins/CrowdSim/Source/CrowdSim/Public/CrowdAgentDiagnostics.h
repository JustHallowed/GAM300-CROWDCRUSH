#pragma once

#include "CoreMinimal.h"
#include "CrowdPathFailure.h"
#include "Mass/EntityHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "CrowdAgentDiagnostics.generated.h"

// An agent's last failed walk: why, when (world seconds), where it stood, and how many failed walks it has had
struct FCrowdAgentLastFailure {
	ECrowdPathFailure Reason{ ECrowdPathFailure::None };
	double WorldSeconds{};
	FVector Location{ FVector::ZeroVector };
	int32 FailureCount{};
};

/**
 * Each agent's last failed walk and how many it has had, noted by Walk To Destination where it fails, for debugging tools (the
 * layout agent's get_agents). Nothing reads it to decide anything, so the replay neither records nor restores it: an agent made
 * again by Run from Here starts with none. Failures are rare events (a pause follows each), so noting one costs a map write.
 * Game thread only.
 */
UCLASS()
class CROWDSIM_API UCrowdAgentDiagnostics : public UWorldSubsystem {
	GENERATED_BODY()

public:
	// Agent's walk failed at Location for Reason, now
	void NoteFailure(FMassEntityHandle Agent, ECrowdPathFailure Reason, const FVector& Location);

	// Agent's last failure, null if it has had none
	const FCrowdAgentLastFailure* FindLastFailure(FMassEntityHandle Agent) const { return LastFailureByAgent.Find(Agent); }

	// NoteFailure in World's diagnostics, if it has them
	static void NoteFailureIn(const UWorld* World, FMassEntityHandle Agent, ECrowdPathFailure Reason, const FVector& Location);

private:
	// Agents' entries are not removed when they despawn: once there are more than PruneAbove, those older than ForgetSeconds go, looked
	// for at most every PruneIntervalSeconds (a jam can keep thousands of recent entries, and every failure would scan them all)
	static constexpr int32 PruneAbove{ 4096 };
	static constexpr double ForgetSeconds{ 300. };
	static constexpr double PruneIntervalSeconds{ 10. };

	TMap<FMassEntityHandle, FCrowdAgentLastFailure> LastFailureByAgent;
	double LastPruneSeconds{ -1.e9 };
};
