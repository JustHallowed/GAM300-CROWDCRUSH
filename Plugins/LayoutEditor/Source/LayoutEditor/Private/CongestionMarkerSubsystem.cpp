#include "CongestionMarkerSubsystem.h"
#include "Components/BoxComponent.h"
#include "CrowdReplaySubsystem.h"
#include "DensityHeatmap.h"
#include "Engine/World.h"
#include "EngineUtils.h"

const FName UCongestionMarkerSubsystem::MarkerSource(TEXT("Congestion"));

namespace CongestionMarkers {
	const FLinearColor MarkerColor(0.9f, 0.15f, 0.1f);

	/** Longest a tick spends measuring a loaded recording (the rest waits for the next tick) */
	constexpr double TickBudgetSeconds = 0.004;

	/** A head this close to a marker's landing is at it (FindAdjacentMarker) */
	constexpr double SameMoment = 0.05;

	/** Cells (of every level of every heatmap) measured between two budget checks at most: about a millisecond's work */
	constexpr int64 CellsPerChunk = 500000;
}

void UCongestionMarkerSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);
	CongestionLevel = UCrowdHeatmapSettings::Get()->CongestionLevel;
}

void UCongestionMarkerSubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);
	Update(CongestionMarkers::TickBudgetSeconds);
}

TStatId UCongestionMarkerSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCongestionMarkerSubsystem, STATGROUP_Tickables);
}

bool UCongestionMarkerSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCongestionMarkerSubsystem::SetCongestionLevel(ECongestionLevel Level) {
	if (Level == CongestionLevel) {
		return;
	}
	CongestionLevel = Level;
	// Same samples, another threshold: scanned again now, so the timeline changes the same frame. While everything is
	// being measured again, the scan when that catches up uses the new level.
	UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	if (Replay && !bFullMeasurePending) {
		Rescan(*Replay);
	}
}

void UCongestionMarkerSubsystem::Update(double MaxSeconds) {
	UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	if (!Replay) {
		return;
	}
	const FReplayAgentTrack& Track = Replay->GetAgentTrack();

	// Measured again from the start when the heatmaps changed or the recording was replaced
	const bool bReplaced = MeasuredRevision != Replay->GetRecordingRevision();
	if (UpdateProbes() || !bMeasuredAny || bReplaced) {
		// A replaced recording's markers belong to another run (a loaded file): gone at once. A heatmap change keeps
		// them until the new measure has caught up, as they're still about the same run.
		if (bReplaced && bMeasuredAny) {
			Replay->ClearMarkers(MarkerSource);
		}
		MeasuredRevision = Replay->GetRecordingRevision();
		bMeasuredAny = true;
		Samples.Reset();
		FirstSample = NextSample = Track.GetBaseSample();
		bFullMeasurePending = true;
		++FullMeasureCount;
	}

	// Trims and cuts leave the samples the recording keeps unchanged: only the ones it dropped go
	bool bChanged = DropStaleSamples(Track);
	bChanged |= MeasureNewSamples(Track, MaxSeconds);

	if (bFullMeasurePending) {
		// Partial results of a full measure aren't shown: the markers from before stay until it has caught up
		if (!Heatmaps.IsEmpty() && NextSample < Track.GetEndSample()) {
			return;
		}
		bFullMeasurePending = false;
		bChanged = true;
	}
	if (bChanged) {
		Rescan(*Replay);
	}
}

bool UCongestionMarkerSubsystem::UpdateProbes() {
	TArray<const ADensityHeatmap*> Current;
	for (TActorIterator<ADensityHeatmap> It(GetWorld()); It; ++It) {
		if (It->Area) {
			Current.Add(*It);
		}
	}

	// The same heatmaps, each with the box, cells and set-up its probes were made with
	bool bSame = Current.Num() == Heatmaps.Num();
	for (int32 Index = 0; bSame && Index < Current.Num(); ++Index) {
		const ADensityHeatmap& Heatmap = *Current[Index];
		const FMeasuredHeatmap& Measured = Heatmaps[Index];
		bSame = Measured.Heatmap.Get() == &Heatmap && Heatmap.Area->GetComponentTransform().Equals(Measured.AreaTransform)
			&& Heatmap.Area->GetUnscaledBoxExtent().Equals(Measured.Extent) && Heatmap.CellSize == Measured.CellSize
			&& Heatmap.GetSetupRevision() == Measured.SetupRevision;
	}
	if (bSame) {
		return false;
	}

	Heatmaps.Reset();
	for (const ADensityHeatmap* Heatmap : Current) {
		FMeasuredHeatmap& Measured = Heatmaps.AddDefaulted_GetRef();
		Measured.Heatmap = Heatmap;
		Measured.AreaTransform = Heatmap->Area->GetComponentTransform();
		Measured.Extent = Heatmap->Area->GetUnscaledBoxExtent();
		Measured.CellSize = Heatmap->CellSize;
		Measured.SetupRevision = Heatmap->GetSetupRevision();
		Measured.Probes = FDensityProbe::FromHeatmapLevels(*Heatmap);
		Measured.Scales = Heatmap->Scales;
	}
	return true;
}

bool UCongestionMarkerSubsystem::DropStaleSamples(const FReplayAgentTrack& Track) {
	bool bDropped = false;

	// Trimmed: the samples before the track's base sample are gone
	const int32 Base = Track.GetBaseSample();
	if (FirstSample < Base) {
		const int32 Trimmed = FMath::Min(Base - FirstSample, Samples.Num());
		Samples.RemoveAt(0, Trimmed, EAllowShrinking::No);
		bDropped = Trimmed > 0;
		FirstSample = Base;
	}

	// Cut: samples past the end are gone, and a sample made again at the cut (RestoreAt) has another time there
	const int32 End = Track.GetEndSample();
	while (!Samples.IsEmpty()) {
		const int32 Last = FirstSample + Samples.Num() - 1;
		if (Last < End && Samples.Last().Time == Track.GetSampleTime(Last)) {
			break;
		}
		Samples.Pop(EAllowShrinking::No);
		bDropped = true;
	}
	NextSample = FirstSample + Samples.Num();
	return bDropped;
}

bool UCongestionMarkerSubsystem::MeasureNewSamples(const FReplayAgentTrack& Track, double MaxSeconds) {
	const int32 End = Track.GetEndSample();
	if (Heatmaps.IsEmpty() || NextSample >= End) {
		return false;
	}

	// In chunks, with the budget checked between them: each ForEachSamplePositions call walks every sample it's given. A
	// sample costs every cell of every level's probe, so big or fine grids get smaller chunks
	int64 CellsPerSample = 0;
	for (const FMeasuredHeatmap& Heatmap : Heatmaps) {
		for (const FDensityLevelProbe& LevelProbe : Heatmap.Probes) {
			CellsPerSample += int64(LevelProbe.Probe.GetGridX()) * LevelProbe.Probe.GetGridY();
		}
	}
	const int32 ChunkSamples = int32(FMath::Clamp<int64>(CongestionMarkers::CellsPerChunk / FMath::Max<int64>(CellsPerSample, 1), 1, MeasureChunkSamples));
	const double StopAt = MaxSeconds > 0.0 ? FPlatformTime::Seconds() + MaxSeconds : TNumericLimits<double>::Max();
	const int32 Before = Samples.Num();
	while (NextSample < End) {
		const int32 ChunkFirst = NextSample;
		const int32 ChunkLast = FMath::Min(ChunkFirst + ChunkSamples - 1, End - 1);
		Track.ForEachSamplePositions(ChunkFirst, ChunkLast, [](int32) { return true; },
			[&](int32 Sample, TConstArrayView<FVector> Positions) {
				FDensitySample& Measured = Samples.AddDefaulted_GetRef();
				Measured.Time = Track.GetSampleTime(Sample);
				// The worst cell of any level of any heatmap, by its own kind of area's table
				for (FMeasuredHeatmap& Heatmap : Heatmaps) {
					for (FDensityLevelProbe& LevelProbe : Heatmap.Probes) {
						const FDensityProbeResult Result = LevelProbe.Probe.Measure(Positions, &Heatmap.Scales);
						if (Result.PeakLevelValue > Measured.Peak) {
							Measured.Peak = Result.PeakLevelValue;
							Measured.Density = Result.PeakDensity;
							Measured.AreaType = Result.PeakAreaType;
							Measured.Location = Result.PeakLocation;
						}
					}
				}
				NextSample = Sample + 1;
			});
		if (NextSample <= ChunkLast || FPlatformTime::Seconds() >= StopAt) {
			break;	// Out of time (or the track visited less than asked, which would loop forever)
		}
	}
	return Samples.Num() > Before;
}

void UCongestionMarkerSubsystem::Rescan(UCrowdReplaySubsystem& Replay) {
	TArray<FReplayTimelineMarker> Markers;
	if (CongestionLevel != ECongestionLevel::Off) {
		const UCrowdHeatmapSettings* Settings = UCrowdHeatmapSettings::Get();
		for (const FDensityBreach& Breach : FDensityBreachScanner::Scan(Samples, GetCongestionThreshold(CongestionLevel),
			Settings->MinCongestionSeconds, Settings->CongestionMergeGap)) {
			FReplayTimelineMarker& Marker = Markers.AddDefaulted_GetRef();
			Marker.Start = Breach.Start;
			Marker.End = Breach.End;
			Marker.Color = CongestionMarkers::MarkerColor;
			Marker.Focus = Breach.PeakLocation;
			Marker.FocusTime = Breach.PeakTime;	// Its worst moment, for the hover picture
			Marker.Label = FString::Printf(TEXT("Congestion: peak %.1f people/m² (%c, %s) for %.1f s"),
				Breach.PeakDensity, FruinLOS::GetLevelFromValue(Breach.Peak), *FString(GetFruinAreaTypeName(Breach.PeakAreaType)).ToLower(),
				Breach.End - Breach.Start);
		}
	}

	// Compared with what the replay has (not a copy kept here), so markers it dropped are set again
	const TArray<FReplayTimelineMarker>* Shown = Replay.GetMarkers().Find(MarkerSource);
	if (Shown ? *Shown == Markers : Markers.IsEmpty()) {
		return;
	}
	if (Markers.IsEmpty()) {
		Replay.ClearMarkers(MarkerSource);
	} else {
		Replay.SetMarkers(MarkerSource, MoveTemp(Markers));
	}
}

const FReplayTimelineMarker* UCongestionMarkerSubsystem::FindAdjacentMarker(TConstArrayView<FReplayTimelineMarker> Markers,
	double HeadTime, double LeadSeconds, double StartTime, bool bForward) {
	const FReplayTimelineMarker* Found = nullptr;
	for (const FReplayTimelineMarker& Marker : Markers) {
		const double Landing = FMath::Max(Marker.Start - LeadSeconds, StartTime);
		if (bForward) {
			if (Landing > HeadTime + CongestionMarkers::SameMoment && (!Found || Marker.Start < Found->Start)) {
				Found = &Marker;
			}
		} else if (Landing < HeadTime - CongestionMarkers::SameMoment && (!Found || Marker.Start > Found->Start)) {
			Found = &Marker;
		}
	}
	return Found;
}
