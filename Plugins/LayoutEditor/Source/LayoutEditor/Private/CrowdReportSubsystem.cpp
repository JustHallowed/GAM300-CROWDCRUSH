#include "CrowdReportSubsystem.h"

#include "Components/BoxComponent.h"
#include "CongestionMarkerSubsystem.h"
#include "CrowdHeatmapSettings.h"
#include "CrowdEscalator.h"
#include "CrowdReplaySubsystem.h"
#include "CrowdReportHtml.h"
#include "CrowdReportSources.h"
#include "CrowdReportPictures.h"
#include "DensityHeatmap.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HeatmapLayoutSubsystem.h"
#include "ImGuiTextureLifetime.h"
#include "LayoutEditorSystem.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProjectSystem.h"
#include "ReplayAgentTrack.h"
#include "ReplaySnapshotSubsystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "ThroughputTrigger.h"

DEFINE_LOG_CATEGORY_STATIC(LogCrowdReport, Log, All);

namespace CrowdReportFiles {
	/**
	 * Ending of the written sections' file (JSON inside), in GetReportDirectory. Per user, never in StationLayouts/: that
	 * folder is in git and packaged (and every .json there is listed as a station).
	 */
	const TCHAR* const UserTextSuffix = TEXT("_Report.ccreport");

	/** Format of the written sections' file */
	constexpr int32 UserTextVersion = 1;

	/** The bottleneck pictures in the export are scaled up to about this many pixels on their long side (whole pixels per cell) */
	constexpr int32 ExportGridPixels = 480;
	constexpr int32 MaxExportCellPixels = 16;
}

namespace CrowdReportSources {
	/** A transform's location, rotation and scale into Values, for hashing */
	void AppendTransform(const FTransform& Transform, TArray<double>& Values) {
		const FVector Location = Transform.GetLocation();
		const FQuat Rotation = Transform.GetRotation();
		const FVector Scale = Transform.GetScale3D();
		Values.Append({ Location.X, Location.Y, Location.Z, Rotation.X, Rotation.Y, Rotation.Z, Rotation.W, Scale.X, Scale.Y, Scale.Z });
	}

	/**
	 * Changes when a heatmap is added or removed, or its box (the regions' probes) is moved, turned or resized, or its cells
	 * or set-up (levels, area boxes, Fruin tables: ADensityHeatmap::GetSetupRevision) change, or a level is renamed (the
	 * regions' names; a rename doesn't change the set-up revision)
	 */
	uint32 HashHeatmaps(const UWorld* World) {
		TArray<double> Values;
		int32 Count = 0;
		for (TActorIterator<ADensityHeatmap> It(World); It; ++It) {
			const UBoxComponent* Area = It->Area;
			if (!Area) {
				continue;	// Not a heatmap region (MakeInput skips it too)
			}
			++Count;
			AppendTransform(Area->GetComponentTransform(), Values);
			const FVector Extent = Area->GetUnscaledBoxExtent();
			Values.Append({ Extent.X, Extent.Y, Extent.Z, double(It->CellSize), double(It->GetSetupRevision()) });
			for (const FHeatmapLevel& Level : It->GetLevels()) {
				Values.Add(double(FCrc::StrCrc32(*Level.Name)));	// Case counts: it's shown
			}
		}
		return HashCombineFast(FCrc::MemCrc32(Values.GetData(), Values.Num() * sizeof(double)), uint32(Count));
	}

	/** The name the layout editor shows an actor under (e.g. Throughput Gate_2), else its label in the editor; empty if neither */
	FString GetObjectName(const ULayoutEditorSystem* Layout, const AActor* Actor) {
		FString Name;
		if (Layout) {
			const int32 ObjectIndex = Layout->FindObject(Actor);
			if (Layout->GetObjects().IsValidIndex(ObjectIndex)) {
				Name = Layout->GetObjectName(Layout->GetObjects()[ObjectIndex]);
			}
		}
#if WITH_EDITOR
		if (Name.IsEmpty()) {
			Name = Actor->GetActorLabel();
		}
#endif
		return Name;
	}

	/** A heatmap level's name as the report shows it: its own, else "Level <n>"; empty for no level (INDEX_NONE) */
	FString GetLevelName(const ADensityHeatmap& Heatmap, int32 LevelIndex) {
		const TArray<FHeatmapLevel>& Levels = Heatmap.GetLevels();
		if (!Levels.IsValidIndex(LevelIndex)) {
			return FString();
		}
		return Levels[LevelIndex].Name.IsEmpty() ? FString::Printf(TEXT("Level %d"), LevelIndex + 1) : Levels[LevelIndex].Name;
	}

	/** Changes when an area is added, removed, moved, turned, resized, renamed or changes kind (its levels and tables: HashHeatmaps) */
	uint32 HashAreas(const UWorld* World) {
		const UHeatmapLayoutSubsystem* HeatmapLayout = World ? World->GetSubsystem<UHeatmapLayoutSubsystem>() : nullptr;
		const ULayoutEditorSystem* Layout = World ? World->GetSubsystem<ULayoutEditorSystem>() : nullptr;
		TArray<double> Values;
		int32 Count = 0;
		if (HeatmapLayout) {
			for (const UHeatmapLayoutSubsystem::FAreaBoxSource& Source : HeatmapLayout->CollectAreaBoxSources()) {
				++Count;
				const FDensityAreaBox& Box = Source.Box;
				AppendTransform(Box.Transform, Values);
				Values.Append({ Box.Extent.X, Box.Extent.Y, Box.Extent.Z, double(Box.Type), Source.Actor->IsA<ACrowdEscalator>() ? 1.0 : 0.0 });
				if (Source.LayoutObject && Layout) {
					Values.Add(double(FCrc::StrCrc32(*Layout->GetObjectName(*Source.LayoutObject))));
				}
			}
		}
		return HashCombineFast(FCrc::MemCrc32(Values.GetData(), Values.Num() * sizeof(double)), uint32(Count));
	}

	TArray<FCrowdReportArea> MakeAreas(const UWorld* World) {
		TArray<FCrowdReportArea> Areas;
		const UHeatmapLayoutSubsystem* HeatmapLayout = World ? World->GetSubsystem<UHeatmapLayoutSubsystem>() : nullptr;
		if (!HeatmapLayout) {
			return Areas;
		}
		const ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
		const TArray<ADensityHeatmap*> Heatmaps = HeatmapLayout->GetHeatmaps();
		int32 EscalatorCount = 0;
		int32 DensityAreaCount = 0;
		for (const UHeatmapLayoutSubsystem::FAreaBoxSource& Source : HeatmapLayout->CollectAreaBoxSources()) {
			const FDensityAreaBox& HeatmapBox = Source.Box;
			// Named as the layout editor shows it, else its label in the editor, else "Escalator <n>" / "Density Area <n>"
			const bool bEscalator = Source.Actor->IsA<ACrowdEscalator>();
			const int32 NumberOfClass = bEscalator ? ++EscalatorCount : ++DensityAreaCount;
			FString SourceName = Source.LayoutObject && Layout ? Layout->GetObjectName(*Source.LayoutObject) : FString();
#if WITH_EDITOR
			if (SourceName.IsEmpty()) {
				SourceName = Source.Actor->GetActorLabel();
			}
#endif
			if (SourceName.IsEmpty()) {
				SourceName = FString::Printf(TEXT("%s %d"), bEscalator ? TEXT("Escalator") : TEXT("Density Area"), NumberOfClass);
			}

			// As the heatmap measures it (FDensityProbe::SetAreaTypes): its footprint, taken as level, on each level whose band
			// it reaches into, over that whole band (so whoever stands on that floor under it counts), graded by the heatmap's
			// table for its kind. Outside every heatmap it isn't measured, as no heatmap marks it
			const FTransform Footprint = HeatmapBox.GetYawOnlyTransform();
			const FVector Centre = Footprint.GetLocation();
			const FVector FootprintScale = Footprint.GetScale3D();
			double BoxBottom, BoxTop;
			HeatmapBox.GetHeightRange(BoxBottom, BoxTop);
			for (const ADensityHeatmap* Heatmap : Heatmaps) {
				if (!Heatmap || !Heatmap->Area) {
					continue;
				}
				FDensityAreaBox HeatmapArea;
				HeatmapArea.Transform = Heatmap->Area->GetComponentTransform();
				HeatmapArea.Extent = Heatmap->Area->GetUnscaledBoxExtent();
				if (!HeatmapArea.ContainsAcross(Centre)) {
					continue;
				}
				double HeatmapBottom, HeatmapTop;
				HeatmapArea.GetHeightRange(HeatmapBottom, HeatmapTop);
				const TArray<HeatmapLevels::FBand> Bands = HeatmapLevels::GetBands(Heatmap->GetLevels(), HeatmapBottom, HeatmapTop);
				for (int32 BandIndex = 0; BandIndex < Bands.Num(); ++BandIndex) {
					const HeatmapLevels::FBand& Band = Bands[BandIndex];
					if (BoxTop <= Band.Bottom || BoxBottom >= Band.Top) {
						continue;	// Doesn't reach into this level
					}
					FCrowdReportArea& Area = Areas.AddDefaulted_GetRef();
					Area.LevelName = GetLevelName(*Heatmap, Band.LevelIndex);
					Area.Name = Area.LevelName.IsEmpty() ? SourceName : SourceName + TEXT(" · ") + Area.LevelName;
					Area.Kind = HeatmapBox.Type;
					Area.Scale = Heatmap->Scales.Get(HeatmapBox.Type);
					Area.Transform = FTransform(Footprint.GetRotation(), FVector(Centre.X, Centre.Y, 0.5 * (Band.Bottom + Band.Top)),
						FVector(FootprintScale.X, FootprintScale.Y, 1.0));
					Area.Extent = FVector(HeatmapBox.Extent.X, HeatmapBox.Extent.Y, 0.5 * (Band.Top - Band.Bottom));
					Area.bIncludesTop = BandIndex == Bands.Num() - 1;	// A lower band's top is the next one's bottom
				}
			}
		}
		return Areas;
	}

	/** The counting plane of every throughput gate in World that has begun play: geometry only, its own counts are never read */
	TArray<FCrowdReportGate> MakeGates(const UWorld* World) {
		TArray<FCrowdReportGate> Gates;
		if (!World) {
			return Gates;
		}
		TArray<AThroughputTrigger*> Triggers;
		AThroughputTrigger::GetTriggers(World, Triggers);
		const ULayoutEditorSystem* Layout = World->GetSubsystem<ULayoutEditorSystem>();
		for (int32 Index = 0; Index < Triggers.Num(); ++Index) {
			const AThroughputTrigger* Trigger = Triggers[Index];
			const USceneComponent* Root = Trigger ? Trigger->GetRootComponent() : nullptr;	// The plane's box is the root
			if (!Root) {
				continue;
			}
			FCrowdReportGate& Gate = Gates.AddDefaulted_GetRef();
			Gate.Name = GetObjectName(Layout, Trigger);
			if (Gate.Name.IsEmpty()) {
				Gate.Name = FString::Printf(TEXT("Gate %d"), Index + 1);
			}
			// The plane is PlaneSize in its local YZ, centred on it and scaled by its scale; crossings along its local +X
			// count (AThroughputTrigger::GetSide: from X < 0 to X > 0)
			const FTransform& Transform = Root->GetComponentTransform();
			Gate.Plane = FTransform(Transform.GetRotation(), Transform.GetLocation());
			const FVector Scale = Transform.GetScale3D().GetAbs();
			Gate.HalfSize = FVector2D(0.5 * Trigger->PlaneSize.X * Scale.Y, 0.5 * Trigger->PlaneSize.Y * Scale.Z);
		}
		return Gates;
	}

	/** Changes when a gate is added, removed, moved, turned, resized or renamed (its name is shown, as an area's is) */
	uint32 HashGates(const UWorld* World) {
		TArray<AThroughputTrigger*> Triggers;
		if (World) {
			AThroughputTrigger::GetTriggers(World, Triggers);
		}
		const ULayoutEditorSystem* Layout = World ? World->GetSubsystem<ULayoutEditorSystem>() : nullptr;
		TArray<double> Values;
		for (const AThroughputTrigger* Trigger : Triggers) {
			const USceneComponent* Root = Trigger ? Trigger->GetRootComponent() : nullptr;
			if (!Root) {
				continue;
			}
			AppendTransform(Root->GetComponentTransform(), Values);
			Values.Append({ Trigger->PlaneSize.X, Trigger->PlaneSize.Y, double(FCrc::StrCrc32(*GetObjectName(Layout, Trigger))) });
		}
		return HashCombineFast(FCrc::MemCrc32(Values.GetData(), Values.Num() * sizeof(double)), uint32(Triggers.Num()));
	}
}

UCrowdReportSubsystem* UCrowdReportSubsystem::Get(const UWorld* World) {
	return World ? World->GetSubsystem<UCrowdReportSubsystem>() : nullptr;
}

bool UCrowdReportSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const {
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UCrowdReportSubsystem::GetStatId() const {
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCrowdReportSubsystem, STATGROUP_Tickables);
}

void UCrowdReportSubsystem::Deinitialize() {
	if (bUserTextDirty) {
		FString Error;
		SaveUserText(Error);
	}
	DropPictures();
	bBuilding = false;
	bBuildPending = false;
	Super::Deinitialize();
}

void UCrowdReportSubsystem::Tick(float DeltaTime) {
	Super::Tick(DeltaTime);

	if (bBuilding) {
		const TOptional<FBuildSource> Now = GetBuildSource();
		if (!Now.IsSet()) {
			bBuilding = false;
		} else if (!(Now.GetValue() == BuildingFrom)) {
			// The builder needs its source unchanged: this build is over. With the window open another waits for the
			// source to hold still (the simulation paused); closed, nothing starts on its own.
			bBuilding = false;
			if (bWindowOpen) {
				RequestBuild(Now.GetValue());
			}
		} else if (Builder.Step(TickBudgetSeconds)) {
			Report = Builder.GetReport();
			BuiltFrom = BuildingFrom;
			bHasReport = true;
			bBuilding = false;
			DropPictures();
			GridTextures.SetNum(Report.Grids.Num());
		}
	}

	if (bBuildPending) {
		const TOptional<FBuildSource> Now = GetBuildSource();
		if (!Now.IsSet() || !CanBuild()) {
			bBuildPending = false;
		} else if (!(Now.GetValue() == PendingSource)) {
			// Still changing (the simulation runs): wait on
			PendingSource = Now.GetValue();
			PendingSince = FPlatformTime::Seconds();
		} else if (GetWorld()->IsPaused() || (FPlatformTime::Seconds() - PendingSince) >= SettleSeconds) {
			// Held still: paused since the last tick, or long enough without a new sample
			bBuildPending = false;
			BuildingFrom = PendingSource;
			Builder.Begin(MakeInput());
			bBuilding = true;
		}
	}

	if (bUserTextDirty && (FPlatformTime::Seconds() - UserTextChangedAt) >= UserTextSaveDelay) {
		FString Error;
		if (!SaveUserText(Error)) {
			UE_LOG(LogCrowdReport, Warning, TEXT("%s"), *Error);
			bUserTextDirty = false;	// Not tried every frame; the next change or closing tries again
		}
	}
}

// --- Opening and closing

void UCrowdReportSubsystem::OpenReport() {
	bWindowOpen = true;
	LoadUserText();
	if (!bBuilding && !bBuildPending && CanBuild() && (!bHasReport || IsStale())) {
		BuildReport();
	}
}

void UCrowdReportSubsystem::CloseReport() {
	bWindowOpen = false;
	// Nothing builds while nobody looks: the next open asks again if the report is stale
	bBuilding = false;
	bBuildPending = false;
	if (bUserTextDirty) {
		FString Error;
		if (!SaveUserText(Error)) {
			UE_LOG(LogCrowdReport, Warning, TEXT("%s"), *Error);
		}
	}
}

// --- Building

TOptional<UCrowdReportSubsystem::FBuildSource> UCrowdReportSubsystem::GetBuildSource() const {
	const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	if (!Replay) {
		return {};
	}
	const FReplayAgentTrack& Track = Replay->GetAgentTrack();
	FBuildSource Source;
	Source.Revision = Replay->GetRecordingRevision();
	Source.BaseSample = Track.GetBaseSample();
	Source.EndSample = Track.GetEndSample();
	Source.EndTime = Track.GetEndTime();
	Source.HeatmapsHash = CrowdReportSources::HashHeatmaps(GetWorld());
	Source.GatesHash = CrowdReportSources::HashGates(GetWorld());
	Source.AreasHash = CrowdReportSources::HashAreas(GetWorld());
	Source.CongestionLevel = GetProblemAreaCongestionLevel();
	return Source;
}

bool UCrowdReportSubsystem::CanBuild() const {
	const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	return Replay && !Replay->GetAgentTrack().IsEmpty();
}

bool UCrowdReportSubsystem::BuildReport() {
	const TOptional<FBuildSource> Source = GetBuildSource();
	if (!Source.IsSet() || !CanBuild()) {
		bBuilding = false;
		bBuildPending = false;
		return false;
	}
	RequestBuild(Source.GetValue());
	return true;
}

void UCrowdReportSubsystem::RequestBuild(const FBuildSource& Source) {
	bBuilding = false;
	bBuildPending = true;
	PendingSource = Source;
	PendingSince = FPlatformTime::Seconds();
}

float UCrowdReportSubsystem::GetProgress() const {
	return bBuilding ? Builder.GetProgress() : (bBuildPending ? 0.f : (bHasReport ? 1.f : 0.f));
}

bool UCrowdReportSubsystem::IsStale() const {
	if (!bHasReport) {
		return false;
	}
	const TOptional<FBuildSource> Now = GetBuildSource();
	return Now.IsSet() && !(Now.GetValue() == BuiltFrom);
}

bool UCrowdReportSubsystem::IsFromCurrentRecording() const {
	const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	if (!bHasReport || !Replay || Replay->GetRecordingRevision() != BuiltFrom.Revision) {
		return false;	// Restarted or loaded since
	}
	// Cut (Run from Here) or trimmed past the report's end: its last sample is gone, or its index was used again later
	const FReplayAgentTrack& Track = Replay->GetAgentTrack();
	const int32 LastSample = BuiltFrom.EndSample - 1;
	return LastSample >= Track.GetBaseSample() && LastSample < Track.GetEndSample() && Track.GetSampleTime(LastSample) == BuiltFrom.EndTime;
}

FCrowdReportInput UCrowdReportSubsystem::MakeInput() const {
	FCrowdReportInput Input;
	const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(GetWorld());
	Input.Track = Replay ? &Replay->GetAgentTrack() : nullptr;

	// One region per level of each heatmap, set up as the heatmap measures (FromHeatmapLevels: the level's height band,
	// the cells' kinds of area) and judged by its tables, as the congestion markers do. Only the set-up is taken from the
	// heatmap: the probes measure the recorded positions
	int32 Index = 0;
	for (TActorIterator<ADensityHeatmap> It(GetWorld()); It; ++It) {
		const ADensityHeatmap* Heatmap = *It;
		if (!Heatmap->Area) {
			continue;
		}
		++Index;
		FString HeatmapName;
#if WITH_EDITOR
		HeatmapName = Heatmap->GetActorLabel();
#endif
		if (HeatmapName.IsEmpty()) {
			HeatmapName = FString::Printf(TEXT("Heatmap %d"), Index);
		}
		for (FDensityLevelProbe& LevelProbe : FDensityProbe::FromHeatmapLevels(*Heatmap)) {
			FCrowdReportHeatmapRegion& HeatmapRegion = Input.HeatmapRegions.AddDefaulted_GetRef();
			HeatmapRegion.Name = HeatmapName;
			if (const FString LevelName = CrowdReportSources::GetLevelName(*Heatmap, LevelProbe.Band.LevelIndex); !LevelName.IsEmpty()) {
				HeatmapRegion.Name += TEXT(" · ") + LevelName;
			}
			HeatmapRegion.Probe = MoveTemp(LevelProbe.Probe);
			HeatmapRegion.Scales = Heatmap->Scales;
		}
	}

	// Throughput gates where they are now, recounted from the recorded positions
	Input.Gates = CrowdReportSources::MakeGates(GetWorld());

	// Density Areas and escalators where they are now, per heatmap level, each graded by the heatmap's table for its kind
	Input.Areas = CrowdReportSources::MakeAreas(GetWorld());
	Input.Params = FCrowdReportParams::FromSettings();
	Input.Params.CongestionLevel = GetProblemAreaCongestionLevel();
	Input.StationName = GetStationName();
	Input.SimulationDate = FDateTime::Now();
	return Input;
}

ECongestionLevel UCrowdReportSubsystem::GetProblemAreaCongestionLevel() const {
	// The timeline's, so the problem areas are its red bands; the project setting while the timeline's is Off
	if (const UCongestionMarkerSubsystem* Congestion = GetWorld()->GetSubsystem<UCongestionMarkerSubsystem>()) {
		if (Congestion->GetCongestionLevel() != ECongestionLevel::Off) {
			return Congestion->GetCongestionLevel();
		}
	}
	return UCrowdHeatmapSettings::Get()->CongestionLevel;
}

FString UCrowdReportSubsystem::GetStationName() const {
	const UProjectSystem* Projects = UProjectSystem::Get(GetWorld());
	if (Projects && Projects->HasOpenProject() && !Projects->GetCurrentProjectName().IsEmpty()) {
		return Projects->GetCurrentProjectName();
	}
	return GetWorld() ? UWorld::RemovePIEPrefix(GetWorld()->GetMapName()) : FString(TEXT("Station"));
}

// --- The written sections

void UCrowdReportSubsystem::MarkUserTextChanged() {
	bUserTextDirty = true;
	UserTextChangedAt = FPlatformTime::Seconds();
}

FString UCrowdReportSubsystem::GetUserTextFile() const {
	// Per user with the exported reports, one file per station or project: never next to the layout, as the team's
	// layouts (StationLayouts/) are in git and packaged
	FString Name = GetStationName();
	const UProjectSystem* Projects = UProjectSystem::Get(GetWorld());
	if (Projects && Projects->HasOpenProject() && !Projects->IsCurrentProjectStation()) {
		// Project folders may share a name: told apart by where their layout is
		const FString LayoutFile = FPaths::ConvertRelativePathToFull(Projects->GetCurrentLayoutFile()).ToLower();
		Name += FString::Printf(TEXT("_%08x"), FCrc::StrCrc32(*LayoutFile));
	}
	Name = FPaths::MakeValidFileName(Name.TrimStartAndEnd());
	if (Name.IsEmpty()) {
		Name = TEXT("Station");
	}
	return GetReportDirectory() / (Name + CrowdReportFiles::UserTextSuffix);
}

void UCrowdReportSubsystem::LoadUserText() {
	const FString File = GetUserTextFile();
	if (File == UserTextFile && !bUserTextFileUnreadable) {
		return;	// What's in memory is that file's, or newer
	}
	// Changes still waiting go to the file they were typed for
	if (bUserTextDirty && !UserTextFile.IsEmpty() && File != UserTextFile) {
		FString Error;
		if (!SaveUserText(Error)) {
			UE_LOG(LogCrowdReport, Warning, TEXT("%s"), *Error);
		}
	}
	const bool bSwitching = !UserTextFile.IsEmpty() && File != UserTextFile;
	UserTextFile = File;
	bUserTextFileUnreadable = false;
	UserTextWarning.Reset();

	if (!FPaths::FileExists(File)) {
		// Nothing written for this one yet: another station's text doesn't carry over. (Before the first open nothing
		// can have been typed.)
		if (bSwitching) {
			UserText = FCrowdReportUserText();
			bUserTextDirty = false;
		}
		return;
	}
	FString Json;
	FCrowdReportUserText Loaded;
	if (FFileHelper::LoadFileToString(Json, *File) && UserTextFromJson(Json, Loaded)) {
		UserText = MoveTemp(Loaded);
		bUserTextDirty = false;
		return;
	}
	// Unreadable (damaged, or from a newer version): left as it is, never written over, and shown
	bUserTextFileUnreadable = true;
	UserText = FCrowdReportUserText();
	bUserTextDirty = false;
	UserTextWarning = FString::Printf(TEXT("The written sections in %s couldn't be read, so they aren't shown and won't be saved over. Move the file away to start again."), *File);
	UE_LOG(LogCrowdReport, Warning, TEXT("%s"), *UserTextWarning);
}

bool UCrowdReportSubsystem::SaveUserText(FString& OutError) {
	if (UserTextFile.IsEmpty()) {
		UserTextFile = GetUserTextFile();
	}
	bUserTextDirty = false;
	if (bUserTextFileUnreadable) {
		OutError = FString::Printf(TEXT("Not saving the report's text: %s exists but couldn't be read"), *UserTextFile);
		return false;
	}

	// Nothing written and no file yet: no empty file
	const FCrowdReportUserText& T = UserText;
	const bool bEmpty = T.ExecutiveSummary.IsEmpty() && T.Assessment.IsEmpty() && T.PeakObservations.IsEmpty()
		&& T.Methodology.IsEmpty() && T.KeyFindings.IsEmpty() && T.Recommendations.IsEmpty() && T.Conclusion.IsEmpty();
	if (bEmpty && !FPaths::FileExists(UserTextFile)) {
		return true;
	}

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(UserTextFile), true);
	if (!FFileHelper::SaveStringToFile(UserTextToJson(UserText), *UserTextFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) {
		OutError = FString::Printf(TEXT("Couldn't save the report's text to %s"), *UserTextFile);
		return false;
	}
	return true;
}

namespace {
	/** The written sections' fields and their names in the file */
	template <typename TText, typename TFunc>
	void ForEachUserTextField(TText& Text, TFunc&& Func) {
		Func(TEXT("executive_summary"), Text.ExecutiveSummary);
		Func(TEXT("assessment"), Text.Assessment);
		Func(TEXT("peak_observations"), Text.PeakObservations);
		Func(TEXT("methodology"), Text.Methodology);
		Func(TEXT("key_findings"), Text.KeyFindings);
		Func(TEXT("recommendations"), Text.Recommendations);
		Func(TEXT("conclusion"), Text.Conclusion);
	}
}

FString UCrowdReportSubsystem::UserTextToJson(const FCrowdReportUserText& Text) {
	const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
	Object->SetNumberField(TEXT("version"), CrowdReportFiles::UserTextVersion);
	ForEachUserTextField(Text, [&Object](const TCHAR* Key, const FString& Value) {
		Object->SetStringField(Key, Value);
	});
	FString Json;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	FJsonSerializer::Serialize(Object, Writer);
	return Json;
}

bool UCrowdReportSubsystem::UserTextFromJson(const FString& Json, FCrowdReportUserText& OutText) {
	TSharedPtr<FJsonObject> Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid()) {
		return false;
	}
	int32 Version = 0;
	if (!Object->TryGetNumberField(TEXT("version"), Version) || Version < 1 || Version > CrowdReportFiles::UserTextVersion) {
		return false;
	}
	FCrowdReportUserText Text;
	ForEachUserTextField(Text, [&Object](const TCHAR* Key, FString& Value) {
		Object->TryGetStringField(Key, Value);
	});
	OutText = MoveTemp(Text);
	return true;
}

// --- Pictures

void UCrowdReportSubsystem::DropPictures() {
	// The window may have drawn them this frame
	for (const TPair<int32, TObjectPtr<UTexture2D>>& Thumbnail : Thumbnails) {
		ImGuiTextureLifetime::ReleaseAfterDrawn(Thumbnail.Value);
	}
	for (UTexture2D* Texture : GridTextures) {
		ImGuiTextureLifetime::ReleaseAfterDrawn(Texture);
	}
	Thumbnails.Reset();
	ThumbnailPixels.Reset();
	GridTextures.Reset();
}

UTexture2D* UCrowdReportSubsystem::RenderThumbnail(int32 ProblemIndex) {
	UReplaySnapshotSubsystem* Snapshots = GetWorld()->GetSubsystem<UReplaySnapshotSubsystem>();
	if (!Snapshots || !Report.ProblemAreas.IsValidIndex(ProblemIndex)) {
		return nullptr;
	}
	// With its pixels (the snapshot cache doesn't keep them): kept here for this report and its export
	TArray<FColor> Pixels;
	UTexture2D* Texture = Snapshots->FindOrRender(Report.ProblemAreas[ProblemIndex].ToTimelineMarker(), &Pixels);
	if (Texture) {
		Thumbnails.Add(ProblemIndex, Texture);
		if (Pixels.Num() == UReplaySnapshotSubsystem::Width * UReplaySnapshotSubsystem::Height) {
			ThumbnailPixels.Add(ProblemIndex, MoveTemp(Pixels));
		}
	}
	return Texture;
}

UTexture2D* UCrowdReportSubsystem::GetProblemThumbnail(int32 ProblemIndex) {
	if (!Report.ProblemAreas.IsValidIndex(ProblemIndex) || ProblemIndex >= MaxThumbnails) {
		return nullptr;
	}
	if (const TObjectPtr<UTexture2D>* Found = Thumbnails.Find(ProblemIndex)) {
		return *Found;
	}
	// The moment would be of another recording now (or gone)
	if (!IsFromCurrentRecording()) {
		return nullptr;
	}

	// Each new picture waits for the GPU: a few per frame, the rest come in the next frames
	if (ThumbnailFrame != GFrameCounter) {
		ThumbnailFrame = GFrameCounter;
		ThumbnailRendersThisFrame = 0;
	}
	if (ThumbnailRendersThisFrame >= MaxThumbnailRendersPerFrame) {
		return nullptr;
	}
	++ThumbnailRendersThisFrame;	// Counted even if it failed: it may still have waited for the GPU
	return RenderThumbnail(ProblemIndex);
}

UTexture2D* UCrowdReportSubsystem::GetGridTexture(int32 GridIndex) {
	if (!Report.Grids.IsValidIndex(GridIndex)) {
		return nullptr;
	}
	if (GridTextures.Num() != Report.Grids.Num()) {
		GridTextures.SetNum(Report.Grids.Num());
	}
	if (GridTextures[GridIndex]) {
		return GridTextures[GridIndex];
	}

	TArray<FColor> Pixels;
	FIntPoint Size;
	CrowdReportPictures::MakeGridPixels(Report.Grids[GridIndex], FColor(0, 0, 0, 0), Pixels, Size);
	if (Pixels.IsEmpty()) {
		return nullptr;
	}
	UTexture2D* Texture = UTexture2D::CreateTransient(Size.X, Size.Y, PF_B8G8R8A8, NAME_None,
		TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(Pixels.GetData()), Pixels.Num() * sizeof(FColor)));
	if (!Texture) {
		return nullptr;
	}
	Texture->SRGB = true;
	Texture->Filter = TF_Nearest;	// Sharp cells when drawn large
	Texture->UpdateResource();
	GridTextures[GridIndex] = Texture;
	return Texture;
}

// --- Export

FString UCrowdReportSubsystem::GetReportDirectory() {
	// As replays (UCrowdReplaySubsystem::GetReplayDirectory): the project's Saved in the editor, the user's folder in the
	// game, which can't write to its install folder
	return GIsEditor ? FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Reports"))
		: FPaths::ConvertRelativePathToFull(FString(FPlatformProcess::UserSettingsDir()) / TEXT("CrowdCrush/Reports"));
}

FString UCrowdReportSubsystem::ExportHtml(FString& OutMessage) {
	if (!bHasReport || !Report.bValid) {
		OutMessage = TEXT("No report to export yet: build it first");
		return FString();
	}
	if (!IsFromCurrentRecording()) {
		// Its pictures would show another run
		OutMessage = TEXT("This report is of an earlier recording (the simulation was restarted, a replay loaded or the recording cut since): Rebuild it to export");
		return FString();
	}

	TMap<FString, TArray<uint8>> Images;
	// Problem areas' pictures: the ones not made yet are rendered now (without the per-frame limit)
	const int32 PictureCount = FMath::Min(Report.ProblemAreas.Num(), MaxThumbnails);
	for (int32 Index = 0; Index < PictureCount; ++Index) {
		if (!ThumbnailPixels.Contains(Index)) {
			RenderThumbnail(Index);
		}
		if (const TArray<FColor>* Pixels = ThumbnailPixels.Find(Index)) {
			TArray<uint8> Png = CrowdReportPictures::EncodePng(*Pixels, FIntPoint(UReplaySnapshotSubsystem::Width, UReplaySnapshotSubsystem::Height));
			if (!Png.IsEmpty()) {
				Images.Add(CrowdReportHtml::ProblemImageKey(Report.ProblemAreas[Index].Id), MoveTemp(Png));
			}
		}
	}
	// Bottleneck pictures on white, scaled up so the browser shows sharp cells
	for (int32 GridIndex = 0; GridIndex < Report.Grids.Num(); ++GridIndex) {
		TArray<FColor> Pixels;
		FIntPoint Size;
		CrowdReportPictures::MakeGridPixels(Report.Grids[GridIndex], FColor::White, Pixels, Size);
		if (Pixels.IsEmpty()) {
			continue;
		}
		const int32 Scale = FMath::Clamp(CrowdReportFiles::ExportGridPixels / FMath::Max(Size.X, Size.Y), 1, CrowdReportFiles::MaxExportCellPixels);
		TArray<uint8> Png = CrowdReportPictures::EncodePng(Pixels, Size, Scale);
		if (!Png.IsEmpty()) {
			Images.Add(CrowdReportHtml::BottleneckImageKey(GridIndex), MoveTemp(Png));
		}
	}

	const FString Html = CrowdReportHtml::Write(Report, UserText, Images);
	const FString Directory = GetReportDirectory();
	IFileManager::Get().MakeDirectory(*Directory, true);
	FString Station = FPaths::MakeValidFileName(Report.StationName.TrimStartAndEnd());
	if (Station.IsEmpty()) {
		Station = TEXT("Report");
	}
	const FString Path = Directory / (Station + TEXT("_") + FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")) + TEXT(".html"));
	// The page declares UTF-8 and its labels have non-ASCII characters
	if (!FFileHelper::SaveStringToFile(Html, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) {
		OutMessage = FString::Printf(TEXT("Couldn't write %s"), *Path);
		return FString();
	}

	FString LaunchError;
	FPlatformProcess::LaunchURL(*(FString(TEXT("file:///")) + Path), nullptr, &LaunchError);
	OutMessage = LaunchError.IsEmpty() ? FString::Printf(TEXT("Exported to %s (opened in the browser: print it to save a PDF)"), *Path)
		: FString::Printf(TEXT("Exported to %s, but it couldn't be opened: %s"), *Path, *LaunchError);
	return Path;
}
