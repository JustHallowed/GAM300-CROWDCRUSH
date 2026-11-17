#include "HeatmapReplayTrack.h"

#include "CrowdReplaySubsystem.h"
#include "DensityHeatmap.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Serialization/MemoryReader.h"

FHeatmapReplayTrack::FHeatmapReplayTrack(UWorld& InWorld) : World(&InWorld) {}

UCrowdReplaySubsystem* FHeatmapReplayTrack::GetReplay() const {
	return UCrowdReplaySubsystem::Get(World.Get());
}

void FHeatmapReplayTrack::Reset(double Time) {
	CumulativeTime = -1.0;
}

void FHeatmapReplayTrack::BeginScrub(double LiveTime, bool bLiveIsRecordedEnd) {
	// The heatmaps show the live end already; after a guided run they show another moment
	CumulativeTime = bLiveIsRecordedEnd ? LiveTime : -1.0;
}

void FHeatmapReplayTrack::OnRecordingReplaced() {
	// The heatmaps show the run from before the file
	CumulativeTime = -1.0;
}

void FHeatmapReplayTrack::Seek(double Time) {
	// Only while scrubbing: a guided run also seeks the tracks while running, and the heatmaps then measure the live crowd
	const UCrowdReplaySubsystem* Replay = GetReplay();
	if (!Replay || !Replay->IsScrubbing()) {
		return;
	}
	TArray<FReplayAgentAtTime> Agents;
	Replay->GetAgentTrack().GetAgentsAt(Time, Agents);
	ShowAgents(Agents);
}

void FHeatmapReplayTrack::Settle(double Time) {
	if (CumulativeTime == Time) {
		return;
	}
	if (const UCrowdReplaySubsystem* Replay = GetReplay()) {
		RebuildCumulative(*Replay, Time);
	}
}

void FHeatmapReplayTrack::RebuildCumulative(const UCrowdReplaySubsystem& Replay, double Time) {
	CumulativeTime = Time;
	TArray<ADensityHeatmap*> Heatmaps;
	for (TActorIterator<ADensityHeatmap> It(World.Get()); It; ++It) {
		It->ResetCumulative();
		Heatmaps.Add(*It);
	}
	if (Heatmaps.IsEmpty()) {
		return;
	}

	// The recorded samples up to Time, at least RebuildStep apart, each counted for the time since the last one used
	const FReplayAgentTrack& AgentTrack = Replay.GetAgentTrack();
	const int32 Last = AgentTrack.FindSampleAt(Time);
	if (Last != INDEX_NONE) {
		double LastUsed = Replay.GetStartTime();
		AgentTrack.ForEachSamplePositions(AgentTrack.GetBaseSample(), Last,
			[&AgentTrack, Last, &LastUsed](int32 Sample) {
				return Sample == Last || AgentTrack.GetSampleTime(Sample) - LastUsed >= RebuildStep;
			},
			[&AgentTrack, &Heatmaps, &LastUsed](int32 Sample, TConstArrayView<FVector> Positions) {
				const double SampleTime = AgentTrack.GetSampleTime(Sample);
				for (ADensityHeatmap* Heatmap : Heatmaps) {
					Heatmap->AddRecordedSample(Positions, SampleTime - LastUsed);
				}
				LastUsed = SampleTime;
			});
	}

	// The live map at the moment itself
	TArray<FReplayAgentAtTime> AtTime;
	AgentTrack.GetAgentsAt(Time, AtTime);
	ShowAgents(AtTime);
}

void FHeatmapReplayTrack::ShowAgents(TConstArrayView<FReplayAgentAtTime> Agents) const {
	TArray<FVector> Positions;
	Positions.Reserve(Agents.Num());
	for (const FReplayAgentAtTime& Agent : Agents) {
		Positions.Add(Agent.Location);
	}
	for (TActorIterator<ADensityHeatmap> It(World.Get()); It; ++It) {
		It->AddRecordedSample(Positions, 0.0);
		It->RefreshDisplay();
	}
}

void FHeatmapReplayTrack::Serialize(FArchive& Ar) {
	// Nothing recorded: the maps are rebuilt from the agent track. The version lets a later one add data.
	ReplayArchive::SerializeVersion(Ar, Version);
}

bool FHeatmapReplayTrack::CanLoad(const TArray<uint8>& Bytes) const {
	FMemoryReader Reader(Bytes);
	ReplayArchive::SerializeVersion(Reader, Version);
	return !Reader.IsError();
}
