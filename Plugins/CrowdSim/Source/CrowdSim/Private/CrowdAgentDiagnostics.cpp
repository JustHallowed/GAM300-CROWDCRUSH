#include "CrowdAgentDiagnostics.h"

#include "Engine/World.h"

void UCrowdAgentDiagnostics::NoteFailure(FMassEntityHandle Agent, ECrowdPathFailure Reason, const FVector& Location) {
	const double Now{ GetWorld()->GetTimeSeconds() };
	if (LastFailureByAgent.Num() > PruneAbove && Now - LastPruneSeconds >= PruneIntervalSeconds) {
		LastPruneSeconds = Now;
		for (auto It{ LastFailureByAgent.CreateIterator() }; It; ++It) {
			if (Now - It->Value.WorldSeconds > ForgetSeconds) It.RemoveCurrent();
		}
	}
	FCrowdAgentLastFailure& Failure{ LastFailureByAgent.FindOrAdd(Agent) };
	Failure.Reason = Reason;
	Failure.WorldSeconds = Now;
	Failure.Location = Location;
	++Failure.FailureCount;
}

void UCrowdAgentDiagnostics::NoteFailureIn(const UWorld* World, FMassEntityHandle Agent, ECrowdPathFailure Reason, const FVector& Location) {
	if (UCrowdAgentDiagnostics* Diagnostics{ World ? World->GetSubsystem<UCrowdAgentDiagnostics>() : nullptr }) {
		Diagnostics->NoteFailure(Agent, Reason, Location);
	}
}
