# CLAUDE.md

## Project

Crowd simulation of Singapore MRT stations, built in Unreal Engine 5.8 (C++ in eight project plugins plus the game module `Gam300`). MVP scope: AI agents, nav mesh, waypoints, density heatmap, throughput gate, runtime gizmos for placing/moving walls.

**Target: a standalone packaged `.exe`.** Users edit the station layout and run the crowd simulation inside the running game. Anything that only works in the editor (editor-only modules, editor utilities, placing actors by hand, `WITH_EDITOR` paths) doesn't count as done; runtime features must work in a Development/Shipping `.exe`.

Detailed notes per area: [Docs/MassCrowd.md](Docs/MassCrowd.md), [Docs/LayoutEditor.md](Docs/LayoutEditor.md), [Docs/CrowdReplay.md](Docs/CrowdReplay.md), [Docs/CrowdAudio.md](Docs/CrowdAudio.md), [Docs/StationMap.md](Docs/StationMap.md), [Docs/LayoutAgent.md](Docs/LayoutAgent.md), [Docs/SiteImport.md](Docs/SiteImport.md), [Docs/PluginDevelopment.md](Docs/PluginDevelopment.md), [Docs/PluginMigration.md](Docs/PluginMigration.md). Keep them up to date along with this file.

### Levels

- App flow: `MainMenu` → a station (a team layout in `StationLayouts/`) or New Project, both on `/Game/CrowdCrush/EmptyStationOpenWorldNoPartition` (Basic template, 300 × 300 m floor, no World Partition), which the layout fills. Projects made before 2026-10-25 open the old `/Game/CrowdCrush/EmptyStationOpenWorld` (World Partition, landscape).
- Stations `DemoWalk` / `DemoWalkV2`: demo of junbo's AI — two spawners sending agents to each other ([details](Docs/MassCrowd.md#demo-station-demowalk)); `MRTStation`: a first MRT station.
- `/Game/Heatmap/Prototype1` (old Mass spawner + waypoints, heatmap, throughput gate), `/Game/Heatmap/Prototype2` (junbo's), `Heatmap/MetaAudio` (crowd audio test), `testCrowd` (10,000-agent Mass spawner test).
- `/Game/OSM/StationMap`: the OSM station map (no World Partition), opened from the start menu's Station Map tab ([details](Docs/StationMap.md)).
- The older levels are World Partition (actors in `Content/__ExternalActors__/<map path>/`). New levels are made **without** World Partition: a station is a few hundred metres and the simulation needs all of it loaded, and without it BeginPlay order follows placement order.
- **Stations are layouts, not levels** (the levels in `/Game/Stations` were converted and removed on 2026-10-31): build one in the layout editor (PIE) and save it under the station's name. In the editor that writes `StationLayouts/<name>.json`; commit it and it's in the menu and the `.exe`.
- Don't modify teammates' levels — duplicate into a new level instead.
- C++: `Plugins/<Plugin>/Source/<Plugin>/` (see below); `Source/Gam300/` holds only the module and the tests. Blueprints: `Content/CustomBlueprints/` (`waypointbp` = child of `AWaypoint`, `spawnerwaypointbp` = child of `ASpawnerWaypoint`, both placed by the layout editor), `Content/CrowdCrush/` (game mode, camera pawn, menu, empty levels). Mass config: `Content/Mass/Config/DA_CrowdAgent`.

## Code organisation: one plugin per feature

The C++ lives in eight project plugins in `Plugins/` (moved out of `Source/Gam300` on 2026-11-01): **CrowdSim** (agents, spawners and steps, waypoints, crowd settings, play/pause), **CrowdAnalytics** (heatmap, throughput), **CrowdAudio**, **StationMap** (OSM station map), **SiteImport** (floorplans → walls; no UI; added 2026-11-16), **CrowdReplay** (recording, the replay timeline, replay files; added 2026-11-15), **LayoutEditor** (layout editor, save/load, projects and start menu, model import, ImGui panels, the runtime navmesh/heatmap subsystems, the layout's replay track), **LayoutAgent** (MCP server for AI agents; added 2026-11-16). `Gam300` is a thin game module with the automation tests. Dependencies only go one way: LayoutAgent → LayoutEditor, CrowdSim, CrowdAnalytics, CrowdReplay (nothing depends on it but the tests); LayoutEditor → the other six; CrowdReplay → CrowdSim and CrowdAnalytics (it records and restores their state); the five base plugins (CrowdSim, CrowdAnalytics, CrowdAudio, StationMap, SiteImport) depend on nothing of ours, not even each other. How to change a plugin or make a new one: **[Docs/PluginDevelopment.md](Docs/PluginDevelopment.md)**; how the move was done and the redirects: [Docs/PluginMigration.md](Docs/PluginMigration.md).

Adding code:
- New code goes in its plugin's `Public`/`Private` with that plugin's `<MODULE>_API` macro (`CROWDSIM_API`, `LAYOUTEDITOR_API`, ...). A plain struct or free function used from another module (e.g. the tests) needs the macro too.
- A new engine module goes in that plugin's `Build.cs` (and its engine/project plugin in the `.uplugin` `"Plugins"`). CrowdSim, CrowdAnalytics, CrowdAudio, StationMap and SiteImport include no header of LayoutEditor, CrowdReplay or of each other; CrowdReplay includes none of LayoutEditor. If one of them really needs another, add it to its `Build.cs` and `.uplugin`, check it can't create a cycle, and update the diagram in the migration doc.
- Moving or renaming a reflected type needs a `CoreRedirects` entry in `DefaultEngine.ini`; a moved `UDeveloperSettings` class also needs its config section renamed. `LoadObject`/`LoadClass` on a saved type path don't follow class/struct redirects: run the path through `FCoreRedirects::GetRedirectedName` (as `FromSaveStep` does).
- No new hard-coded `/Game/...` asset paths in C++ — use a `UPROPERTY` on the actor or a settings class. Existing ones are listed in the migration doc.
- A new plugin or module needs a full build with the editor closed; Live Coding can't load it.
- A new feature that fits none of the eight gets its own plugin; add it to the doc's target layout.

## Feature review (offered after every feature)

After implementing any feature (not for one-line fixes, questions or docs-only changes), and before reporting it as done, offer a review by two reviewers that must reach agreement, and run it only on the user's go-ahead:

0. **Ask the user before running the reviewers** (AskUserQuestion). Spawn the `code-reviewer` agents only if they say yes; if they decline, report the feature without the review and say it was skipped.
1. **Spawn two `code-reviewer` agents in parallel** (`.claude/agents/code-reviewer.md`). Give each one the feature summary, the changed and new files, and its lens: **reviewer A** leads with correctness, **reviewer B** with readability and modularity.
2. **Cross-feed:** use SendMessage to give A's findings to B and B's findings to A. Each one answers agree / disagree (with evidence) / agree with change for every finding of the other, and updates its own list.
3. **Repeat step 2** with the updated lists until both agree on the same findings and verdict, up to **3 rounds**. If they still disagree after that, read the code yourself and decide, and say so in the report.
4. **Apply the agreed fixes**, rebuild, and rerun the tests. If the fixes were substantial, run one more short round with the same two reviewers on the new diff.
5. **Report** to the user: the agreed findings, what was fixed, anything left unfixed and why, and any unresolved disagreement.

## Environment

- Claude Code runs in WSL2; the editor runs on Windows. The editor's MCP server listens on Windows `127.0.0.1:8000`, reachable from WSL only with **mirrored networking** (`C:\Users\<user>\.wslconfig`: `[wsl2]` `networkingMode=mirrored`, then `wsl --shutdown`). Check with `wslinfo --networking-mode`.
- The MCP server comes from the `ModelContextProtocol` plugin. It doesn't auto-start unless *Editor Preferences → Model Context Protocol → Auto Start Server* is ticked; otherwise run `ModelContextProtocol.StartServer` in the editor console, then `/mcp` to reconnect.
- EditorToolset, LiveCodingToolset and StateTreeToolset are enabled: PIE/Simulate, logs, viewport capture, actor/asset/property editing and Live Coding compiles via the MCP. Viewport captures can't see a Play session in its own viewport — use Simulate. There's no "new level" tool: duplicate a map asset (e.g. `/Engine/Maps/Templates/Template_Default` for the Basic template), save it, then load it. `ActorTools.set_actor_transform` resets unset location/scale to identity — always pass the full transform.
- The editor throttles to ~3 fps when unfocused (*Editor Preferences → Performance → Use Less CPU when in Background*), which makes MCP `StartPIE` time out.
- Live Coding can't apply `UPROPERTY`/USTRUCT/fragment changes, new `UFUNCTION`s or new module dependencies — those need a full build with the editor closed (use the project path of the clone you're in):
  `powershell.exe -NoProfile -Command "& 'C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat' Gam300Editor Win64 Development '-Project=<project path>\Gam300.uproject' -WaitMutex"` (game target: `Gam300` instead of `Gam300Editor`).
- Tests (editor closed): `UnrealEditor-Cmd.exe <project path>\Gam300.uproject -ExecCmds="Automation RunTests CrowdCrush; Quit" -unattended -nullrhi -nosplash -nopause -stdout -NoSound` — 131 `CrowdCrush.*` tests.
- Windows Smart App Control blocks self-built DLLs (error 4551) — it must be off.
- `Gam300.uproject` is shared with the team — don't enable plugins there without agreement. After merges, check its `"Plugins"` list: git has merged two new entries into one object with duplicate `"Name"` keys without reporting a conflict, which makes UBT fail and the editor exit on launch.

## Mass crowd

Details: [Docs/MassCrowd.md](Docs/MassCrowd.md).
- **Agent AI is junbo's system** (decided 2026-10-25): `ASpawnerWaypoint` spawns a batch every `spawnDelay` (5 s) and gives each agent a list of steps (`FControllerEntry`: Floor = walk to a named/set waypoint, End = despawn; Loop and Queue are stubs), run by the StateTree `ST_Crowd` on `DA_CrowdAgent` (since 2026-11-02; `UControllerFloorProcessor` is disabled): Claim Waypoint → Walk To Destination (`FWalkToDestinationTask`) → Arrived (Release, Advance) per Floor step, Despawn at End, Retry (a pause) after a failed path, Linger/Wander by personality roll, stuck detection while walking; personality profiles (`PP_*`, set per spawner) give traits plus walking speed and personal space; debug view `crowd.debug.agents` / View → Agent debug (rings in personality colour, labels with state); waypoints register in `UWaypointHandlerSubsystem` under their `WaypointName`, or the first free `<Class>_<n>` in BeginPlay order.
  - Moving a waypoint or spawner re-routes the agents heading to it once it has stood still for 0.2 s (`MovedWaypoint` queues it; `UWaypointHandlerSubsystem::Tick` applies it). Walking agents also re-plan when the navmesh rebuilds (placed/moved walls): the subsystem bumps `GetNavVersion` at most every 0.5 s and wakes them spread over 0.5 s.
  - In the layout editor as type **Spawner**, with a step editor, a Personality dropdown (any `UCrowdPersonalityProfile` in the asset registry; saved by path, undoable) and a per-spawner pause (`bSpawningPaused`: no new batches, timer stopped; not saved in layouts, not undone); layouts (version 7+) save its steps and every waypoint's `WaypointName`, which steps target.
  - **A state that fails straight back into itself is a per-frame loop**: the Mass StateTree processor re-ticks non-Running trees every frame. Failures must go through a state that waits (Retry, Waiting for Waypoint); that loop (Walk → Root → Walk on an unreachable destination) was the 2026-11-02 performance collapse.
  - `SET` steps send each agent to a random member of a set: a waypoint's `WaypointSets` (layout editor: the point's **Sets** box), joined in BeginPlay via `AddWaypointToSet`, changed in code only with `SetWaypointSets`. Sets are per class, like names. Layout version still 8: a build older than 2026-11-07 that re-saves a layout drops its sets.
  - Known gaps: Loop/Queue steps only wait; `ANavmeshCallbackGenerator` no longer does anything. Full list in the doc.
  - Waypoint and spawner meshes must not affect navigation (a navmesh hole there strands agents): `ABaseWaypoint` turns it off in OnConstruction and BeginPlay (`spawnerwaypointbp`'s Cube had it on).
  - Everything in a Mass **const shared fragment** must be a `UPROPERTY`: `GetOrCreateConstSharedFragment` shares by a CRC of reflected properties (fixed 2026-10-25 for `FControllerStorageFragment`, where all spawners got the first spawner's steps).
  - **New agent behaviour must be checked against the replay**: Run from Here rebuilds agents from recorded fields only, so new agent state (fragment fields, StateTree instance data, handle-keyed subsystem lists), spawn set-up outside `ASpawnerWaypoint::InitAgentSteps`/`PlaceAgent`, another spawner class, random numbers not drawn from the agent's `Crowd.Random`, or animated meshes need replay work ([details](Docs/CrowdReplay.md#new-crowd-behaviour-and-the-replay)). The test `CrowdCrush.Replay.Contracts.AgentFieldsKnown` fails on an unknown field in `FCrowdAgentFragment`, `FControllerIndexFragment` or `FCrowdGroundFragment`.
- The older `ACrowdSpawner` + `UCrowdAgentProcessor` system is still compiled (Prototype1 places it; no longer in the layout editor), but the processor is switched off on purpose (`Execute` returns immediately): its agents stand still. Of the Crowd & Ambient Settings sliders only Personal space applies, and only to agents without a personality profile (Walking speed was read by the disabled processors; ST_Crowd uses the profile's WalkSpeed or the agent config default).
- Always active for every agent: `UCrowdCollisionProcessor` (hard non-overlap that never pushes an agent into a wall), `UCrowdGroundProcessor` (keeps agents on the navmesh: Z = navmesh under them, and agents the engine's movement took off it moved back onto it), the engine's path following, avoidance tuned for dense crowds. Agents are T-pose (no walk animation).

## Play / pause

`UCrowdSimulationSubsystem::SetPaused` is the one place pausing happens (Run Simulation bar under the 3D view). It's the engine game pause (`SetGamePaused`): world time, actors, physics and Mass all freeze, agents stay rendered.
- **Don't use `UMassSimulationSubsystem::PauseSimulation`**: it stops the representation processors and the whole crowd disappears.
- The layout editor keeps working while paused: `UImGuiSystem::IsTickableWhenPaused`; `KeepPlayerToolsRunning()` makes the pawn, the actors it owns (gizmo) and their components tick, marks the pawn's Blueprint input bindings `bExecuteWhenPaused`, and sets the player controller's `bShouldPerformFullTickWhenPaused` (protected, set by reflection) — without it the camera doesn't update.
- The navmesh still rebuilds while paused.
- **Simulation speed** (slider in the Simulation bar, 0.25×–8×; layout agent `simulation` `speed`): `UCrowdSimulationSubsystem::SetSpeed` sets the world's time dilation, so everything that ticks with the game speeds up together; the pawn and the actors it owns get the inverse `CustomTimeDilation` so the camera and gizmo keep real time (`BP_CCPawn`'s fly movement uses its Event Tick *Delta Seconds*, which that makes real time; a Blueprint reading *Get World Delta Seconds* would still speed up). Above 1× a frame never simulates more than `MaxSimStep` (0.1 s; bigger steps let agents skip through throughput gates), so on slow frames it runs slower than asked (`GetEffectiveSpeed`). Kept by pause and Restart, not saved.
- **Restart Simulation** (`LayoutSimulation::Restart` in LayoutEditor: `UCrowdSimulationSubsystem::Restart` plus the heatmap/throughput and replay resets, as CrowdSim can't see CrowdAnalytics; the Simulation bar and the layout agent both call it): removes `ASpawnerWaypoint` agents and restarts spawn timers, leaving the layout (unsaved changes too) alone. Mass removes agents' instanced meshes only while it ticks, so a restart while paused runs one frame and pauses again (`SetTimerForNextTick`), or the removed agents would stay drawn.

## Replay timeline

Details: [Docs/CrowdReplay.md](Docs/CrowdReplay.md). A custom recorder, not Unreal's `UDemoNetDriver` replay (that one only records replicated actors and can't run on from a past moment); the simulation isn't deterministic, so past moments are rebuilt from recorded state, never re-simulated.
- `UCrowdReplaySubsystem` (CrowdReplay) samples every spawner agent at 10 Hz (8-byte pose, state changes, identity once) while unpaused; time is simulation time (`FReplayClock`), capped at `MaxRecordedMinutes` (Project Settings → Game → Crowd Replay). Restart, a layout load and opening a project start a new recording.
- Timeline in the Simulation bar (`UImGuiSystem::DrawReplayTimeline`): click/drag pauses and shows that moment; the live crowd's `AMassVisualizer` is hidden and an `AReplayPreviewActor` (one ISM) draws the recorded agents, since Mass doesn't run while paused. **Run from Here** (`PlayFromHead`) destroys the crowd, re-creates the agents alive then (same set-up as `ASpawnerWaypoint::SpawnAgent`, StateTree from its root, Claim Waypoint keeps the restored target), restores spawner timers, then **follows the rest of the recording** up to its end (a guided run: spawners held, births and deaths as recorded, agents pulled towards their recorded positions and made again when their step or target differs for over 1 s, the layout sought as recorded) and hands over to a free run that records on; an edit at that moment, or during the guided run, drops the rest of the recording instead ([details](Docs/CrowdReplay.md#guided-run)). **Live** goes back to the end. **Play Replay** (while paused) plays the recording at the simulation speed by seeking every frame, stopping at the end; anything that edits the layout (selection, undo, paste, agent tools) stops it first, as a seek would undo the edit. Paths and time already spent waiting aren't restored.
- **Randomness is seeded**: every agent draws from its own `FCrowdAgentFragment::Random` and every spawner from its `spawnRandom`, never `FMath`. The replay records each agent's `DecisionSeed` (its stream at its last claim or release of a waypoint, or its spawn) and each spawner's stream, and Run from Here restores them. A resumed run therefore makes the same SET picks, linger and wander rolls, durations and batches; positions still drift (avoidance and timing), so it isn't bit-identical. New random choices must draw from those streams ([details](Docs/CrowdReplay.md#randomness)).
- Other state is an `IReplayTrack` registered with the subsystem: `FLayoutReplayTrack` (LayoutEditor) polls every layout object's `FLayoutObjectState` every 0.25 s plus gate counts, and seeks like undo (same actor when it exists, `SpawnObjectAt` otherwise). Level objects are never deleted by a seek. A seek that changes the layout clears undo history; one that deletes or re-creates a spawner or waypoint makes **Live** rebuild the crowd from the recording (a deleted spawner takes its live agents with it). Heatmaps: `ADensityHeatmap::AddRecordedSample`.
- Restored agents use `ASpawnerWaypoint::InitAgentSteps`/`PlaceAgent`, the same as spawning; steps are saved by path with `FControllerEntryPaths` (shared with layout files). Loading a replay reads and checks the whole file first (bounded counts, versions): a bad file changes nothing.
- **New per-agent or layout state that must survive a jump** goes in `FReplayAgentState` (recorded in `SampleAgents`, applied in `RestoreAtHead`) or `FLayoutObjectState` (including its `Serialize`), and the track's `Version` goes up — files with a newer version are refused; see the doc.
- Files: File → Save / Load Replay (`.ccreplay`, zlib) in `Saved/Replays` or `%LOCALAPPDATA%/CrowdCrush/Replays` in the `.exe`.
- Not yet checked hands-on in PIE or the `.exe`. Tests cover the data, layout, gates, heatmap, resuming real Mass agents (no StateTree tick) and file save/load; the preview mesh, hiding the visualizer and agents walking on after a resume need PIE.

## Density heatmap

`ADensityHeatmap` (`DensityHeatmap.h`): the `Area` box sets the measured region; agents are bilinearly splatted onto a `CellSize` grid every `UpdateInterval`, converted to people/m², written to a transient texture and projected by a downward decal (`/Game/Heatmap/M_DensityHeatmap`).
- Counts `AgentClass` pawns and all Mass entities with an `FTransformFragment` inside the box, including its height — stacked floors in one box are summed; use one heatmap per floor.
- Modes: Live (smoothed) / Cumulative (`ResetCumulative()`). Colour: Fruin walkway LOS A–F (default) or gradient up to `MaxDensity`. Query: `GetDensityAt(Location)`, `GetPeakDensity()`.
- Ticks in `TG_PostUpdateWork` and skips the Mass query while `IsProcessing()` — querying Mass during its processing phases triggers an ensure (seen in the `.exe`).
- Levels without one get it from `URuntimeHeatmapSubsystem` (see Standalone build).

## Throughput counter

`AThroughputTrigger` (`ThroughputTrigger.h`): a one-way counting plane across an entrance, exit or opening. Counts Mass agents crossing along the green arrow; for both directions place two planes with opposite arrows.
- A real overlap trigger: Mass agents have no collision, so `UThroughputAgentProxyProcessor` puts a pooled invisible sphere (agent radius) at the feet of every agent within 1.5 m of a plane. A crossing counts when a sphere enters from the arrow's side and leaves on the other; turning back never counts. Nothing blocks agents or changes the navmesh; the plane doesn't tick.
- Size with **Plane Size** or scale (centred on the actor). Results: `GetCount`, `GetFlowRate` (people/min), `OnAgentCrossed`. Runtime: `SetPlaneSize`, `SetShowPlaneInGame`.
- Layout editor type "Throughput Gate": see [Docs/LayoutEditor.md](Docs/LayoutEditor.md#throughput-gate-in-the-layout-editor).

## Crowd audio

Details: [Docs/CrowdAudio.md](Docs/CrowdAudio.md). Nothing is placed in levels: it starts in every Game/PIE world.
- A 2D ambience loop (`/Game/Audio/CrowdAudio`) whose loudness follows the agents near the camera (`UCrowdAudioProcessor` scores them, `UCrowdAudioSubsystem` plays it; steep power curve, so a handful of agents is near silent), plus up to 8 spatialised footstep voices on the nearest walking agents (`/Game/Audio/Footstep`), plus a world-wide space reverb measured with Visibility traces around the camera (open floor ≈ no reverb; walls add it).
- Settings: Project Settings → Game → Crowd Audio (`DefaultGame.ini`, ships in the `.exe`), deliberately not in the layout editor. Debug (not Shipping): View → Crowd audio reverb, console `crowd.audio.debug 1`. `/Game/Audio` is always cooked.
- Heard in PIE; not yet checked in the `.exe`.

## Station map (OSM)

Details: [Docs/StationMap.md](Docs/StationMap.md).
- Start menu → **Station Map** → `/Game/OSM/StationMap`, a map of the real streets of all of Singapore (`AOsmMapActor`, a port of Prof Parminder's map viewer, reading `Content/OsmData/map_extended.db` (index) and its eight region files `map_extended_region1..8.db` with `SQLiteCore`). Every station in the database (238) gets a marker, grey until a row in Project Settings → Game → **Station Map** (`UStationMapSettings`) gives it a layout by name (case and a trailing MRT/LRT/Station ignored); then clicking it opens that station (Punggol MRT → `MRTStation`). No map editing. Only Punggol MRT has a layout so far.
- The map loads in tiles on worker threads (1 km detail tiles below 3 km up, 4 km main-road tiles above; zoom 150 m–15 km towards the cursor; [details](Docs/StationMap.md#tiles)). Every query of the map database holds one lock: SQLite's Unreal file layer opens the file exclusively.
- The `.db` files are prebuilt (about 210 MB; each region under GitHub's 50 MB warning size); the tool that builds them from an `.osm` file isn't in the project.
- Back: File → **Back to Map** (asks first) or **M**, only in the station opened from the map (`UStationBrowserSubsystem`). The map has a **Back to menu** button.
- Hooks in shared code: `UMainMenuWidget::AddStationMapButton` (the button is made in C++, so `WBP_MainMenu` is unchanged), in `UImGuiSystem` the map skip plus Back to Map, and in `UProjectSystem` the binding of `UStationBrowserSubsystem::OpenStationHandler` (how a click on the map opens a station) and `NotifyStationReopening` in Revert to team layout. The `.db` files (`Content/OsmData`) are staged as loose files (`DirectoriesToAlwaysStageAsNonUFS`).

## Floorplan import (site import)

Details and the phase plan (image → DXF → phone scans → point clouds): [Docs/SiteImport.md](Docs/SiteImport.md).
- File → **Import floorplan...**: a PNG/JPG/BMP floorplan becomes ordinary **Wall** objects (centred on the origin, top of the picture towards +X), so they're edited, undone, saved as a station like hand-placed ones. The picture lies on the floor under them (`AFloorplanUnderlay`; opacity, show/hide). Scale: typed, or **Measure on the picture** (click two ends, type the length). Wall angle (detected when the picture is opened; or typed, or *Detect*) gives straight walls from a plan drawn at an angle (the turned test plan: 961 staircase walls at 0°, 55 at its angle). Settings: threshold (automatic: Otsu), invert, ignore marks, close gaps, grid cell, wall height.
- Conversion in the **SiteImport** plugin (`OccupancyGrid.h`, `FloorplanImage.h`; no UI); placing in `USiteImportSubsystem` (LayoutEditor), panel in `ImGuiSiteImport.cpp`. Generate (also a replace) and Clear are one undo step each; generated walls are tracked by undo id, so ones brought back by Ctrl+Z are replaced too, hand-placed walls never. Refused before anything changes: over 10000 walls, a plan over 2 km.
- Saved with the layout: the picture in `<name>_Reference/` next to the `.json` (like `_Models`), the settings in `Floorplan`, generated walls flagged `bFromFloorplan`, so a reopened station shows its picture and generating again replaces its walls.
- Phases 1–2 done: PDF must be exported to PNG, DWG/DXF come in Phase 3. Not yet tried on a real station plan or in the `.exe` (the underlay uses the engine material `/Engine/EngineMaterials/Widget3DPassThrough_Translucent`, loaded by `ConstructorHelpers`: check it's cooked).

## Layout agent (MCP)

Details: [Docs/LayoutAgent.md](Docs/LayoutAgent.md). An MCP server inside the running game (PIE or `.exe`), so an AI agent can build and test layouts through the layout editor: place/update/delete objects, spawner steps, validate paths, run the simulation and read metrics, top-down capture, save/open.
- Off by default: `-LayoutAgent` on the command line, console `LayoutAgent.Start`, or Project Settings → Game → Layout Agent → Auto Start. `http://localhost:8100/mcp` (the editor's own MCP is 8000); `.mcp.json` has it as `crowdcrush`.
- Our own JSON-RPC endpoint on the engine's `HTTPServer` (Epic's `ModelContextProtocol` plugin is `NoRedist`, editor-oriented). Tools use the editor's own code paths, so edits show live and undo works; metres and degrees, `location` = the point an object stands on.
- A new layout feature (object field, setting) usually also wants a field in `AgentTools::DescribeObject` and the place/update tools.

## Level geometry and navmesh

- **Box meshes whose bottom sits below the floor are hollow to Recast**: it generates an unreachable navmesh island inside them. Tick **Fill Collision Underneath for Navmesh** on box-built geometry (done in `Prototype1`; not in `testCrowd`). Layout-editor shapes get it automatically; imported models don't.
- Levels without navigation get a **Dynamic** navmesh from `URuntimeNavigationSubsystem`, sized to the layout objects; `Prototype1`'s own navmesh is Dynamic too, other levels' are Static. Runtime-placed walls cut a Dynamic navmesh.
- A level `RecastNavMesh` actor must sit at (0,0,0), otherwise the saved navmesh is discarded and rebuilt on every load. In World Partition levels it's an external actor — save with Ctrl+S after Build Paths.
- Navmesh `AgentRadius` 40 cm to match Mass agents (35 let paths through gaps agents didn't fit). Step height 35 cm.
- **Ramps from tilted slabs**: side edges under the step height act as steps and agents get stuck at the ramp's foot. Keep ramps steep, with no roll.

## Standalone build and runtime layout editor

Details (start menu, projects, layout files, model import): [Docs/LayoutEditor.md](Docs/LayoutEditor.md).
- `BP_CCGameMode` (`GlobalDefaultGameMode`, so every level) → `BP_CCPawn` (free-fly camera, gizmo; **R** switches move/rotate/scale; **1** / top-bar button: World/Local for move/rotate) + `BP_TransformGizmo` (third-party Mytaverse pack, attaches only to `Selectable` actors). `UImGuiSystem` (ImGui top bar and panels, look in `ImGuiTheme`) drives the gizmo by reflection — renaming `ActivateGizmo`/`DeactivateGizmo`/`Target`, or the gizmo's `AlignSpace`/`ActiveTransformMode`/`SetAlignSpace`, in the Blueprints breaks it.
- `ULayoutEditorSystem` places Wall, Pillar, Barrier, Box, Floor, Waypoint, Throughput Gate, Spawner (`ASpawnerWaypoint`) and imported models; adopts level waypoints, gates, spawners and plain `StaticMeshActor`s (as **Level** objects). The runtime navmesh/heatmap cover `GetLayoutBounds()`, which **excludes Level objects** — a level needs at least one counted object (e.g. a waypoint) for agents to walk.
- Projects: stations are the team's named layouts in `StationLayouts/` (every file there is listed in the menu, told apart by name, and opens on the empty level), in git and staged into the `.exe` by `RuntimeDependencies`; every layout saved from the editor's Save / Load dialog lands there and becomes a station; the `.exe` saves per-user copies to `%LOCALAPPDATA%/CrowdCrush/StationLayouts` (File → Revert to team layout drops a station's); old ones in `Saved/Layouts` are still listed and loaded. User projects are hub-style folders anywhere on disk (`<Name>/<Name>.ccproj` + `Layout.json` + `Layout_Models/`), listed by path in `%LOCALAPPDATA%/CrowdCrush/Projects.json`; old `Saved/Projects.json` projects are copied into `Documents/CrowdCrush Projects` at startup. `Saved/` is git-ignored and not packaged. Layout file version 8.
- Imported `.gltf`/`.glb` models (glTFRuntime, `Plugins/glTFRuntime`) are cached in `Saved/ImportedModels/` and reloaded one per frame at startup.
- **Undo / redo** (Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z, Edit menu): `ULayoutUndoRedoSystem` only watches the selection; a new way to place, delete or change unselected objects must call `RecordPlaced`/`RecordDeleting` or make its change inside `RecordChange`, and a new editable setting must go in `FLayoutObjectState` (as well as save/load), or it can't be undone or copied ([details](Docs/LayoutEditor.md#undo--redo)).
- **Copy / paste** (Ctrl+C / Ctrl+V, Edit menu): `ULayoutClipboard`, built on the same `FLayoutObjectState` ([details](Docs/LayoutEditor.md#copy--paste)).

Packaging: `GameDefaultMap` and `EditorStartupMap` = `/Game/CrowdCrush/MainMenu`; `MapsToCook` lists `MainMenu`, both empty levels, `/Game/OSM/StationMap` and `Prototype1` (not in the menu any more, but the only cooked level referencing `M_DensityHeatmap`/`M_ThroughputTint`) (`DefaultGame.ini`); `DirectoriesToAlwaysCook`: `/Game/Audio`, `/Game/CustomBlueprints` (the layout editor loads `waypointbp`/`spawnerwaypointbp` by path), `/Game/Mass/Config` (spawners load `DA_CrowdAgent` by path; the `PP_*` personality profiles are only found through the asset registry), `/glTFRuntime`; `Content/UI/Fonts` (the ImGui icon font, a plain `.ttf`) and `Content/OsmData` (the OSM map database, opened by SQLite) are staged as loose files (`DirectoriesToAlwaysStageAsNonUFS`). Moving a World Partition level (e.g. `Prototype1`) while it isn't open only moves its loaded actors. **`PackageProject.bat`** (project root) packages it: asks Development or Release (= Shipping, with `-prereqs -nodebuginfo`), or takes it as an argument (`/O <folder>`, `/C` clean, `/N` dry run); output in `Packaged/<config>/Windows` (git-ignored); adds `-nocompileeditor` when the editor is open. The command it runs, by hand:
`& 'C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\RunUAT.bat' BuildCookRun -project=<path>\Gam300.uproject -platform=Win64 -clientconfig=Development -build -nocompileeditor -cook -stage -pak -archive -archivedirectory=C:\Users\theop\Documents\CrowdCrushBuilds -noP4 -utf8output -unattended`
Last packaged 2026-09-28 (opened `Prototype1`, no errors); the menu, new levels and merged features haven't been packaged yet.

Open items for the `.exe`:
1. Hands-on test of a packaged build: menu → projects, placing walls, agents routing, save/load, model import (glTFRuntime plugin loads), audio, Exit.
2. Check the Mytaverse gizmo pack's licence allows shipping.
3. `BP_CCPawn` and `UImGuiSystem` both handle left-click — check gizmo drags don't also change the selection.
4. Assets loaded only by string path at runtime (`M_DensityHeatmap` fallback, `M_SelectionOutline`) aren't guaranteed to be cooked — keep hard references or add the folder to `DirectoriesToAlwaysCook`. The floorplan underlay's `/Engine/EngineMaterials/Widget3DPassThrough_Translucent` (a `ConstructorHelpers` reference, like the layout editor's engine shapes) needs the same check.
5. SQLite's file layer can't open the map database read-only, so an install the user can't write to copies it (about 210 MB) to `Saved/OsmData` on first start. In Shipping that is under `%LOCALAPPDATA%`; a Development `.exe` in a read-only folder (e.g. Program Files) has `Saved` next to it, so the copy, and the map, may fail there. To check.

## Known problems

- Junbo's AI gaps (above and in [Docs/MassCrowd.md](Docs/MassCrowd.md)).
- Unstick: walking agents that stop making progress count as arrived near their waypoint or retry with a new path (Walk To Destination, 2026-11-03); standing agents (Linger) have none.
- Every session logs one `VerifyImport: Failed to find script package ... '/Script/Gam300'` warning since the plugin migration: harmless, old assets still import the now-empty module's package ([details](Docs/PluginMigration.md)).
- The editor has crashed in Slate/PropertyEditor while stopping PIE (a Details panel showing a PIE object) — not our code.
- `MI_DefaultColorway` lacks the *InstancedStaticMeshes* usage flag (warning; default material used in game).
- Minor: `DensityHeatmap.cpp` rebuilds its Mass query every sample; the `gizmo` branch committed an `actions-runner/` folder (~99 MB) that belongs in `.gitignore`.

## MVP status

| Feature | Status |
|---|---|
| AI agents | Junbo's spawner/step system (walk to waypoints, despawn), placeable and editable in the layout editor; demo in `DemoWalk`. StateTree `ST_Crowd`; re-plans on waypoint moves and navmesh changes. No loops or queues yet; T-pose |
| Nav mesh | Dynamic (runtime navmesh in new levels, `Prototype1`); runtime walls cut it |
| Waypoints | Editable at runtime; junbo's steps target them by name or a random one of a set (e.g. gantries). No routes yet |
| Density heatmap | Done; created automatically in new levels |
| Throughput gate | Done; placeable in the layout editor |
| Crowd audio | Ambience, footstep voices, space reverb; heard in PIE, not checked in the `.exe` |
| Layout editor | Place/move/scale/save objects, level objects editable, model import, start menu with projects |
| Standalone `.exe` | Last packaged before the merges; needs a new build and hands-on test |
| Replay timeline | Records crowd, layout, gate counts; scrub back, run on from a past moment, save/load `.ccreplay`. Built and unit-tested; not yet tried in PIE or the `.exe` |
| Station map (OSM) | Menu tab → street map of all of Singapore (no World Partition, loaded in tiles from eight region files, zoom to 15 km) with its 238 stations → click a station with a layout (Punggol → `MRTStation`), and back. OSM credit shown. Clicking into a station from the map and the `.exe` untested |
| Floorplan import | Phases 1–2 of 6: floorplan picture → Wall objects (File → Import floorplan), picture on the floor, measured scale, wall angle, saved with the layout. Next: DXF, LiDAR scans |
| Layout agent (MCP) | In-game MCP server: an AI agent places/edits objects, sets up spawners, validates, runs and measures the crowd, captures a top-down view, saves. Tested (unit tests, `-game` over HTTP); not yet in the `.exe` |
