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
| `get_layout` | Every object: id, type, kind (block/waypoint/spawner/gate/density_area/level), location, yaw, size, name, sets, arrival_area and arrival_tolerance, gate plane size, a lift's size, stops, stop_spacing, speed and capacity (read only: place_objects and update_objects can't make or change lifts yet), a Density Area's area_type, spawner settings and steps, `from_floorplan` on walls made by File → Import floorplan; the layout bounds |
| `list_object_types` | Placeable types (Wall, Pillar, Barrier, Box, Floor, Waypoint, Throughput Gate, Spawner, imported models) with default sizes |
| `place_objects` | Places a batch (one undo step): type, location, yaw/pitch/roll, size (blocks, Density Areas), name, sets, arrival_area, arrival_tolerance, plane_size, area_type (Density Areas: walkway/stairway/queuing) |
| `update_objects` | Moves, rotates, resizes, renames (waypoints, spawners), changes sets, arrival area/tolerance, gate size or a Density Area's area_type by id (one undo step); `[x,y]` keeps the height. A rename takes every spawner step going to the point by name with it (those spawners are in the same undo step); a name another point of its kind has is an error. An item with an error changes nothing |
| `delete_objects` | By id, or every placed object (`all`) |
| `undo`, `redo` | The editor's own history |
| `configure_spawner` | Batch count, delay, spawn area, personality or `personality_mix` (`[{personality, percent}]`: a mixed crowd, percents are relative weights), steps (`walk` NAME/SET, `end`), within the editor's limits (`ASpawnerWaypoint::MaxBatchCount` etc.); returns problems and warnings |
| `list_personalities` | The shared personalities (`UCrowdPersonalityLibrary`): id, name, source asset, each trait's [min, max], walk speed, personal space; `configure_spawner` takes a name, id or `PP_*` asset name |
| `validate_layout` | Every spawner's steps: targets exist, everything is on the navmesh, and a path goes from each step's waypoints to the next |
| `simulation` | play / pause / restart (as the Simulation bar); optional `speed` 0.25–8 (the speed slider); its state has `following_recording` (true while a Run from Here in the editor still follows the recording) |
| `run_simulation` | Restarts (by default), runs N simulated seconds, pauses, returns the metrics. Answers when done; one run at a time (stopping the server ends it with an error) |
| `get_metrics` | Time, agents per spawner, each heatmap's peak density and worst Fruin level (each spot by its kind of area's table), the same per level of the station (`levels`: name, floor_z, peak_density, worst_los (the worst level of service A–F), worst_density, worst_area_type), gate counts and flow per minute, optional density grid (the densest level at each spot), `congestion_levels` (the levels the timeline's filter shows, of "D", "E", "F"; all of them when the filter is cleared) and the `congestion` spans marked on the replay timeline, one per stretch at each shown level, mildest level first (level, start, end, label, location in metres; an F stretch also lies inside an E and a D one) |
| `capture_view` | Top-down orthographic PNG of the layout (or an area), flat colours, or lit with the heatmap |
| `save_layout` | To the open project, or as a named layout (= a station; `StationLayouts/` in the editor). Refuses to save over a project layout that couldn't be loaded (`list_layouts`: `open.load_error`) unless `replace_unreadable` |
| `load_layout`, `list_layouts`, `open_project` | Named layouts, projects, opening a station / project / new project. `list_layouts`' `open.load_error`: the open project's layout couldn't be loaded |

Tool failures (bad arguments, an unknown id, the start menu showing) come back as results with `isError`, so the
agent can read them and correct itself.

### A typical session

1. `open_project` with `new_project` (or a station), wait a few seconds, `get_layout`.
2. `place_objects`: floors, walls, gantries (waypoints in a set), platform waypoints, exits, spawners, gates.
3. `configure_spawner` for each spawner: e.g. walk SET `Gantries` → walk NAME `Platform_A` → end.
4. `validate_layout`; fix problems (gaps narrower than ~0.9 m, a waypoint inside a wall, a missing floor).
5. `run_simulation` 60–120 s; read peak density, the grid's hot spots and gate flows; `capture_view` with `heatmap`.
6. Change the layout, run again, compare. `save_layout` when done.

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
- One game at a time per port: a second game window gets "port in use"; start it with another port.
