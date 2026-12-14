// simulation, run_simulation, get_metrics
#include "AgentTools.h"

#include "Components/BoxComponent.h"
#include "CongestionMarkerSubsystem.h"
#include "Containers/Ticker.h"
#include "CrowdAgentDiagnostics.h"
#include "CrowdAgentInspector.h"
#include "CrowdReportBuilder.h"
#include "CrowdReplaySubsystem.h"
#include "CrowdSimulationSubsystem.h"
#include "DensityHeatmap.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "LayoutAgentSettings.h"
#include "LayoutEditorSystem.h"
#include "LayoutSimulation.h"
#include "SpawnerWaypoint.h"
#include "ThroughputTrigger.h"

using namespace AgentTools;

namespace {
	// Density grid in get_metrics: smallest cell, and most cells along a side (a bigger layout gets bigger cells)
	constexpr double MinGridCell = 0.5;
	constexpr int32 MaxGridCells = 80;

	// run_simulation: a pause within this many frames of its start is an earlier paused Restart's one-frame run ending
	// (UCrowdSimulationSubsystem::Restart pauses again on the next tick), not the user
	constexpr uint64 StartupGraceFrames = 3;

	// run_simulation gives up after this many real seconds per simulated second (the game running very slowly)
	constexpr double MaxRealSecondsPerSimSecond = 20.0;

	/**
	 * The run_simulation in progress: there is at most one, as runs would restart and pause each other's crowd. One per
	 * process, not per FMcpServer: fine with the one game server (and the tests, which run one at a time)
	 */
	struct FActiveRun {
		FTSTicker::FDelegateHandle Ticker;
		FLayoutAgentToolDone Done;
	};
	TOptional<FActiveRun> ActiveRun;

	/** Ends the active run with Result. bRemoveTicker: called from outside its ticker (which otherwise returns false) */
	void FinishRun(FLayoutAgentToolResult&& Result, bool bRemoveTicker) {
		if (!ActiveRun) {
			return;
		}
		FActiveRun Run = MoveTemp(*ActiveRun);
		ActiveRun.Reset();
		if (bRemoveTicker) {
			FTSTicker::GetCoreTicker().RemoveTicker(Run.Ticker);
		}
		Run.Done(MoveTemp(Result));
	}

	/** The simulation, back on the latest moment if the replay timeline is showing the past, or null with OutError. */
	UCrowdSimulationSubsystem* GetLiveSimulation(UWorld& World, FString& OutError) {
		UCrowdSimulationSubsystem* Simulation = World.GetSubsystem<UCrowdSimulationSubsystem>();
		if (!Simulation) {
			OutError = TEXT("This level has no crowd simulation.");
			return nullptr;
		}
		if (UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(&World); Replay && Replay->IsScrubbing()) {
			// Going back to the end may delete or make again objects shown in the past
			ReleaseEditorSelection(World);
			FString Message;
			if (!Replay->ReturnToLive(Message)) {
				OutError = FString::Printf(TEXT("Couldn't leave the replay timeline: %s"), *Message);
				return nullptr;
			}
		}
		return Simulation;
	}

	/** Restart Simulation as the editor's button does. Running: no one-frame run, which would pause it again a frame later. */
	void RestartRunning(UCrowdSimulationSubsystem& Simulation) {
		Simulation.SetPaused(false);
		LayoutSimulation::Restart(Simulation);
	}

	/**
	 * The two clocks: time is the world's seconds since the level opened (it runs on over restarts); timeline_time is the replay timeline's
	 * now (its head: the end while live, the moment shown while scrubbing, the simulation's moment during a guided run), the axis the
	 * congestion spans are on (a restart begins a new recording at 0)
	 */
	void AddClocks(const UWorld& World, FJsonObject& Json) {
		Json.SetField(TEXT("time"), Number(World.GetTimeSeconds(), 2));
		if (const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(&World)) {
			Json.SetField(TEXT("timeline_time"), Number(Replay->GetHeadTime(), 2));
		}
	}

	TSharedRef<FJsonObject> DescribeState(const UWorld& World, const UCrowdSimulationSubsystem& Simulation) {
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetBoolField(TEXT("paused"), Simulation.IsPaused());
		Json->SetField(TEXT("speed"), Number(Simulation.GetSpeed(), 2));
		Json->SetField(TEXT("effective_speed"), Number(Simulation.GetEffectiveSpeed(), 2));
		AddClocks(World, *Json);
		// Run from Here in the editor: the crowd follows the recording until its end, then simulates freely
		if (const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(&World)) {
			Json->SetBoolField(TEXT("following_recording"), Replay->IsGuiding());
		}
		return Json;
	}

	TSharedRef<FJsonObject> JourneyStatsToJson(const FCrowdReportJourneyStats& Stats) {
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetNumberField(TEXT("count"), Stats.Count);
		Json->SetField(TEXT("mean"), Number(Stats.Mean, 1));
		Json->SetField(TEXT("median"), Number(Stats.Median, 1));
		Json->SetField(TEXT("p95"), Number(Stats.P95, 1));
		Json->SetField(TEXT("mean_waiting"), Number(Stats.MeanWaiting, 1));
		return Json;
	}

	/**
	 * The recording's journeys (spawn to despawn) as JSON, as the analysis report's §18 counts them: how many finished within the kept
	 * recording, are still under way or began before it, their times overall and per route (spawner to last waypoint). Also fills
	 * OutArrivedBySpawnerLabel: journeys finished per spawner, by the name it had when its agents were recorded. Null without a recording
	 */
	TSharedPtr<FJsonObject> JourneysToJson(UWorld& World, TMap<FString, int32>& OutArrivedBySpawnerLabel) {
		const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(&World);
		if (!Replay || Replay->GetAgentTrack().IsEmpty()) {
			return nullptr;
		}
		const FCrowdReportJourneys Journeys = FCrowdReportBuilder::BuildJourneys(Replay->GetAgentTrack(), FCrowdReportParams::FromSettings());

		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetNumberField(TEXT("arrived"), Journeys.Completed);
		Json->SetNumberField(TEXT("still_inside"), Journeys.StillInside);
		Json->SetNumberField(TEXT("began_before_recording"), Journeys.Partial);
		Json->SetObjectField(TEXT("times"), JourneyStatsToJson(Journeys.Overall));
		TArray<TSharedPtr<FJsonValue>> Routes;
		for (const FCrowdReportRoute& Route : Journeys.Routes) {
			TSharedRef<FJsonObject> Entry = JourneyStatsToJson(Route.Stats);
			Entry->SetStringField(TEXT("from"), Route.Origin);
			Entry->SetStringField(TEXT("to"), Route.Destination);
			Routes.Add(MakeShared<FJsonValueObject>(Entry));
			OutArrivedBySpawnerLabel.FindOrAdd(Route.Origin) += Route.Stats.Count;
		}
		Json->SetArrayField(TEXT("routes"), Routes);
		return Json;
	}

	/** The agents declared stuck since the run began: total, seconds counted, and per place the count on each kind of blocker (CrowdStuckCause). */
	TSharedRef<FJsonObject> StuckTallyToJson(const UWorld& World, const FCrowdStuckTally& Tally) {
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetNumberField(TEXT("total"), Tally.Total());
		Json->SetField(TEXT("seconds"), Number(World.GetTimeSeconds() - Tally.StartSeconds, 1));
		for (int32 Place = 0; Place < int32(ECrowdStuckPlace::Num); ++Place) {
			TSharedRef<FJsonObject> ByBlocker = MakeShared<FJsonObject>();
			for (int32 Blocker = 0; Blocker < int32(ECrowdStuckBlocker::Num); ++Blocker) {
				ByBlocker->SetNumberField(CrowdStuckCause::NameOf(ECrowdStuckBlocker(Blocker)), Tally.Get(ECrowdStuckPlace(Place), ECrowdStuckBlocker(Blocker)));
			}
			Json->SetObjectField(CrowdStuckCause::NameOf(ECrowdStuckPlace(Place)), ByBlocker);
		}
		return Json;
	}

	/** Agents, heatmaps, gates and (GridCell > 0) a density grid over the layout, in metres and people/m². */
	TSharedRef<FJsonObject> CollectMetrics(UWorld& World, const ULayoutEditorSystem& Layout, double GridCell) {
		TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		AddClocks(World, *Json);
		if (const UCrowdSimulationSubsystem* Simulation = World.GetSubsystem<UCrowdSimulationSubsystem>()) {
			Json->SetBoolField(TEXT("paused"), Simulation->IsPaused());
			Json->SetField(TEXT("speed"), Number(Simulation->GetSpeed(), 2));
			Json->SetField(TEXT("effective_speed"), Number(Simulation->GetEffectiveSpeed(), 2));
		}

		// Outcomes: arrivals from the recording, and the agents whose last walk failed (get_agents says why)
		TMap<FString, int32> ArrivedBySpawnerLabel;
		const TSharedPtr<FJsonObject> Journeys = JourneysToJson(World, ArrivedBySpawnerLabel);
		TMap<const AActor*, int32> FailingBySpawner;
		TArray<FCrowdAgentSnapshot> Agents;
		if (CrowdAgentInspector::CollectAgents(World, Agents)) {
			for (const FCrowdAgentSnapshot& Agent : Agents) {
				if (Agent.bLastWalkFailed) {
					++FailingBySpawner.FindOrAdd(Agent.Spawner.Get());
				}
			}
		}

		int32 TotalAgents = 0;
		TArray<TSharedPtr<FJsonValue>> Spawners;
		for (TActorIterator<ASpawnerWaypoint> It(&World); It; ++It) {
			TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("id"), GetObjectId(Layout, *It));
			Entry->SetNumberField(TEXT("agents"), It->GetAgentCount());
			Entry->SetNumberField(TEXT("arrived"), ArrivedBySpawnerLabel.FindRef(GetActorLabel(Layout, *It)));
			Entry->SetNumberField(TEXT("failing"), FailingBySpawner.FindRef(*It));
			TotalAgents += It->GetAgentCount();
			Spawners.Add(MakeShared<FJsonValueObject>(Entry));
		}
		Json->SetNumberField(TEXT("agents"), TotalAgents);
		Json->SetArrayField(TEXT("spawners"), Spawners);
		if (const UCrowdAgentDiagnostics* Diagnostics = World.GetSubsystem<UCrowdAgentDiagnostics>()) {
			Json->SetObjectField(TEXT("stuck"), StuckTallyToJson(World, Diagnostics->GetStuckTally()));
		}
		if (Journeys) {
			Json->SetObjectField(TEXT("journeys"), Journeys.ToSharedRef());
		}

		TArray<ADensityHeatmap*> Heatmaps;
		TArray<TSharedPtr<FJsonValue>> HeatmapValues;
		for (TActorIterator<ADensityHeatmap> It(&World); It; ++It) {
			Heatmaps.Add(*It);
			const FBox Area = It->Area->Bounds.GetBox();
			TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetField(TEXT("peak_density"), Number(It->GetPeakDensity(), 2));
			// The worst level of service of any spot, each by its kind of area's Fruin table (the layout's, View > Heatmap)
			Entry->SetStringField(TEXT("peak_level"), FString::Chr(It->GetWorstLos()));
			TArray<TSharedPtr<FJsonValue>> LevelValues;
			for (const FHeatmapLevelPeak& Peak : It->GetLevelPeaks()) {
				TSharedRef<FJsonObject> LevelEntry = MakeShared<FJsonObject>();
				if (It->GetLevels().IsValidIndex(Peak.LevelIndex)) {
					const FHeatmapLevel& Level = It->GetLevels()[Peak.LevelIndex];
					LevelEntry->SetStringField(TEXT("name"), Level.Name);
					LevelEntry->SetField(TEXT("floor_z"), Number(Level.FloorZ / CmPerMetre, 2));
				}
				LevelEntry->SetField(TEXT("peak_density"), Number(Peak.PeakDensity, 2));
				LevelEntry->SetStringField(TEXT("worst_los"), FString::Chr(Peak.WorstLos));
				LevelEntry->SetField(TEXT("worst_density"), Number(Peak.WorstDensity, 2));
				LevelEntry->SetStringField(TEXT("worst_area_type"), FString(GetFruinAreaTypeName(Peak.WorstAreaType)).ToLower());
				LevelValues.Add(MakeShared<FJsonValueObject>(LevelEntry));
			}
			Entry->SetArrayField(TEXT("levels"), LevelValues);
			Entry->SetArrayField(TEXT("area_min"), ToJson(Area.Min / CmPerMetre));
			Entry->SetArrayField(TEXT("area_max"), ToJson(Area.Max / CmPerMetre));
			HeatmapValues.Add(MakeShared<FJsonValueObject>(Entry));
		}
		Json->SetArrayField(TEXT("heatmaps"), HeatmapValues);

		TArray<AThroughputTrigger*> Gates;
		AThroughputTrigger::GetTriggers(&World, Gates);
		TArray<TSharedPtr<FJsonValue>> GateValues;
		for (const AThroughputTrigger* Gate : Gates) {
			TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("id"), GetObjectId(Layout, Gate));
			Entry->SetNumberField(TEXT("count"), Gate->GetCount());
			Entry->SetField(TEXT("flow_per_minute"), Number(Gate->GetFlowRate(), 2));
			GateValues.Add(MakeShared<FJsonValueObject>(Entry));
		}
		Json->SetArrayField(TEXT("gates"), GateValues);

		// Congestion found in the recording (the timeline's markers, one per stretch at each level shown, mildest level
		// first), on the replay's time axis
		if (UCongestionMarkerSubsystem* Congestion = World.GetSubsystem<UCongestionMarkerSubsystem>()) {
			Congestion->Update();	// Up to the last recorded sample, which its tick may not have measured yet
			TArray<TSharedPtr<FJsonValue>> LevelValues;
			for (const ECongestionLevel Level : UCongestionMarkerSubsystem::Levels) {
				if (Congestion->IsLevelShown(Level)) {
					LevelValues.Add(MakeShared<FJsonValueString>(GetCongestionLevelName(Level)));
				}
			}
			Json->SetArrayField(TEXT("congestion_levels"), LevelValues);
			TArray<TSharedPtr<FJsonValue>> CongestionValues;
			const UCrowdReplaySubsystem* Replay = UCrowdReplaySubsystem::Get(&World);
			if (const TArray<FReplayTimelineMarker>* Markers = Replay ? Replay->GetMarkers().Find(UCongestionMarkerSubsystem::MarkerSource) : nullptr) {
				const TConstArrayView<ECongestionLevel> MarkerLevels = Congestion->GetMarkerLevels();
				for (int32 Index = 0; Index < Markers->Num(); ++Index) {
					const FReplayTimelineMarker& Marker = (*Markers)[Index];
					TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
					if (MarkerLevels.Num() == Markers->Num()) {
						Entry->SetStringField(TEXT("level"), GetCongestionLevelName(MarkerLevels[Index]));
					}
					Entry->SetField(TEXT("start"), Number(Marker.Start, 1));
					Entry->SetField(TEXT("end"), Number(Marker.End, 1));
					Entry->SetStringField(TEXT("label"), Marker.Label);
					if (Marker.Focus.IsSet()) {
						Entry->SetArrayField(TEXT("location"), ToJson(Marker.Focus.GetValue() / CmPerMetre));
					}
					CongestionValues.Add(MakeShared<FJsonValueObject>(Entry));
				}
			}
			Json->SetArrayField(TEXT("congestion"), CongestionValues);
		}

		const FBox Bounds = Layout.GetLayoutBounds();
		if (GridCell > 0.0 && Bounds.IsValid && !Heatmaps.IsEmpty()) {
			// Cells over the layout, rows along X and columns along Y, each the densest heatmap's value at its centre
			const FVector2D Size(Bounds.GetSize() / CmPerMetre);
			const double Cell = FMath::Max3(GridCell, MinGridCell, FMath::Max(Size.X, Size.Y) / MaxGridCells);
			const int32 Rows = FMath::Max(1, FMath::CeilToInt32(Size.X / Cell));
			const int32 Columns = FMath::Max(1, FMath::CeilToInt32(Size.Y / Cell));
			TArray<TSharedPtr<FJsonValue>> RowValues;
			double Densest = 0.0;
			for (int32 Row = 0; Row < Rows; ++Row) {
				TArray<TSharedPtr<FJsonValue>> Cells;
				for (int32 Column = 0; Column < Columns; ++Column) {
					const FVector2D Centre = FVector2D(Bounds.Min) + FVector2D(Row + 0.5, Column + 0.5) * Cell * CmPerMetre;
					double Density = 0.0;
					// Every level of every heatmap: read in the middle of each level's height band
					for (const ADensityHeatmap* Heatmap : Heatmaps) {
						for (const HeatmapLevels::FBand& Band : Heatmap->GetLevelBands()) {
							const double BandMiddle = 0.5 * (Band.Bottom + Band.Top);
							Density = FMath::Max(Density, double(Heatmap->GetDensityAt(FVector(Centre, BandMiddle))));
						}
					}
					Densest = FMath::Max(Densest, Density);
					Cells.Add(Number(Density, 2));
				}
				RowValues.Add(MakeShared<FJsonValueArray>(Cells));
			}
			TSharedRef<FJsonObject> Grid = MakeShared<FJsonObject>();
			Grid->SetArrayField(TEXT("origin"), ToJson(FVector2D(Bounds.Min) / CmPerMetre));
			Grid->SetField(TEXT("cell"), Number(Cell, 2));
			Grid->SetStringField(TEXT("layout"), TEXT("values[row][column]: row i covers x = origin.x + i*cell, column j covers y = origin.y + j*cell"));
			Grid->SetField(TEXT("max"), Number(Densest, 2));
			Grid->SetArrayField(TEXT("values"), RowValues);
			Json->SetObjectField(TEXT("density_grid"), Grid);
		}
		return Json;
	}

	void RunSimulationTool(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		FString Action;
		Args.TryGetStringField(TEXT("action"), Action);
		if (Action != TEXT("play") && Action != TEXT("pause") && Action != TEXT("restart")) {
			Done(FLayoutAgentToolResult::Error(TEXT("'action' must be play, pause or restart.")));
			return;
		}
		double Speed = 0.0;
		const bool bSetSpeed = Args.TryGetNumberField(TEXT("speed"), Speed);
		if (bSetSpeed && (Speed < UCrowdSimulationSubsystem::MinSpeed || Speed > UCrowdSimulationSubsystem::MaxSpeed)) {
			Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("'speed' must be between %g and %g."),
				UCrowdSimulationSubsystem::MinSpeed, UCrowdSimulationSubsystem::MaxSpeed)));
			return;
		}
		if (ActiveRun) {
			Done(FLayoutAgentToolResult::Error(TEXT("A run_simulation is in progress; wait for it to answer.")));
			return;
		}
		FString Error;
		UCrowdSimulationSubsystem* Simulation = GetLiveSimulation(World, Error);
		if (!Simulation) {
			Done(FLayoutAgentToolResult::Error(Error));
			return;
		}
		if (bSetSpeed) {
			Simulation->SetSpeed(Speed);
		}
		if (Action == TEXT("restart")) {
			LayoutSimulation::Restart(*Simulation);
		} else {
			Simulation->SetPaused(Action == TEXT("pause"));
		}
		Done(FLayoutAgentToolResult::Ok(DescribeState(World, *Simulation)));
	}

	void RunTimedRunTool(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		// Arguments first: a call refused for them must not take the user off the replay timeline
		double Seconds = 0.0;
		const double MaxSeconds = ULayoutAgentSettings::Get()->MaxRunSeconds;
		if (!Args.TryGetNumberField(TEXT("seconds"), Seconds) || Seconds <= 0.0 || Seconds > MaxSeconds) {
			Done(FLayoutAgentToolResult::Error(FString::Printf(TEXT("'seconds' must be between 0 and %.0f (Project Settings > Layout Agent)."), MaxSeconds)));
			return;
		}
		bool bRestart = true;
		Args.TryGetBoolField(TEXT("restart"), bRestart);
		double GridCell = 2.0;
		Args.TryGetNumberField(TEXT("grid_cell"), GridCell);
		if (ActiveRun) {
			Done(FLayoutAgentToolResult::Error(TEXT("Another run_simulation is in progress; wait for it to answer.")));
			return;
		}
		FString Error;
		UCrowdSimulationSubsystem* Simulation = GetLiveSimulation(World, Error);
		if (!Simulation) {
			Done(FLayoutAgentToolResult::Error(Error));
			return;
		}

		if (bRestart) {
			RestartRunning(*Simulation);
		} else {
			Simulation->SetPaused(false);
		}

		// Watched from the core ticker, which also runs while the game is paused (so a user's pause is seen)
		const TWeakObjectPtr<UWorld> WeakWorld = &World;
		const double StartTime = World.GetTimeSeconds();
		const uint64 StartFrame = GFrameCounter;
		const double Deadline = FPlatformTime::Seconds() + FMath::Max(60.0, Seconds * MaxRealSecondsPerSimSecond);
		ActiveRun.Emplace();
		ActiveRun->Done = MoveTemp(Done);
		ActiveRun->Ticker = FTSTicker::GetCoreTicker().AddTicker(TEXT("LayoutAgentRun"), 0.f,
			[WeakWorld, Seconds, StartTime, StartFrame, Deadline, GridCell](float) {
				UWorld* RunWorld = WeakWorld.Get();
				ULayoutEditorSystem* RunLayout = RunWorld ? RunWorld->GetSubsystem<ULayoutEditorSystem>() : nullptr;
				UCrowdSimulationSubsystem* RunSimulation = RunWorld ? RunWorld->GetSubsystem<UCrowdSimulationSubsystem>() : nullptr;
				if (!RunLayout || !RunSimulation) {
					FinishRun(FLayoutAgentToolResult::Error(TEXT("The level was closed during the run.")), /*bRemoveTicker*/ false);
					return false;
				}
				const double Elapsed = RunWorld->GetTimeSeconds() - StartTime;
				FString Stopped;
				if (Elapsed < Seconds && RunSimulation->IsPaused()) {
					if (GFrameCounter - StartFrame <= StartupGraceFrames) {
						RunSimulation->SetPaused(false);
						return true;
					}
					Stopped = TEXT("Paused by the user before the end.");
				} else if (Elapsed < Seconds && FPlatformTime::Seconds() > Deadline) {
					Stopped = TEXT("The game ran too slowly; stopped early.");
				} else if (Elapsed < Seconds) {
					return true;
				}

				RunSimulation->SetPaused(true);
				TSharedRef<FJsonObject> Metrics = CollectMetrics(*RunWorld, *RunLayout, GridCell);
				Metrics->SetField(TEXT("simulated_seconds"), Number(Elapsed, 2));
				if (!Stopped.IsEmpty()) {
					Metrics->SetStringField(TEXT("note"), Stopped);
				}
				FinishRun(FLayoutAgentToolResult::Ok(Metrics), /*bRemoveTicker*/ false);
				return false;
			});
	}

	void RunGetMetrics(UWorld& World, ULayoutEditorSystem& Layout, const FJsonObject& Args, FLayoutAgentToolDone Done) {
		double GridCell = 0.0;
		Args.TryGetNumberField(TEXT("grid_cell"), GridCell);
		Done(FLayoutAgentToolResult::Ok(CollectMetrics(World, Layout, GridCell)));
	}
}

void AgentTools::CancelActiveRun(const FString& Reason) {
	FinishRun(FLayoutAgentToolResult::Error(Reason), /*bRemoveTicker*/ true);
}

void AgentTools::RegisterSimulationTools(FMcpServer& Server) {
	AddLayoutTool(Server, TEXT("simulation"), *FString::Printf(
		TEXT("Plays, pauses or restarts the crowd simulation (the editor's Run / Pause / Restart Simulation). restart removes every "
			"agent, restarts the spawners and resets the heatmaps, gate counts and replay recording, and keeps the pause state. "
			"Layout edits work while paused; the navmesh rebuilds then too. speed (optional, with any action) sets the simulation "
			"speed, the editor's speed slider: simulated seconds per real second, so run_simulation finishes sooner at higher speeds. "
			"Above 1 it's a maximum: a frame never simulates more than %g s, so on a slow machine it runs slower than asked "
			"(effective_speed) and gate counts stay reliable."), UCrowdSimulationSubsystem::MaxSimStep),
		*FString::Printf(TEXT(R"({"type":"object","required":["action"],"properties":{
			"action":{"type":"string","enum":["play","pause","restart"]},
			"speed":{"type":"number","minimum":%g,"maximum":%g,"description":"Simulation speed (1 = real time). Kept until changed."}
		}})"), UCrowdSimulationSubsystem::MinSpeed, UCrowdSimulationSubsystem::MaxSpeed),
		RunSimulationTool);

	AddLayoutTool(Server, TEXT("run_simulation"), *FString::Printf(
		TEXT("Runs the simulation for some simulated seconds, then pauses it and returns get_metrics (with a density grid). "
			"restart=true (default) starts a fresh crowd first, so the numbers are for this layout only. Spawners send a batch every "
			"spawn_delay seconds, so give it long enough for agents to reach the far end (60-120 s for a station). Takes about as "
			"long in real time at speed 1 (see simulation's speed); one run at a time, at most %.0f s. Stops early if the user pauses."), ULayoutAgentSettings::Get()->MaxRunSeconds),
		TEXT(R"({"type":"object","required":["seconds"],"properties":{
			"seconds":{"type":"number","exclusiveMinimum":0},
			"restart":{"type":"boolean"},
			"grid_cell":{"type":"number","description":"Density grid cell size in metres (default 2; 0 for no grid)."}
		}})"),
		RunTimedRunTool);

	AddLayoutTool(Server, TEXT("get_metrics"),
		TEXT("Reads the simulation now: time (the world's seconds, running on over restarts) and timeline_time (the replay timeline's now, "
			"the axis congestion spans are on: a restart begins it again at 0), whether it's paused, agents per spawner (agents now, arrived = journeys it finished within the "
			"kept replay recording (its last minutes: older ones drop out), matched by the spawner's name then, failing = whose last walk failed: get_agents says why), stuck (agents declared stuck since the run began or a restart: total, seconds, and "
			"for each place (in_keep_clear = inside a place agents queue or pass: a gantry's, escalator's or one-way zone's strip, a lift lobby; near_keep_clear = "
			"within Dwell's keep-clear distance of one, e.g. a zone's mouth; open_floor) the count by what was in the way: oncoming, same_way, crossing, standing, nothing = no agent, a wall or the path), journeys (from the replay recording, as the analysis report: "
			"arrived, still_inside, began_before_recording, times overall and per route from spawner to last waypoint: count, mean, median, "
			"p95, mean_waiting, in seconds), each heatmap's peak density (people/m², with "
			"peak_level = the worst Fruin level of service A-F of any spot, each judged by its kind of area's table (walkway, stairway "
			"for escalators, queuing for Density Areas marked so); E and F are crowded; and per level of the station in "
			"'levels': name, floor_z, peak_density, worst_los, worst_density, worst_area_type), each gate's count and flow per minute, congestion (the stretches of "
			"the recording where the worst spot stayed at or above congestion_level, the editor's timeline markers: start and end "
			"in seconds on the replay timeline, a label with the peak, location = the worst spot in metres), and optionally a "
			"density grid over the layout (grid_cell metres; the densest level at each spot) to find hot spots."),
		TEXT(R"({"type":"object","properties":{
			"grid_cell":{"type":"number","description":"Density grid cell size in metres; 0 or absent for no grid."}
		}})"),
		RunGetMetrics);
}
