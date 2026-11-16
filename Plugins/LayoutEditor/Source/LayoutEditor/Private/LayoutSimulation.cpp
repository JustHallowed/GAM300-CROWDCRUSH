#include "LayoutSimulation.h"

#include "CrowdReplaySubsystem.h"
#include "CrowdSimulationSubsystem.h"
#include "DensityHeatmap.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "ThroughputTrigger.h"

void LayoutSimulation::Restart(UCrowdSimulationSubsystem& Simulation) {
	UWorld* World = Simulation.GetWorld();
	UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(World);
	if (Replay) {
		// Restart keeps the layout as it is: the latest one, not the past moment the timeline may be showing
		FString Ignored;
		Replay->ReturnToLive(Ignored);
		// Out of scrubbing before Restart runs a frame to remove the agents (an unpaused frame while scrubbing would resume)
		Replay->ResetRecording();
	}
	Simulation.Restart();

	for (TActorIterator<ADensityHeatmap> It(World); It; ++It) {
		It->ResetDensity();
	}
	TArray<AThroughputTrigger*> Gates;
	AThroughputTrigger::GetTriggers(World, Gates);
	for (AThroughputTrigger* Gate : Gates) {
		Gate->ResetCounts();
	}
	// Again, so the new recording's first gate counts and heatmap are the reset ones, not the old run's
	if (Replay) {
		Replay->ResetRecording();
	}
}
