#pragma once

#include "CoreMinimal.h"
#include "CrowdPathFailure.h"
#include "CrowdStuckCause.h"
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

// How many agents were declared stuck, by where and on what (CrowdStuckCause), since StartSeconds (world seconds: the world's start or the last reset)
struct FCrowdStuckTally {
	double StartSeconds{};

	int32 Get(ECrowdStuckPlace Place, ECrowdStuckBlocker Blocker) const { return Counts[int32(Place)][int32(Blocker)]; }
	void Add(ECrowdStuckPlace Place, ECrowdStuckBlocker Blocker) { ++Counts[int32(Place)][int32(Blocker)]; }
	CROWDSIM_API int32 Total() const;

private:
	int32 Counts[int32(ECrowdStuckPlace::Num)][int32(ECrowdStuckBlocker::Num)]{};
};

/**
 * Each agent's last failed walk and how many it has had, noted by Walk To Destination where it fails, for debugging tools (the
 * layout agent's get_agents), and a tally of what agents were stuck on (console crowd.stuck.report, get_metrics' stuck). Nothing
 * reads it to decide anything, so the replay neither records nor restores it: an agent made again by Run from Here starts with
 * none. Failures are rare events (a pause follows each), so noting one costs a map write.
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

	// An agent was declared stuck at Place on Blocker (the failure itself is noted with NoteFailure)
	void NoteStuck(ECrowdStuckPlace Place, ECrowdStuckBlocker Blocker) { StuckTally.Add(Place, Blocker); }
	const FCrowdStuckTally& GetStuckTally() const { return StuckTally; }
	// Counting starts again from now (UCrowdSimulationSubsystem::Restart)
	void ResetStuckTally();
	// The tally as a table, for the log
	FString DescribeStuckTally() const;

private:
	// Agents' entries are not removed when they despawn: once there are more than PruneAbove, those older than ForgetSeconds go, looked
	// for at most every PruneIntervalSeconds (a jam can keep thousands of recent entries, and every failure would scan them all)
	static constexpr int32 PruneAbove{ 4096 };
	static constexpr double ForgetSeconds{ 300. };
	static constexpr double PruneIntervalSeconds{ 10. };

	TMap<FMassEntityHandle, FCrowdAgentLastFailure> LastFailureByAgent;
	double LastPruneSeconds{ -1.e9 };
	FCrowdStuckTally StuckTally;
};
