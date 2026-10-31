# Mass crowd

Summary in [CLAUDE.md](../CLAUDE.md); details here.

`DA_CrowdAgent` (`Content/Mass/Config/`) traits: CrowdAgentTrait (`FCrowdAgentFragment` + transform), Movable Visualization (SkinnedMeshInstance at all LODs), LOD Collector, NavMesh Navigation, Movement, Steering, Obstacle Avoidance, Assorted Fragments. It's the agents branch's version from before the StateTree (`8e1efd4`: crowd visualization, crowd member and navigation obstacle traits, tuned avoidance, `ObstacleDetectionDistance` 300 cm). Mass agent radius is the engine default 40 cm. Agents have no walk animation yet (T-pose).

## Agent AI: junbo's spawner/controller system (current, decided 2026-10-25)

- `ASpawnerWaypoint` spawns `batchCount` agents from `entityConfig` (default `DA_CrowdAgent`, loaded in BeginPlay) at its location every `spawnDelay` s and gives them a list of steps (`controllers`, `FControllerEntry`): **Floor** = walk to a waypoint, **End** = despawn; **Loop** and **Queue** are stubs. Steps are run by `UControllerFloorProcessor` / `UControllerEndProcessor` etc. on top of `UBaseControllerProcessor`. Waypoints register in `UWaypointHandlerSubsystem` (`ABaseWaypoint::BeginPlay`) under their C++ class (`AWaypoint`, `ASpawnerWaypoint`; Blueprint children register under the C++ class) and their `WaypointName`, or, if that's empty or taken, the first free `<Class>_<n>` in BeginPlay order. A step targets one by class + name (`NAME` mode) or a random one from a set (`SET` mode).
- The step list is shared with the agents as a const shared fragment (`FControllerStorageFragment`). `GetOrCreateConstSharedFragment` shares by a CRC of the **reflected** properties, so everything in it must be a `UPROPERTY` — before the 2026-10-25 fix every spawner got the first spawner's steps.
- Fixed 2026-10-26 for the layout editor: Floor → Floor chains keep the fragment (Mass runs deferred Adds before Removes, `MassCommandBuffer.cpp`, so removing and re-adding it lost it); a missing target (deleted waypoint, empty set) makes the agent wait instead of asserting; past the last step the agent is destroyed; names freed by a deletion are reused instead of overwriting a live one; `spawnDelay` is used; a deleted spawner removes its agents; an agent already at its target (its own spawner, the same waypoint twice) finishes the step instead of standing forever; an unreachable target is retried every 0.5 s, not every frame, and `agentStore` no longer gains the agent every frame (an agent is listed under its current target only; `FCrowdAgentFragment::TargetWaypoint`).
- A spawner with a walk step that has no target yet (just added with "Add step") spawns nothing (`HasWalkWithoutTarget`): those agents would keep the empty step and wait forever, since agents keep the steps they spawned with.
- Moved targets (2026-10-30): a waypoint or spawner that has stood still for `ABaseWaypoint::SettleTime` (0.2 s) at a new position calls `MovedWaypoint`, which only queues it; `UControllerFloorProcessor::Execute` then stops the agents heading there and gives them a path to the new position. Waypoints don't tick while paused, so a move made then applies 0.2 s after Play. A layout load respawns waypoints instead of moving them, so it doesn't go through this.
- Known issues (unfixed):
  - No re-planning: an agent plans its path once when a Floor step starts. Walls/cubes placed or moved while it walks are walked through; `UCrowdGroundProcessor` then lifts it onto the navmesh on the obstacle's top. Agents starting later path around. Fix planned: re-plan on `OnNavigationGenerationFinishedDelegate` using `FCrowdAgentFragment::PathVersion`, as `UCrowdAgentProcessor` did.
  - Nothing creates waypoint sets, so `SET` steps find nothing; spawn points (random within `spawnLength` x `spawnWidth` m, turned and scaled with the spawner) not projected onto the navmesh; `spawnDelayVariance` isn't in the layout editor or saved in layouts.
  - Agents already walking keep the steps they spawned with (edits in the layout editor apply to new batches).
- Used in `/Game/Heatmap/Prototype2` (junbo's level), `/Game/Stations/DemoWalk` and `DemoWalkV2`.
## Demo level `/Game/Stations/DemoWalk`

Listed in the start menu as project *DemoWalk*. A copy of `EmptyStationOpenWorldNoPartition` with:
- Two `ASpawnerWaypoint`s 30 m apart (`SpawnerWest` at x = −15 m, `SpawnerEast` at +15 m; `DA_CrowdAgent`, 1 agent every 5 s each). Each sends its agents to the other (steps Floor, NAME mode, class `SpawnerWaypoint`, then End), so two streams walk in opposite directions and despawn on arrival (~8 agents at a time). The targets are the auto-names `SpawnerWaypoint_0` (West) / `_1` (East), which follow the order the spawners were placed in this non-World-Partition level; delete and re-place them in a different order and the targets must be swapped.
- Two `waypointbp`s 3 m beside the spawners, added so the runtime navmesh and heatmap cover the route (no longer needed: spawners now count for `GetLayoutBounds`).
- Three 2 m cubes on the route (Fill Collision Underneath ticked), adopted as Level objects.
- A station level rather than a saved layout: made before layouts stored `ASpawnerWaypoint` (version 7). Planned: ship it as a built-in layout instead.
- Setting `TInstancedStruct` fields (`FControllerEntry::Fragment`) through the MCP's `set_properties`: `"fragment":{"_structType":"/Script/Gam300.ControllerFloorFragment"}` works.

## Demo level `/Game/Stations/DemoWalkV2`

A copy of `DemoWalk` whose spawners are `spawnerwaypointbp` (the Blueprint the layout editor places) instead of the bare C++ class, with explicit `WaypointName`s `SpawnerWest` / `SpawnerEast` that the steps target, so the targets no longer depend on placement order. Everything else as in `DemoWalk`.

## StateTree (work in progress, not used)

`Content/Mass/Config/ST_Crowd`, C++ tasks `FChooseWaypointTask`, `FDespawnCrowdTask`; **not on `DA_CrowdAgent`**. To try it, add a Mass StateTree trait with `ST_Crowd` to a copy of `DA_CrowdAgent`. `FChooseWaypointTask` uses the spawner's `Waypoints` list, or every `AWaypoint` if it's empty; `FDespawnCrowdTask` calls `ACrowdSpawner::NotifyAgentDespawned`, which spawns a replacement (capped at `NumberOfAgents`).

## Older system: `ACrowdSpawner` + `UCrowdAgentProcessor` (processor switched off)

`UCrowdAgentProcessor::Execute` returns immediately on purpose, so `ACrowdSpawner` agents (Prototype1; no longer in the layout editor, whose **Spawner** is now `ASpawnerWaypoint`) are spawned but stand still, and the Crowd & Ambient Settings wait / spread / lane sliders do nothing (walking speed is used by `UControllerFloorProcessor`). Kept for reference:
- `ACrowdSpawner` (BeginPlay): spawns `NumberOfAgents` from `EntityConfig` at random nav points **reachable** from the spawner within `SpawnRadius` (renamed from `WanderRadius`, `CoreRedirects` in `DefaultEngine.ini`), sets each agent's `MoveTarget` to `Stand` at its spawn point (otherwise Mass height smoothing pulls agents to Z=0), random 0–1 s start delay. Must be placed on/near the navmesh; waits for the first navmesh build if needed. Tracks its agents (`SetNumberOfAgents`, `Respawn`, deleting it removes them).
- `UCrowdAgentProcessor` (game thread, Behavior group): random `AWaypoint` ≠ current → navmesh path (mirrors `FMassNavMeshPathFollowTask::RequestPath`: `FindPath` → `FNavCorridor` → `RequestShortPath`) → stand 2–5 s → repeat. Path requests capped by `MaxPathRequestsPerFrame` (50). Waypoints re-collected every 1 s and projected onto the navmesh. Each agent walks to its own random reachable spot within `ArrivalSpread` (2 m) of the waypoint and keeps a fixed sideways lane (`ApplyLane`, up to `LaneSpread` 1.2 m). `PathVersion` bumps when the navmesh rebuilds or waypoints change; walking agents with an older path re-plan.
- Live agent settings (`UCrowdSettingsSubsystem` / `FCrowdSettings`, Crowd & Ambient Settings panel): walking speed (capped by `DA_CrowdAgent` MaxSpeed 2 m/s), waiting time, arrival spread, lane spread, personal space. To add one: `UPROPERTY` on `FCrowdSettings` (user units, clamp in `SetSettings`), read it in the processor, add a control in `UImGuiSystem::DrawCrowdSettingsWindow`.

## Processors that run for every agent

- `UCrowdCollisionProcessor` (after Movement): hard non-overlap — overlapping pairs are pushed apart (half each, ≤ `MaxPushPerFrame` 15 cm). Body radius = `PersonalSpace` (0.28 m, ~4 p/m²); ignores agents > 1 m apart vertically. Neighbours from `UMassNavigationSubsystem`'s obstacle grid (needs `AIModule`).
- `UCrowdGroundProcessor` (game thread, after `MassNavigationSmoothHeightProcessor` and collision): sets each agent's Z exactly to the navmesh directly under it. A navmesh path is a straight 3D line between corners, so on ramps aligned with the walking direction agents floated up to 2 m. Not smoothed — the engine pulls Z back toward the path every frame, so smoothing settles part way.
- The engine's `UMassNavMeshPathFollowProcessor` (Tasks group) moves agents along the path.
- Technical tunables (`MaxPathRequestsPerFrame`, `ArrivalDistance`, `MaxPushPerFrame`, ...): Project Settings → Mass → Processor CDOs.
- Avoidance (`DA_CrowdAgent` → Obstacle Avoidance) tuned 2026-09-29 for dense crowds: `startOfPathAvoidanceScale` 0 → 0.5, `endOfPathAvoidanceScale` 0.1 → 0.5, `obstacleSeparationStiffness` 250 → 450, `separationRadiusScale` 0.9 → 1.0 (engine defaults switch avoidance nearly off when agents start and stop, where they clumped).
