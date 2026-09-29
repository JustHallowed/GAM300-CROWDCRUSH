# CLAUDE.md

## Project

Crowd simulation of Singapore MRT stations, built in Unreal Engine 5.8 (C++ module `Gam300`).

MVP scope: AI agents, nav mesh, waypoints, density heatmap, throughput gate, runtime gizmos for placing/moving walls.

**Target: a standalone packaged `.exe`.** The simulator must run without the Unreal Editor — users edit the station layout (floors/walls/barriers) and run the crowd simulation inside the running game. Anything that only works in the editor (editor-only modules, editor utilities, placing actors in the level by hand, `WITH_EDITOR` code paths) doesn't count as done for the product; runtime features must work in a Development/Shipping `.exe`.

- Main working level: `/Game/Heatmap/Prototype1` — copy of `testCrowd` with Mass crowd spawner, 4 waypoints, density heatmap, platform nav fix. All levels are World Partition (actors in `Content/__ExternalActors__/<map path>/`).
- Other levels: `test1` (early actor-agent test), `testCrowd` (Mass spawner test), `Heatmap/HeatmapTest` (heatmap test, actor agents). Don't modify teammates' levels — duplicate into a new level instead.
- Agents: **Mass** (`ACrowdSpawner` + `UCrowdAgentProcessor`). The older actor agents (`ATestCharacter` + `ATestAIController`, Blueprint `testcharbp`) are still in `test1`/`HeatmapTest` but are legacy.
- C++: `Source/Gam300/`. Blueprints: `Content/CustomBlueprints/` (`testcharbp`, `waypointbp` = child of `AWaypoint`), `Content/CrowdCrush/` (game mode + camera pawn). Mass config: `Content/Mass/Config/DA_CrowdAgent`.

## Environment

- Claude Code runs in WSL2; the editor runs on Windows. WSL uses mirrored networking, so the editor's MCP server is reachable on `localhost:8000`.
- The editor MCP server comes from the `ModelContextProtocol` plugin. It does **not** auto-start unless *Editor Preferences → Model Context Protocol → Auto Start Server* is ticked; otherwise run `ModelContextProtocol.StartServer` in the editor console, then `/mcp` to reconnect.
- EditorToolset, LiveCodingToolset and StateTreeToolset are enabled: PIE/Simulate, logs, viewport capture, Blueprint/actor editing and Live Coding compiles are available through the MCP. Viewport captures can't see a Play session running in its own viewport — use Simulate.
- Live Coding can't apply fragment/USTRUCT layout changes or new module dependencies — those need a full build with the editor closed:
  `powershell.exe -NoProfile -Command "& 'C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat' Gam300Editor Win64 Development '-Project=C:\Users\theop\Documents\GitHub\GAM300-CROWDCRUSH\Gam300.uproject' -WaitMutex"`
- `Gam300.uproject` is shared with the team — don't enable plugins there without agreement. After merges, check its `"Plugins"` list: git has merged two new entries into one object with duplicate `"Name"` keys without reporting a conflict, which makes UBT fail and the editor exit on launch.

## Mass crowd

- `DA_CrowdAgent` traits: CrowdAgentTrait (`FCrowdAgentFragment` + transform), Movable Visualization (SkinnedMeshInstance at all LODs), LOD Collector, NavMesh Navigation, Movement, Steering, Obstacle Avoidance, Assorted Fragments.
- `ACrowdSpawner` (BeginPlay): spawns `NumberOfAgents` from `EntityConfig` at random nav points **reachable** from the spawner within `WanderRadius`, sets each agent's `MoveTarget` to `Stand` at its spawn point (otherwise Mass height smoothing pulls agents to Z=0), random 0–1 s start delay. The spawner must be placed on/near the navmesh.
- `UCrowdAgentProcessor` (auto-registered, game thread, Behavior group): same behaviour as `ATestAIController` — random `AWaypoint` ≠ current → navmesh path (mirrors `FMassNavMeshPathFollowTask::RequestPath`: `FindPath` → `FNavCorridor` → `RequestShortPath`) → stand 2–5 s → repeat. Path requests capped by `MaxPathRequestsPerFrame` (50). Waypoints re-collected every 1 s and projected onto the navmesh. Tunables under Project Settings → Mass → Processor CDOs.
- The engine's `UMassNavMeshPathFollowProcessor` (Tasks group) moves agents along the path; `UMassNavigationSmoothHeightProcessor` makes Z follow the move target.
- `testCrowd` spawns 10,000 agents in a 25 m radius (~4 p/m², unrealistically dense); `Prototype1` uses 1,000.

## Density heatmap

`ADensityHeatmap` (`Source/Gam300/Public/DensityHeatmap.h`): the `Area` box sets the measured region; agents are bilinearly splatted onto a `CellSize` grid every `UpdateInterval`, converted to people/m², written to a transient texture and projected by a downward decal using `/Game/Heatmap/M_DensityHeatmap` (deferred decal, `HeatmapTex` param → emissive/opacity).
- Counts both `AgentClass` pawns (default `ACharacter`, not player-controlled) **and all Mass entities with an `FTransformFragment`** (added by a teammate) inside the box, including its height — stacked floors in one box are summed into the same XY cell; use one heatmap per floor.
- Modes: Live (exponential smoothing, `SmoothingTime`) / Cumulative (time-average since BeginPlay or `ResetCumulative()`). Colour: Fruin walkway LOS A–F (default) or gradient up to `MaxDensity`.
- Query from BP/C++: `GetDensityAt(Location)`, `GetPeakDensity()`.
- Ticks in `TG_PostUpdateWork` and skips the Mass query while `IsProcessing()` — querying Mass during its processing phases triggers an ensure (seen in the packaged `.exe`).
- Placed in `Prototype1` and `HeatmapTest`.

## Throughput counter

`AThroughputTrigger` (`Source/Gam300/Public/ThroughputTrigger.h`): a one-way counting plane designers place across any entrance, exit or opening. It counts only Mass agents walking through it along the green arrow, which points into the plane from the side they come from. To count both directions of one opening (entry and exit), place two planes next to each other with opposite arrows.

How it works:
- The plane is a real Unreal overlap trigger (a thin box). Mass agents have no collision, so `UThroughputAgentProxyProcessor` puts an invisible sphere (the agent's Mass radius) at the feet of every agent within 1.5 m of a plane. The sphere follows the agent and is put back in a pool when the agent moves away.
- A crossing is counted when a sphere starts overlapping the plane from the arrow's side and stops overlapping it on the other side. Walking against the arrow, or turning back, never counts. Facing direction doesn't matter.
- Nothing blocks agents or changes the navmesh. The plane doesn't tick: it counts, fires `OnAgentCrossed(Trigger)` and updates its count label only when someone crosses.

Using it:
- Size it with **Plane Size** or scale so it covers the whole opening. The plane is centred on the actor.
- Read results with `GetCount` and `GetFlowRate` (people/min), or bind `OnAgentCrossed`.
- For the runtime layout editor: `SetPlaneSize(...)` resizes it, and `SetShowPlaneInGame(true)` shows the outline and arrow in the game (otherwise only the label shows).
- Placed in `Prototype1` as `ThroughputTrigger_South`.

## Level geometry and navmesh

- **Box meshes whose bottom sits below the floor are hollow to Recast**: it generates walkable navmesh *inside* them at ground level (disconnected island). Agents spawned there are invisible but still counted by the heatmap. Fix: tick **Fill Collision Underneath for Navmesh** on the mesh component and Build → Build Paths. Done in `Prototype1` (Cube, Cube2–5); **not** done in `test1`/`testCrowd`. Any new box-built station geometry needs it.
- `Prototype1` navmesh is `RuntimeGeneration = Dynamic`, so walls placed/moved at runtime cut it. Every rebuild fires `OnNavigationGenerationFinishedDelegate`; `UCrowdAgentProcessor` then re-plans walking agents' paths. `ACrowdSpawner` waits for the first build if the navmesh isn't ready at BeginPlay. Other levels are still `Static`.
- The `RecastNavMesh` actor must sit at (0,0,0) (origin aligned with the tile size), otherwise the saved navmesh is discarded and rebuilt on every load. It's an external actor — save the level with Ctrl+S after Build Paths.

## Standalone build and runtime layout editor

The runtime layout editor (merged from the `gizmo` branch) is how users build a station in the `.exe`:
- `BP_CCGameMode` (`Content/CrowdCrush/`, set as `GlobalDefaultGameMode`) → `BP_CCPawn`: free-fly camera (WASD, Q/E, arrows, mouse look), spawns the gizmo on BeginPlay, applies gizmo moves to the selected actor.
- `BP_TransformGizmo` (`Content/Mytaverse/TransformGizmo/`, third-party asset pack): runtime move/rotate/scale gizmo; only attaches to actors tagged `Selectable`.
- `ULayoutEditorSystem` (world subsystem): spawns/deletes placed objects — hard-coded types Wall, Pillar, Barrier, Box (engine basic shapes) as movable `StaticMeshActor`s tagged `LayoutObject` + `Selectable`.
- `UImGuiSystem` (tickable world subsystem, `Plugins/ImGui`): Layout Editor window (place, list, delete, save/load, Exit). Drives the Blueprint gizmo by reflection — renaming `ActivateGizmo`/`DeactivateGizmo`/`Target` in the Blueprint breaks it. Selected objects get a silhouette outline (Custom Depth + `/Game/CrowdCrush/M_SelectionOutline` on a transient post-process volume) and a name label. ImGui multi-viewports are on, so screen positions are in desktop space — offset by the main viewport's `Pos`.
- `LayoutEditorSystem` sets `bFillCollisionUnderneathForNavmesh` on placed objects so the navmesh isn't generated inside them.
- `FLayoutSaveLoad`: layouts saved as JSON in `Saved/Layouts/<name>.json`, objects stored by type name.

Packaging: `GameDefaultMap` = `/Game/Heatmap/Prototype1` (`DefaultEngine.ini`), also in `MapsToCook` (`DefaultGame.ini`). `Prototype1` stays in `/Game/Heatmap/`: moving it in the Content Browser while it wasn't open only moved its loaded actors (12 of 91) and broke the level. Development build (use `-nocompileeditor` while the editor is open — Live Coding blocks the editor target):
`& 'C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\RunUAT.bat' BuildCookRun -project=<path>\Gam300.uproject -platform=Win64 -clientconfig=Development -build -nocompileeditor -cook -stage -pak -archive -archivedirectory=C:\Users\theop\Documents\CrowdCrushBuilds -noP4 -utf8output -unattended`
First packaged 2026-09-28: builds, opens `Prototype1`, no errors/ensures, saved navmesh loads without rebuilding. Output: `CrowdCrushBuilds\Windows\Gam300.exe`.

Done 2026-09-28: Dynamic navmesh + agent re-planning, default map and cook list, test package, silhouette selection outline.

Open items for the standalone `.exe`:
1. **Hands-on test of the `.exe`** — placing walls, agents routing around them, outline/label, save/load and Exit haven't been checked by a person in the packaged build yet.
2. **Only runtime-placed objects are editable** — level geometry isn't tagged `Selectable`. Decide whether the station comes entirely from placed objects/saved layouts or level geometry must be editable too.
3. **Global game mode affects every level** (`test1`, `testCrowd`, `HeatmapTest`, `Prototype1`) unless overridden in World Settings.
4. **Check the Mytaverse gizmo pack's licence** allows shipping in the `.exe`.
5. `BP_CCPawn` and `UImGuiSystem` both handle left-click — test that gizmo drags don't also change the selection.
6. Assets loaded only by string path at runtime (e.g. `ADensityHeatmap`'s fallback `LoadObject` of `M_DensityHeatmap`, `M_SelectionOutline`) aren't guaranteed to be cooked — keep hard references (set on the placed actor) or add the folder to `DirectoriesToAlwaysCook`.

## Known problems

Status checked 2026-09-28 against the current branch (`theo-prototype-merge`).

### Legacy actor agents (`ATestAIController` / `ATestCharacter`)

Superseded by the Mass crowd, but still used by `testcharbp` in `test1` and `HeatmapTest`. Unfixed:
1. **Waypoint list grows without bound** — `Source/Gam300/Private/TestAIController.cpp:29`. `initialized` is never set to `true`, so every controller re-appends every waypoint. The list is `static`, so it persists and keeps growing across PIE sessions.
2. **Crash / hang depending on waypoint count** — `TestAIController.cpp`: 0 waypoints → `waypointList[0]` out of bounds; exactly 1 waypoint → `do/while (newTarget == currTarget)` never exits and locks the editor.
3. **Orphan `TestAIController` actors** placed directly in `test1` and `HeatmapTest` — no pawn, but still run BeginPlay/Tick and feed bug 1.
4. **No avoidance** for actor agents (`bUseRVOAvoidance = false`, plain `AAIController`). Mass agents do have avoidance.
- Minor: `EPathFollowingStatus::Type(3)` should be `EPathFollowingStatus::Moving`; `AcceptanceRadius = 1.f` too tight; `MoveToLocation` override only forwards to `Super`; `ATestCharacter::BeginPlay` calls `SpawnDefaultController()` redundantly.

### Other

- **`HeatmapTest` still contains the 100 `HeatmapTestAgent_*` test agents** (106 `testcharbp` in total) — committed by mistake; delete the `HeatmapTestAgents` outliner folder and save.
- `Gam300.Build.cs` doesn't list `AIModule` although `ATestAIController` derives from `AAIController` (currently resolved transitively). Add `InteractiveToolsFramework` only if C++ runtime gizmos are needed (the current gizmo is a Blueprint).
- `DensityHeatmap.cpp` rebuilds its Mass query every sample instead of once (minor).
- `Gam300.uproject` doesn't list the `NavCorridor` plugin (UBT warning; harmless, MassAI enables it).
- `TestLinkerComponent.cpp` debug log prints `"false"` in both branches.
- The `gizmo` branch committed a GitHub Actions runner (`actions-runner/`, incl. a ~99 MB zip) — repo bloat, probably belongs in `.gitignore`.

Fixed since the first review: broken `TestCharacter_Blueprint` external actor in `test1` (removed in `ed38afe`); missing `NavigationSystem` dependency in `Gam300.Build.cs`; deprecated Mass `ForEachEntityChunk` overload in `DensityHeatmap.cpp`; navmesh origin warning / rebuild on load in `Prototype1`.

### Dead test code

`TestMoveComp`, `TestLinkerComponent` and `TestCharMoveComp` are unused experiments (the latter two add a constant offset every tick). `ATestCharacter` uses the default `UCharacterMovementComponent`, not `UTestCharMoveComp`.

## MVP status

| Feature | Status |
|---|---|
| AI agents | Mass crowd working in `Prototype1` (1,000 agents, navmesh paths, avoidance). Legacy actor agents unfixed but unused |
| Nav mesh | Dynamic in `Prototype1` (runtime walls cut it, agents re-plan); platforms fixed |
| Waypoints | Random waypoint → wait → repeat. No routes yet (entrance → gantry → platform) |
| Density heatmap | Done — `ADensityHeatmap` counts actor + Mass agents |
| Throughput gate | Done: `AThroughputTrigger` plane (real overlap trigger with proxy spheres near planes) placed in `Prototype1` |
| Wall gizmos | Runtime layout editor (place/move/save walls in-game, silhouette outline); placed walls affect navigation. Level geometry not editable |
| Standalone `.exe` | Development build packages and runs `Prototype1`; needs a hands-on test — see standalone open items |
