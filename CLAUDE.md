# CLAUDE.md

## Project

Crowd simulation of Singapore MRT stations, built in Unreal Engine 5.8 (C++ in five project plugins plus the game module `Gam300`). MVP scope: AI agents, nav mesh, waypoints, density heatmap, throughput gate, runtime gizmos for placing/moving walls.

**Target: a standalone packaged `.exe`.** Users edit the station layout and run the crowd simulation inside the running game. Anything that only works in the editor (editor-only modules, editor utilities, placing actors by hand, `WITH_EDITOR` paths) doesn't count as done; runtime features must work in a Development/Shipping `.exe`.

Detailed notes per area: [Docs/MassCrowd.md](Docs/MassCrowd.md), [Docs/LayoutEditor.md](Docs/LayoutEditor.md), [Docs/CrowdAudio.md](Docs/CrowdAudio.md), [Docs/StationMap.md](Docs/StationMap.md), [Docs/PluginDevelopment.md](Docs/PluginDevelopment.md), [Docs/PluginMigration.md](Docs/PluginMigration.md). Keep them up to date along with this file.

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

The C++ lives in five project plugins in `Plugins/` (moved out of `Source/Gam300` on 2026-11-01): **CrowdSim** (agents, spawners and steps, waypoints, crowd settings, play/pause), **CrowdAnalytics** (heatmap, throughput), **CrowdAudio**, **StationMap** (OSM station map), **LayoutEditor** (layout editor, save/load, projects and start menu, model import, ImGui panels, the runtime navmesh/heatmap subsystems). `Gam300` is a thin game module with the automation tests. Dependencies only go one way: LayoutEditor → the other four; those four depend on nothing of ours, not even each other. How to change a plugin or make a new one: **[Docs/PluginDevelopment.md](Docs/PluginDevelopment.md)**; how the move was done and the redirects: [Docs/PluginMigration.md](Docs/PluginMigration.md).

Adding code:
- New code goes in its plugin's `Public`/`Private` with that plugin's `<MODULE>_API` macro (`CROWDSIM_API`, `LAYOUTEDITOR_API`, ...). A plain struct or free function used from another module (e.g. the tests) needs the macro too.
- A new engine module goes in that plugin's `Build.cs` (and its engine/project plugin in the `.uplugin` `"Plugins"`). CrowdSim, CrowdAnalytics, CrowdAudio and StationMap include no header of LayoutEditor or of each other. If one of them really needs another, add it to its `Build.cs` and `.uplugin`, check it can't create a cycle, and update the diagram in the migration doc.
- Moving or renaming a reflected type needs a `CoreRedirects` entry in `DefaultEngine.ini`; a moved `UDeveloperSettings` class also needs its config section renamed. `LoadObject`/`LoadClass` on a saved type path don't follow class/struct redirects: run the path through `FCoreRedirects::GetRedirectedName` (as `FromSaveStep` does).
- No new hard-coded `/Game/...` asset paths in C++ — use a `UPROPERTY` on the actor or a settings class. Existing ones are listed in the migration doc.
- A new plugin or module needs a full build with the editor closed; Live Coding can't load it.
- A new feature that fits none of the five gets its own plugin; add it to the doc's target layout.

## Feature review (required after every feature)

After implementing any feature (not for one-line fixes, questions or docs-only changes), and before reporting it as done, run two reviewers that must reach agreement:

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
- Tests (editor closed): `UnrealEditor-Cmd.exe <project path>\Gam300.uproject -ExecCmds="Automation RunTests CrowdCrush; Quit" -unattended -nullrhi -nosplash -nopause -stdout -NoSound` — 107 `CrowdCrush.*` tests.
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
- The older `ACrowdSpawner` + `UCrowdAgentProcessor` system is still compiled (Prototype1 places it; no longer in the layout editor), but the processor is switched off on purpose (`Execute` returns immediately): its agents stand still. Of the Crowd & Ambient Settings sliders only Personal space applies, and only to agents without a personality profile (Walking speed was read by the disabled processors; ST_Crowd uses the profile's WalkSpeed or the agent config default).
- Always active for every agent: `UCrowdCollisionProcessor` (hard non-overlap that never pushes an agent into a wall), `UCrowdGroundProcessor` (keeps agents on the navmesh: Z = navmesh under them, and agents the engine's movement took off it moved back onto it), the engine's path following, avoidance tuned for dense crowds. Agents are T-pose (no walk animation). Performance rules for per-frame, per-agent code: [Docs/MassCrowd.md](Docs/MassCrowd.md#performance) (only live processors registered, cheap rejects before precise tests, nothing allocated per frame).
- **Hybrid navigation** (in progress, [details](Docs/MassCrowd.md#hybrid-navigation-navmesh-in-open-areas-zonegraph-lanes-in-corridors-and-gantries-in-progress-started-2026-11-03)): `UCrowdZoneSubsystem` builds ZoneGraph lanes at runtime (the engine only does it in the editor) for corridors placed as **Lane Zone**; routes walk the navmesh and, along a zone, a clear lane going their way (keep left), as one `FNavCorridor` for the usual path follower. Geometry in `CrowdLaneRouting`. Phase 1 of 4 done and seen in Simulate (`/Game/CrowdCrush/Tests/LaneZoneTest`); agents spread over the lanes going their way by how many others' routes claimed each (`FCrowdLaneClaims`, per agent), weighed by `FCrowdLanePreference` (per agent, in `FCrowdRouteAgent`; phase 4 sets it from personality); not yet seen in the `.exe`.
  - Per zone (layout editor panel, saved in layouts, undoable and copied with the zone): **Lanes** (lines of traffic, 0 = as many as fit), **Flow** two-way / one-way / alternating (a gantry: one way at a time, switches once empty, hold before switching; rules in `CrowdZoneFlow`), **Flow mandatory** (off: agents with personality trait **Defiance** may walk against it rather than go a long way round or wait, `FCrowdLanePreference::FromPersonality`), **Max inside** (how many agents may be in it at once, a gantry 1, default 0 = no limit; others queue before its mouth as people do (each its own gap, lean to the side, reaction time and step-up speed, the impatient and brisk sometimes cutting in, all from personality) and the front one goes in next, once the one ahead is the zone's pass depth in (`ACrowdLaneZone::GetPassDepth`, a gantry object's own) and at least `EntrySpacing` (150 cm) ahead of it (`FCrowdZoneGate` keeps the shared queue, not the Throughput Gate; each agent's queuing is ST_Crowd's **Queue** state, `FQueueAtGateTask`); a queuing agent moves to another gantry of the bank it gets through sooner by more than its Patience lets it ignore (`ChooseOtherGate`); an agent let into another such zone and standing in it isn't held; a build without it drops it when re-saving a layout), **Belt speed** (escalator/travelator: `UCrowdZoneAgentProcessor` carries agents along the lane they're on, past MaxSpeed; against it they're slowed; escalator etiquette as in Singapore: the left half (rounded up) of the lanes each way stand still, the rest walk, taken by agents whose Pace × (1 − Patience) is at least Belts → `WalkerThreshold`, about 30 %; a one-lane escalator: everyone stands; standers step off walking, agents on a belt keep to their lane, and waiting at an escalator's mouth gets longer before it counts as stuck), and tilting the zone onto a ramp for escalators, or the ready-made **Escalator** objects (`ACrowdEscalator`: ramp, landings, side walls just outside its walkway, out of the navmesh, and hidden nav edges just beyond them on a hidden deck (halfway, shared, with an escalator alongside), so the navmesh ends just inside the walls, wide enough for two agents side by side, bodies at most brushing the walls; and a one-way belted zone of 2 or 1 lanes, sized by its scale from its foot), or the ready-made **Gantry** objects (`ACrowdGantry`: a one-lane zone, Max inside 1, its paddles its pass depth, one-way (accessible: wider, alternating), cabinets either side kept out of the navmesh the same way, sized by its scale about its centre). A lane's corridor portals are as wide as the zone's room (the path is on the lane): lane-wide, Mass avoidance braked agents in lanes. Lane-only zones (gantries, one-way, escalators: `CrowdZoneFlow::IsLaneOnly`) are never walked through without a lane: a route that can't take one treats the zone as closed, and Wander's path (`FCrowdPathFollowTask`, which ST_Crowd's Wander must use) goes round them ([details](Docs/MassCrowd.md)). Agents whose way is closed are routed round the zone (`FCrowdZoneQueryFilter`) or wait beside its mouth (a waiting spot per agent) and retry. Agents walk into lanes across the mouth on their own line (lane funnel); an agent stuck at a zone avoids it for 30 s; after a failed walk an agent doesn't Linger/Wander (`bLastWalkFailed`). One-way and alternating (a full switch cycle) seen in Simulate; belts and tilted zones not yet.
  - All lane tuning (lane width, wall clearance, merge length, waiting spots, stuck memory, flow timings, ...) is in Project Settings → Game → **Crowd Lanes** (`UCrowdLaneSettings`, one struct per concern in `CrowdLaneTuning.h`); add new tunables there, not as constants. The subsystem, the zone agent processor, Walk To Destination, Queue At Gate, `ACrowdLaneZone` (its pass depth) and `ACrowdEscalator` read the settings; the routing/flow logic takes the values as parameters. Ask what a flow does through `CrowdZoneFlow`'s traits (`CanTurn`, `IsDirectional`, ...), not by comparing `ECrowdLaneFlow` values.
  - `FWalkToDestinationTask::GetDependencies` declares the waypoint and zone subsystems; `ST_Crowd` stores the dependency list, so it must be recompiled and saved in the editor after such a change. **A subsystem declared as a Mass dependency must register with Mass** in its `Initialize` (`UE::Mass::Subsystems::RegisterSubsystemType`, as `UZoneGraphSubsystem` does), or Mass can't find its type and `ST_Crowd` fails to set up (seen in PIE 2026-11-06; checked by `CrowdCrush.Zones.MassDependencies`).

## Play / pause

`UCrowdSimulationSubsystem::SetPaused` is the one place pausing happens (Run Simulation bar under the 3D view). It's the engine game pause (`SetGamePaused`): world time, actors, physics and Mass all freeze, agents stay rendered.
- **Don't use `UMassSimulationSubsystem::PauseSimulation`**: it stops the representation processors and the whole crowd disappears.
- The layout editor keeps working while paused: `UImGuiSystem::IsTickableWhenPaused`; `KeepPlayerToolsRunning()` makes the pawn, the actors it owns (gizmo) and their components tick, marks the pawn's Blueprint input bindings `bExecuteWhenPaused`, and sets the player controller's `bShouldPerformFullTickWhenPaused` (protected, set by reflection) — without it the camera doesn't update.
- The navmesh still rebuilds while paused.
- **Restart Simulation** (`UCrowdSimulationSubsystem::Restart`, plus the heatmap/throughput resets in `UImGuiSystem`, as CrowdSim can't see CrowdAnalytics): removes `ASpawnerWaypoint` agents and restarts spawn timers, leaving the layout (unsaved changes too) alone. Mass removes agents' instanced meshes only while it ticks, so a restart while paused runs one frame and pauses again (`SetTimerForNextTick`), or the removed agents would stay drawn.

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

## Level geometry and navmesh

- **Box meshes whose bottom sits below the floor are hollow to Recast**: it generates an unreachable navmesh island inside them. Tick **Fill Collision Underneath for Navmesh** on box-built geometry (done in `Prototype1`; not in `testCrowd`). Layout-editor shapes get it automatically; imported models don't.
- Levels without navigation get a **Dynamic** navmesh from `URuntimeNavigationSubsystem`, sized to the layout objects; `Prototype1`'s own navmesh is Dynamic too, other levels' are Static. Runtime-placed walls cut a Dynamic navmesh.
- A level `RecastNavMesh` actor must sit at (0,0,0), otherwise the saved navmesh is discarded and rebuilt on every load. In World Partition levels it's an external actor — save with Ctrl+S after Build Paths.
- Navmesh `AgentRadius` 40 cm to match Mass agents (35 let paths through gaps agents didn't fit). Step height 35 cm.
- **Ramps from tilted slabs**: side edges under the step height act as steps and agents get stuck at the ramp's foot. Keep ramps steep, with no roll.

## Standalone build and runtime layout editor

Details (start menu, projects, layout files, model import): [Docs/LayoutEditor.md](Docs/LayoutEditor.md).
- `BP_CCGameMode` (`GlobalDefaultGameMode`, so every level) → `BP_CCPawn` (free-fly camera, gizmo; **R** switches move/rotate/scale; **1** / top-bar button: World/Local for move/rotate) + `BP_TransformGizmo` (third-party Mytaverse pack, attaches only to `Selectable` actors). `UImGuiSystem` (ImGui top bar and panels, look in `ImGuiTheme`) drives the gizmo by reflection — renaming `ActivateGizmo`/`DeactivateGizmo`/`Target`, or the gizmo's `AlignSpace`/`ActiveTransformMode`/`SetAlignSpace`, in the Blueprints breaks it.
- `ULayoutEditorSystem` places Wall, Pillar, Barrier, Box, Floor, Waypoint, Throughput Gate, Lane Zone (`ACrowdLaneZone`), Escalator (2 lanes) / (1 lane) (`ACrowdEscalator`, `ACrowdSingleLaneEscalator`: a ramp with landings and a one-way belted zone on it, sized by its scale from its foot, never narrower than its lanes need), Gantry / Gantry (accessible) (`ACrowdGantry`, `ACrowdAccessibleGantry`: a one-at-a-time zone between two cabinets, letting the next agent in at its paddles), Spawner (`ASpawnerWaypoint`) and imported models; adopts level waypoints, gates, spawners and plain `StaticMeshActor`s (as **Level** objects). The runtime navmesh/heatmap cover `GetLayoutBounds()`, which **excludes Level objects** — a level needs at least one counted object (e.g. a waypoint) for agents to walk.
- Projects: stations are the team's named layouts in `StationLayouts/` (every file there is listed in the menu, told apart by name, and opens on the empty level), in git and staged into the `.exe` by `RuntimeDependencies`; every layout saved from the editor's Save / Load dialog lands there and becomes a station; the `.exe` saves per-user copies to `%LOCALAPPDATA%/CrowdCrush/StationLayouts` (File → Revert to team layout drops a station's); old ones in `Saved/Layouts` are still listed and loaded. User projects are hub-style folders anywhere on disk (`<Name>/<Name>.ccproj` + `Layout.json` + `Layout_Models/`), listed by path in `%LOCALAPPDATA%/CrowdCrush/Projects.json`; old `Saved/Projects.json` projects are copied into `Documents/CrowdCrush Projects` at startup. `Saved/` is git-ignored and not packaged. Layout file version 12.
- Imported `.gltf`/`.glb` models (glTFRuntime, `Plugins/glTFRuntime`) are cached in `Saved/ImportedModels/` and reloaded one per frame at startup.
- **Undo / redo** (Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z, Edit menu): `ULayoutUndoRedoSystem` only watches the selection; a new way to place, delete or change unselected objects must call `RecordPlaced`/`RecordDeleting`, and a new editable setting must go in `FLayoutObjectState` (as well as save/load), or it can't be undone or copied ([details](Docs/LayoutEditor.md#undo--redo)).
- **Copy / paste** (Ctrl+C / Ctrl+V, Edit menu): `ULayoutClipboard`, built on the same `FLayoutObjectState` ([details](Docs/LayoutEditor.md#copy--paste)).

Packaging: `GameDefaultMap` and `EditorStartupMap` = `/Game/CrowdCrush/MainMenu`; `MapsToCook` lists `MainMenu`, both empty levels, `/Game/OSM/StationMap` and `Prototype1` (not in the menu any more, but the only cooked level referencing `M_DensityHeatmap`/`M_ThroughputTint`) (`DefaultGame.ini`); `DirectoriesToAlwaysCook`: `/Game/Audio`, `/Game/CustomBlueprints` (the layout editor loads `waypointbp`/`spawnerwaypointbp` by path), `/Game/Mass/Config` (spawners load `DA_CrowdAgent` by path; the `PP_*` personality profiles are only found through the asset registry), `/glTFRuntime`; `Content/UI/Fonts` (the ImGui icon font, a plain `.ttf`) and `Content/OsmData` (the OSM map database, opened by SQLite) are staged as loose files (`DirectoriesToAlwaysStageAsNonUFS`). Moving a World Partition level (e.g. `Prototype1`) while it isn't open only moves its loaded actors. **`PackageProject.bat`** (project root) packages it: asks Development or Release (= Shipping, with `-prereqs -nodebuginfo`), or takes it as an argument (`/O <folder>`, `/C` clean, `/N` dry run); output in `Packaged/<config>/Windows` (git-ignored); adds `-nocompileeditor` when the editor is open. The command it runs, by hand:
`& 'C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\RunUAT.bat' BuildCookRun -project=<path>\Gam300.uproject -platform=Win64 -clientconfig=Development -build -nocompileeditor -cook -stage -pak -archive -archivedirectory=C:\Users\theop\Documents\CrowdCrushBuilds -noP4 -utf8output -unattended`
Last packaged 2026-09-28 (opened `Prototype1`, no errors); the menu, new levels and merged features haven't been packaged yet.

Open items for the `.exe`:
1. Hands-on test of a packaged build: menu → projects, placing walls, agents routing, save/load, model import (glTFRuntime plugin loads), audio, Exit.
2. Check the Mytaverse gizmo pack's licence allows shipping.
3. `BP_CCPawn` and `UImGuiSystem` both handle left-click — check gizmo drags don't also change the selection.
4. Assets loaded only by string path at runtime (`M_DensityHeatmap` fallback, `M_SelectionOutline`) aren't guaranteed to be cooked — keep hard references or add the folder to `DirectoriesToAlwaysCook`.
5. SQLite's file layer can't open the map database read-only, so an install the user can't write to copies it (about 210 MB) to `Saved/OsmData` on first start. In Shipping that is under `%LOCALAPPDATA%`; a Development `.exe` in a read-only folder (e.g. Program Files) has `Saved` next to it, so the copy, and the map, may fail there. To check.

## Known problems

- Junbo's AI gaps (above and in [Docs/MassCrowd.md](Docs/MassCrowd.md)).
- Unstick: walking agents that stop making progress count as arrived near their waypoint or retry with a new path (Walk To Destination, 2026-11-03); standing agents (Linger) have none.
- Every session logs one `VerifyImport: Failed to find script package ... '/Script/Gam300'` warning since the plugin migration: harmless, old assets still import the now-empty module's package ([details](Docs/PluginMigration.md)).
- The editor has crashed in Slate/PropertyEditor while stopping PIE (a Details panel showing a PIE object) — not our code.
- `MI_DefaultColorway` lacks the *InstancedStaticMeshes* usage flag (warning; default material used in game).
- Minor: the `gizmo` branch committed an `actions-runner/` folder (~99 MB) that belongs in `.gitignore`.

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
| Station map (OSM) | Menu tab → street map of all of Singapore (no World Partition, loaded in tiles from eight region files, zoom to 15 km) with its 238 stations → click a station with a layout (Punggol → `MRTStation`), and back. OSM credit shown. Clicking into a station from the map and the `.exe` untested |
