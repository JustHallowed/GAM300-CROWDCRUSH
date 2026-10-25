# Mass crowd

Summary in [CLAUDE.md](../CLAUDE.md); details here.

`DA_CrowdAgent` (`Content/Mass/Config/`) traits: CrowdAgentTrait (`FCrowdAgentFragment` + transform), Movable Visualization (SkinnedMeshInstance at all LODs), LOD Collector, NavMesh Navigation, Movement, Steering, Obstacle Avoidance, Assorted Fragments. It's the agents branch's version from before the StateTree (`8e1efd4`: crowd visualization, crowd member and navigation obstacle traits, tuned avoidance, `ObstacleDetectionDistance` 300 cm). Mass agent radius is the engine default 40 cm. Agents have no walk animation yet (T-pose).

## Agent AI: junbo's spawner/controller system (current, decided 2026-10-25)

- `ASpawnerWaypoint` spawns `batchCount` agents from `entityConfig` at its location every 5 s and gives them a list of steps (`controllers`, `FControllerEntry`): **Floor** = walk to a waypoint, **End** = despawn; **Loop** and **Queue** are stubs. Steps are run by `UControllerFloorProcessor` / `UControllerEndProcessor` etc. on top of `UBaseControllerProcessor`. Waypoints register in `UWaypointHandlerSubsystem` under their C++ class (`AWaypoint`, `ASpawnerWaypoint`; Blueprint children register under the C++ class) with auto-names `<Class>_<n>` in BeginPlay order. A step targets one by class + name (`NAME` mode) or a random one from a set (`SET` mode).
- The step list is shared with the agents as a const shared fragment (`FControllerStorageFragment`). `GetOrCreateConstSharedFragment` shares by a CRC of the **reflected** properties, so everything in it must be a `UPROPERTY` — before the 2026-10-25 fix every spawner got the first spawner's steps.
- Known issues (unfixed):
  - No re-planning: an agent plans its path once when a Floor step starts. Walls/cubes placed or moved while it walks are walked through; `UCrowdGroundProcessor` then lifts it onto the navmesh on the obstacle's top. Agents starting later path around. Fix planned: re-plan on `OnNavigationGenerationFinishedDelegate` using `FCrowdAgentFragment::PathVersion`, as `UCrowdAgentProcessor` did.
  - Floor → Floor chains break: the step change removes the old step fragment and adds the next one deferred, and Mass runs deferred Adds before Removes (`MassCommandBuffer.cpp`), so the same fragment type is added then removed and the agent stops; `bMovingToWaypoint` isn't reset either.
  - `SET` mode asserts (no sets are ever created); index overrun if the last step isn't End; `spawnDelay` ignored (`currentSpawnDelay` is initialised from the default, so always 5 s); `spawnDelayVariance`/`spawnRadius` unused (a batch spawns on one point); spawn not projected onto the navmesh; `MovedWaypoint` etc. are stubs; a target that is the agent's own spawn point fails to path and the agent stands forever; deleting a waypoint that a step names hits `FindChecked`.
  - `ASpawnerWaypoint` isn't placeable in the runtime layout editor, adopted by it, or saved in layouts, and doesn't count for `GetLayoutBounds`.
- Used in `/Game/Heatmap/Prototype2` (junbo's level) and `/Game/Stations/DemoWalk`.

## Demo level `/Game/Stations/DemoWalk`

Listed in the start menu as project *DemoWalk*. A copy of `EmptyStationOpenWorldNoPartition` with:
- Two `ASpawnerWaypoint`s 30 m apart (`SpawnerWest` at x = −15 m, `SpawnerEast` at +15 m; `DA_CrowdAgent`, 1 agent every 5 s each). Each sends its agents to the other (steps Floor, NAME mode, class `SpawnerWaypoint`, then End), so two streams walk in opposite directions and despawn on arrival (~8 agents at a time). The targets are the auto-names `SpawnerWaypoint_0` (West) / `_1` (East), which follow the order the spawners were placed in this non-World-Partition level; delete and re-place them in a different order and the targets must be swapped.
- Two `waypointbp`s 3 m beside the spawners, only so the runtime navmesh and heatmap cover the route.
- Three 2 m cubes on the route (Fill Collision Underneath ticked), adopted as Level objects.
- A station level rather than a saved layout because layouts can't store `ASpawnerWaypoint` yet.
- Setting `TInstancedStruct` fields (`FControllerEntry::Fragment`) through the MCP's `set_properties` needs Unreal's text format, e.g. `"Fragment":"/Script/Gam300.ControllerFloorFragment()"`; a JSON object is silently ignored (and `get_properties` shows the fragment as `{}` either way).

## StateTree (work in progress, not used)

`Content/Mass/Config/ST_Crowd`, C++ tasks `FChooseWaypointTask`, `FDespawnCrowdTask`; **not on `DA_CrowdAgent`**. To try it, add a Mass StateTree trait with `ST_Crowd` to a copy of `DA_CrowdAgent`. `FChooseWaypointTask` uses the spawner's `Waypoints` list, or every `AWaypoint` if it's empty; `FDespawnCrowdTask` calls `ACrowdSpawner::NotifyAgentDespawned`, which spawns a replacement (capped at `NumberOfAgents`).

## Older system: `ACrowdSpawner` + `UCrowdAgentProcessor` (processor switched off)

`UCrowdAgentProcessor::Execute` returns immediately on purpose, so `ACrowdSpawner` agents (Prototype1, the layout editor's **Crowd Spawner**) are spawned but stand still, and the Agents panel's walking speed / wait / spread / lane sliders do nothing. Kept for reference:
- `ACrowdSpawner` (BeginPlay): spawns `NumberOfAgents` from `EntityConfig` at random nav points **reachable** from the spawner within `SpawnRadius` (renamed from `WanderRadius`, `CoreRedirects` in `DefaultEngine.ini`), sets each agent's `MoveTarget` to `Stand` at its spawn point (otherwise Mass height smoothing pulls agents to Z=0), random 0–1 s start delay. Must be placed on/near the navmesh; waits for the first navmesh build if needed. Tracks its agents (`SetNumberOfAgents`, `Respawn`, deleting it removes them).
- `UCrowdAgentProcessor` (game thread, Behavior group): random `AWaypoint` ≠ current → navmesh path (mirrors `FMassNavMeshPathFollowTask::RequestPath`: `FindPath` → `FNavCorridor` → `RequestShortPath`) → stand 2–5 s → repeat. Path requests capped by `MaxPathRequestsPerFrame` (50). Waypoints re-collected every 1 s and projected onto the navmesh. Each agent walks to its own random reachable spot within `ArrivalSpread` (2 m) of the waypoint and keeps a fixed sideways lane (`ApplyLane`, up to `LaneSpread` 1.2 m). `PathVersion` bumps when the navmesh rebuilds or waypoints change; walking agents with an older path re-plan.
- Live agent settings (`UCrowdSettingsSubsystem` / `FCrowdSettings`, Agents panel): walking speed (capped by `DA_CrowdAgent` MaxSpeed 2 m/s), waiting time, arrival spread, lane spread, personal space. To add one: `UPROPERTY` on `FCrowdSettings` (user units, clamp in `SetSettings`), read it in the processor, add a control in `UImGuiSystem::DrawAgentSettingsWindow`.

## Processors that run for every agent

- `UCrowdCollisionProcessor` (after Movement): hard non-overlap — overlapping pairs are pushed apart (half each, ≤ `MaxPushPerFrame` 15 cm). Body radius = `PersonalSpace` (0.28 m, ~4 p/m²); ignores agents > 1 m apart vertically. Neighbours from `UMassNavigationSubsystem`'s obstacle grid (needs `AIModule`).
- `UCrowdGroundProcessor` (game thread, after `MassNavigationSmoothHeightProcessor` and collision): sets each agent's Z exactly to the navmesh directly under it. A navmesh path is a straight 3D line between corners, so on ramps aligned with the walking direction agents floated up to 2 m. Not smoothed — the engine pulls Z back toward the path every frame, so smoothing settles part way.
- The engine's `UMassNavMeshPathFollowProcessor` (Tasks group) moves agents along the path.
- Technical tunables (`MaxPathRequestsPerFrame`, `ArrivalDistance`, `MaxPushPerFrame`, ...): Project Settings → Mass → Processor CDOs.
- Avoidance (`DA_CrowdAgent` → Obstacle Avoidance) tuned 2026-09-29 for dense crowds: `startOfPathAvoidanceScale` 0 → 0.5, `endOfPathAvoidanceScale` 0.1 → 0.5, `obstacleSeparationStiffness` 250 → 450, `separationRadiusScale` 0.9 → 1.0 (engine defaults switch avoidance nearly off when agents start and stop, where they clumped).

## Legacy actor agents (`ATestAIController` / `ATestCharacter`, Blueprint `testcharbp`)

Still in `test1` and `HeatmapTest`; unused otherwise. Unfixed: static waypoint list grows every PIE session (`TestAIController.cpp:29`, `initialized` never set); 0 waypoints → out-of-bounds, exactly 1 → infinite loop that locks the editor; orphan `TestAIController` actors in `test1`/`HeatmapTest`; no avoidance. Minor: `EPathFollowingStatus::Type(3)` should be `Moving`; `AcceptanceRadius = 1.f` too tight; redundant `SpawnDefaultController()`. `TestMoveComp`, `TestLinkerComponent`, `TestCharMoveComp` are dead experiments.
