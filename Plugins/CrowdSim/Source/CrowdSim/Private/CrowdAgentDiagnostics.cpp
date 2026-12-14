#include "CrowdAgentDiagnostics.h"

#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogCrowdStuckReport, Log, All);

#if !UE_BUILD_SHIPPING
namespace {
	// crowd.stuck.report [reset]: the stuck agents so far by place and blocker, in the log; reset starts counting again
	FAutoConsoleCommandWithWorldAndArgs StuckReportCommand(TEXT("crowd.stuck.report"),
		TEXT("Logs how many agents were declared stuck since the start (or the last reset or Restart), by place (in / near / away from where agents queue or pass) and by what was in their way. 'crowd.stuck.report reset' starts counting again"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
			UCrowdAgentDiagnostics* Diagnostics{ World ? World->GetSubsystem<UCrowdAgentDiagnostics>() : nullptr };
			if (!Diagnostics) return;
			UE_LOG(LogCrowdStuckReport, Display, TEXT("%s"), *Diagnostics->DescribeStuckTally());
			if (Args.Num() > 0 && Args[0].Equals(TEXT("reset"), ESearchCase::IgnoreCase)) Diagnostics->ResetStuckTally();
		}));
}
#endif

int32 FCrowdStuckTally::Total() const {
	int32 Sum{};
	for (const auto& Row : Counts) {
		for (const int32 Count : Row) Sum += Count;
	}
	return Sum;
}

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

void UCrowdAgentDiagnostics::ResetStuckTally() {
	StuckTally = FCrowdStuckTally();
	StuckTally.StartSeconds = GetWorld()->GetTimeSeconds();
}

FString UCrowdAgentDiagnostics::DescribeStuckTally() const {
	FString Text{ FString::Printf(TEXT("Stuck agents: %d in %.0f s"), StuckTally.Total(), GetWorld()->GetTimeSeconds() - StuckTally.StartSeconds) };
	Text += TEXT("\n            ");
	for (int32 Blocker{}; Blocker < int32(ECrowdStuckBlocker::Num); ++Blocker) Text += FString::Printf(TEXT("%10s"), CrowdStuckCause::NameOf(ECrowdStuckBlocker(Blocker)));
	for (int32 Place{}; Place < int32(ECrowdStuckPlace::Num); ++Place) {
		Text += FString::Printf(TEXT("\n%-12s"), CrowdStuckCause::NameOf(ECrowdStuckPlace(Place)));
		for (int32 Blocker{}; Blocker < int32(ECrowdStuckBlocker::Num); ++Blocker) Text += FString::Printf(TEXT("%10d"), StuckTally.Get(ECrowdStuckPlace(Place), ECrowdStuckBlocker(Blocker)));
	}
	return Text;
}
