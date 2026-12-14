# Layout agent (MCP server in the game)

The **LayoutAgent** plugin lets an AI agent (Claude Code, or any MCP client) build and test station layouts in the
running game: place and edit objects, set up spawners, run the crowd, read density and throughput, look at the
layout from above, and save it. It works in PIE and in the packaged `.exe`, and drives the same layout editor the
user sees, so every change shows up live and can be undone with Ctrl+Z.

## Starting it

The server is off unless asked for. It listens on `http://localhost:8100/mcp` (localhost only).

- **Command line**: `-LayoutAgent` (port: `-LayoutAgentPort=<n>`), e.g. `CrowdCrush.exe -LayoutAgent`.
- **Console**: `LayoutAgent.Start [port]` / `LayoutAgent.Stop` (in PIE, the PIE window's console).
- **Always**: Project Settings → Game → **Layout Agent** → *Auto Start* (`DefaultGame.ini`, ships in the `.exe`).

The log says `Layout agent MCP server listening on http://localhost:8100/mcp`. It doesn't use 8000, which is the
editor's own MCP server (the `ModelContextProtocol` plugin, for editing the project rather than playing it).

**Connecting Claude Code:** the project's `.mcp.json` has a `crowdcrush` entry for it. Start the game with the server
on, then run `/mcp` in Claude Code to (re)connect. The server survives opening projects and going back to the menu,
but not quitting the game or stopping PIE: reconnect after restarting.

## Tools

Units are metres and degrees. Z is up. An object's `location` is the point it stands on (bottom centre), as the
layout editor places things. Objects are referred to by `id` (their list name, e.g. `Wall_3`); waypoints and spawners
also by their `name` (what spawner steps target).

| Tool | What it does |
|---|---|
| `get_layout` | Every object: id, type, kind (block/waypoint/spawner/gate/density_area/lane_zone/escalator/gantry/lift/level), location, yaw, size, name, sets, arrival_area and arrival_tolerance, gate plane size, a lane zone's (escalator's, gantry's) flow, flow_fixed, flow_mandatory, lanes, effective_lanes, belt_speed, max_hold, max_inside, accessible (an escalator's runs_down and min_width), a lift's stops, stop_spacing, speed, capacity and rear_door_stops, a Density Area's area_type, spawner settings and steps, `from_floorplan` on objects made by File → Import floorplan; the layout bounds; live state: a lift's `lobbies` and `live` (cabin phase, stop, target, height, called_from, requested, queued and boarding per stop, riders), a gantry's or alternating zone's `live` (inside, gate_load, queued, way, turning) |
| `list_object_types` | Placeable types (Wall, Pillar, Barrier, Box, Floor, Waypoint, Throughput Gate, Lane Zone, Escalator, Gantry, Lift, Density Area, Spawner, imported models) with default sizes; `default_size` also for the types whose size is their scale (lane zones, escalators, gantries, lifts, Density Areas: their spawn scale) |
| `place_objects` | Places a batch (one undo step): type, location, yaw/pitch/roll, size (blocks, Density Areas; lane zones, escalators, gantries and lifts: their scale in metres, an escalator's run, width and rise from its foot), name, sets, arrival_area, arrival_tolerance, plane_size, area_type (Density Areas: walkway/stairway/queuing), a zone's flow (not escalators: `runs_down`), flow_mandatory, lanes, belt_speed, max_hold, max_inside, a lift's stops, stop_spacing, speed, rear_door_stops. Zone and lift settings are given before BeginPlay, so lanes and links are first built with them; values are clamped as in the panel. Without a size, an object is its type's own size (a Lane Zone 10 × 3 m) |
| `update_objects` | Moves, rotates, resizes, renames (waypoints, spawners), changes sets, arrival area/tolerance, gate size, a Density Area's area_type, or any zone or lift setting above by id (one undo step); `[x,y]` keeps the height. A rename takes every spawner step going to the point by name with it (those spawners are in the same undo step); a name another point of its kind has is an error. An item with an error changes nothing |
| `fit_floor` | Fits the level's default platform (a new station's 300 × 300 m floor, kind `level`) to the placed objects' footprint plus `margin` m (default 5) a side, keeping its thickness and top; `id` picks another of the level's own floors (a placed floor is resized with `update_objects`). One undo step. The server's instructions tell the agent to call it once a new station's layout is finished (asked for to keep navmesh recalculation short; not measured yet: the runtime navmesh already covers only the layout plus 10 m, `URuntimeNavigationSubsystem::FitBoundsToLayout`) |
| `heatmap_settings` | Reads or sets View → Heatmap (saved with the layout, not undoable): the Fruin `tables` per kind of area, `levels` (or `detect_levels`), `color_scale`, `max_density`, `mode`, `smoothing_time`, `cell_size` (m), `show_areas` |
| `navmesh_settings` | Reads or sets the navmesh refinement (not saved with the layout, not undoable, as in its panel): `max_slope` (up to `generated_slope`), `default_tolerance` m, `category_tolerances` {category: m}, `clear_category_tolerances`; applied at once as the panel's Apply (`building` while the navmesh rebuilds). The panel picks up the change. The tolerances apply only to obstacles registered with `UNavRefinementSubsystem::RegisterObstacle`, which nothing does yet: only `max_slope` changes anything |
| `import_floorplan` | File → Import floorplan's Simple view: `open` (a `.dxf` or picture; relative to `Floorplans/`; a drawing is set up by itself, a picture gets its wall angle measured), `status`, `set_scale` (a picture's `metres_per_pixel`, also on `open`), `set_up`, `set_floor` (a floor's height and shift), `line_up_floors`, `generate` (one undo step; refused while the timeline shows the past), `clear`. Each returns the areas, findings (ok/check/missing, the fix and `area_index`; the agent can fix floor heights and shifts, areas and levels by `set_up`, layers and units only in the panel), what it will make per floor and `generated_count`; `generate` also the spawners without steps; `generate` adds `floor_warning` when the layout now reaches past the level's default floor (call `fit_floor` again) |
| `delete_objects` | By id, or every placed object (`all`) |
| `undo`, `redo` | The editor's own history; `changed`, `added` (made again: new ids) and `deleted` ids, by comparing the layout before and after |
| `configure_spawner` | Batch count, delay, spawn area, personality or `personality_mix` (`[{personality, percent}]`: a mixed crowd, percents are relative weights), steps (`walk` NAME/SET, `end`), within the editor's limits (`ASpawnerWaypoint::MaxBatchCount` etc.); returns problems and warnings |
| `list_personalities` | The shared personalities (`UCrowdPersonalityLibrary`): id, name, source asset, each trait's [min, max], walk speed, personal space; `configure_spawner` takes a name, id or `PP_*` asset name |
| `validate_layout` | Every spawner's steps: targets exist, everything is on the navmesh, every lift's lobbies are on it (within its link's snap: a raised floor over a lobby fills down to the ground and cuts it off), and each step's waypoints can be reached from the previous step's as **each of the spawner's personalities plans a route** (a typical agent of each, able and disabled where the profile has both: `UBaseControllerProcessor::ExplainPath`, its own cost search, so blocked kinds of zone, mandatory flows and lifts count; a plain navmesh path crossed a lift's link and passed layouts whose disabled agents were stuck). A route that rides a lift is a warning (whether the lift works is only seen in a run). `navmesh_rebuilding` is also true (with a warning) while dirty areas are queued; agents that never use the same kinds of zone are checked once together, at most 64 (start, target) pairs a step (a warning says when more were skipped); `slope_regions`: how many slopes the navmesh refinement found; `blocking_slopes`: those the max slope blocks (id, angle, area m², location), so a route cut off by one can be matched to it |
| `get_agents` | What the crowd is doing now (`CrowdAgentInspector::CollectAgents`): per agent id, spawner, personality, disabled / hurried, location, speed, ST_Crowd state, step and target, distance to its destination, `last_failure` (why its last walk failed: `UCrowdAgentDiagnostics`, noted by Walk To Destination; reason, text, seconds ago, where, count), retry, queued / at a gantry, the zones its route takes lanes in and avoids, its lift ride; counts by state, spawner and failure reason. Filters: spawner, personality, state, `failed_only`, a box; `limit` |
| `explain_route` | The route an agent would plan between two objects or points (`[x, y, z]`: the height picks the floor) (`UBaseControllerProcessor::ExplainPath`; changes nothing, claims no lanes): length, `cost_seconds`, the zones it runs along (way, against flow, kinds), the lift it rides; not reached: `failure`, `problem` (a blocked kind of zone, a mandatory flow, or a navmesh that doesn't connect: it searches again without the agent's blocked zones and ignoring zone rules to tell), `ends_at`. For a `personality` (able and disabled), each of a `spawner`'s, or none; `include_points` |
| `simulation` | play / pause / restart (as the Simulation bar); optional `speed` 0.25–8 (the speed slider); its state has `following_recording` (true while a Run from Here in the editor still follows the recording) |
| `run_simulation` | Restarts (by default), runs N simulated seconds, pauses, returns the metrics. Answers when done; one run at a time (stopping the server ends it with an error) |
| `get_metrics` | Time (`time`: the world's, on over restarts; `timeline_time`: the replay timeline's now, the axis congestion spans are on), agents per spawner (with `arrived`: journeys it finished in the recording, and `failing`: agents whose last walk failed), `journeys` (from the replay recording by `FCrowdReportBuilder::BuildJourneys`, one walk over the agents, no density pass; `arrived` counts journeys finished within the kept recording, matched by the spawner's name when recorded: arrived, still inside, began before the recording, times overall and per route: count, mean, median, p95, mean waiting), each heatmap's peak density and worst Fruin level (each spot by its kind of area's table), the same per level of the station (`levels`: name, floor_z, peak_density, worst_los (the worst level of service A–F), worst_density, worst_area_type), gate counts and flow per minute, optional density grid (the densest level at each spot), `congestion_levels` (the levels the timeline's filter shows, of "D", "E", "F"; all of them when the filter is cleared) and the `congestion` spans marked on the replay timeline, one per stretch at each shown level, mildest level first (level, start, end, label, location in metres; an F stretch also lies inside an E and a D one) |
| `capture_view` | Top-down orthographic PNG of the layout (or an area), flat colours, or lit with the heatmap. `navmesh`: the walkable navmesh tinted cyan (other nav areas amber) and lift lobbies as white dots, drawn over the picture on the CPU from the navmesh's polygons (`CaptureOverlay`: each pixel tinted once, by the highest polygon over it; tested on a plain pixel buffer); `z_range` [min, max] m: one floor (every part wholly above max hidden by its own bounds, so put max below the next slab; the navmesh drawn only between the heights). `agents`: `mesh` (as rendered, every floor's), `personality` / `state` / `failing` (the crowd's mesh hidden, each agent a dot in its colour, only `z_range`'s floor; `agents_legend` [{meaning, color}]; state: riding and queuing by the lift's and queues' word, the rest by the ST_Crowd state names in `CrowdAgentInspector`; refused while the timeline shows the past; if the crowd can't be read the mesh stays, with a `warning`) or `none`. `heatmap` lays over the flat colours what showing the heatmap changes in the lit scene (two lit captures at the default exposure, with and without it: `CaptureOverlay::LayChangedOver`, so floorplan pictures and glowing parts stay out); `exposure` (default 7 stops brighter, a fixed exposure: the darkroom-lit station seen from above was black) for `lit` pictures |
| `get_log` | The game log's recent lines (`FLayoutAgentLogBuffer`, an output device on `GLog` keeping the last 4000 while the server runs, or from the first call without one): seconds ago, category, verbosity, text; filters `min_verbosity`, `categories`, `contains`, `since_seconds`, `limit` |
| `query_navmesh` | Per point `[x, y, z]` (up to 50): `on_navmesh` (within 0.25 m across), the nearest navmesh point on its floor (1.5 m up or down) within `radius` and its nav area, and with `from` whether it's reachable by the plain shortest path and how far |
| `save_layout` | To the open project, or as a named layout (= a station; `StationLayouts/` in the editor). Refuses to save over a project layout that couldn't be loaded (`list_layouts`: `open.load_error`) unless `replace_unreadable` |
| `load_layout`, `list_layouts`, `open_project` | Named layouts, projects, opening a station / project / new project. `list_layouts`' `open.load_error`: the open project's layout couldn't be loaded |

Tool failures (bad arguments, an unknown id, the start menu showing) come back as results with `isError`, so the
agent can read them and correct itself.

### A typical session

1. `open_project` with `new_project` (or a station), wait a few seconds, `get_layout`.
2. `place_objects`: floors, walls, gantries, escalators, platform waypoints, exits, spawners, gates (or `import_floorplan`
   `open` → read the findings → `generate`, then give the spawners steps).
3. `configure_spawner` for each spawner: e.g. walk SET `Gantries` → walk NAME `Platform_A` → end.
4. `fit_floor`: the 300 × 300 m default platform shrinks to the layout.
5. `validate_layout`; fix problems (gaps narrower than ~0.9 m, a waypoint inside a wall, a missing floor, a disabled
   agent's only way through a standard gantry); `explain_route` shows one route in full.
6. `run_simulation` 60–120 s; read peak density, the grid's hot spots and gate flows; `capture_view` with `heatmap`.
   Agents that don't arrive: `get_agents` (`failed_only`, by spawner) says what they are doing and why their last walk
   failed.
7. Change the layout, run again, compare (`fit_floor` again if you built outside the floor). `save_layout` when done.

Example prompt: *"Open a new project called Concourse Test. Build a 40 × 20 m concourse with an entrance at the west
end, three fare gantries across the middle and two platform stairs at the east end. Send 4 people every 2 seconds
through a random gantry to a random stair. Run it for 90 s and tell me where it gets crowded, then try to improve it."*

## How it works

- `ULayoutAgentServer` (`UGameInstanceSubsystem`, private header) binds `/mcp` on the engine's `HTTPServer` module
  (POST: JSON-RPC; GET/DELETE: 405) and refuses requests whose `Origin` isn't localhost (`FMcpServer::IsAllowedOrigin`:
  web pages). Listeners are started before the router is asked for, or a port already in use isn't noticed. HTTPServer serves requests on the
  game thread from the core ticker, which keeps running while the game is paused, so tools touch actors directly.
- `FMcpServer` is the protocol: `initialize`, `ping`, `tools/list`, `tools/call`; notifications get 202. No sessions
  and no server-sent events: every request gets one JSON response. A tool may answer later (`run_simulation` watches
  the simulation from the core ticker), and the HTTP response waits for it.
- The tools (`Private/Tools/`, registered in `LayoutAgentTools.cpp`; `AddLayoutTool` refuses calls while the start menu
  shows) only call what the editor itself uses: `ULayoutEditorSystem::SpawnObjectAt` /
  `DeleteObject` / `SetBlockSize`, `ULayoutUndoRedoSystem::RecordPlaced` / `RecordDeleting` / `RecordChange`,
  `FLayoutSaveLoad`, `UProjectSystem`, `LayoutSimulation::Restart`, `UImGuiSystem::ReleaseSelection` before deleting
  or loading. A new layout feature therefore usually needs only a new tool, or a field in `DescribeObject` and the
  place/update tools.
- `capture_view` spawns a temporary `ASceneCapture2D` (orthographic, looking down) and reads its render target back, so
  it works in the `.exe` and with no editor viewport. Base colour by default (clear, no lighting); the heatmap decal
  only shows in the lit scene.

## Known gaps

- Not checked yet in a packaged `.exe` (the game target builds; tests and a standalone `-game` run pass).
- Two points can't swap names in one `update_objects` call (each new name is checked against the names in use before
  any is applied): rename one to a spare name first.
- Imported models can be placed once imported, but the agent can't import a model file.
- `import_floorplan` covers the Simple view only: layer roles, filters, picking areas or section levels by hand and a
  picture's scale stay in the panel (All settings).
- One game at a time per port: a second game window gets "port in use"; start it with another port.
