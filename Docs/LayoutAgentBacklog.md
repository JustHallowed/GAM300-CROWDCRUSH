# Layout agent: validation fixes and debugging tools (backlog, 2026-12-09)

Found by building a test station with every layout-agent tool (project **MCP Validation**, `Documents/CrowdCrush Projects`,
saved 2026-12-09): concourse at 0 m (gantries one-way, reversed and accessible; barriers; a lane zone; a throughput gate),
an up and a down escalator (11 × 2 × 6 m) and a lift at (21, −7) between floors, a platform slab at 6 m with waypoints
`PlatA` / `PlatB` (set `Platform`), spawners `Entrance` (mixed: Commuter 60, Elderly 25, Disabled 15), `Train`
(paused), `AccessTest` (Disabled only, paused) and waypoints `Exit` and `PaidSide`.

Code: `Plugins/LayoutAgent/Source/LayoutAgent/Private/Tools/` (tool groups registered in `LayoutAgentTools.cpp`), tests
`CrowdCrush.LayoutAgent.*` in `Source/Gam300/Private/Tests/CrowdCrushTests.cpp`, doc [LayoutAgent.md](LayoutAgent.md).
Build and test commands: CLAUDE.md → Environment. Every new tool: description, schema, a test, a row in LayoutAgent.md.

## A. Validation fixes

- [x] **A1. Validate each spawner's route as its agents plan it.** `validate_layout` checks plain navmesh paths only. A
  disabled agent avoids standard gantries and escalators (`FCrowdPersonality::BlockedZones`); a layout whose only
  step-free way is a lift that doesn't work passed (14 Disabled agents never reached `PlatA` in 100 s). For every
  personality a spawner can give (its personality or mix), run the agent's own path search
  (`UBaseControllerProcessor::RequestPath` with `FCrowdRoutePreference`, `FCrowdAgentCostFilter`, lift links) from the
  spawner through each step; report "Disabled agents from Entrance can't reach PlatA: <reason>".
  *Done 2026-12-09*: `ExplainPath` per typical agent of each personality (able and disabled); routes that ride a lift are
  warnings. In MCP Validation it now reports the disabled agents' missing way up.
- [x] **A2. Validation sees the navmesh refinement's blockers.** With `navmesh_settings max_slope 20` the escalators
  were cut off (nobody reached the platform) and `validate_layout` still said ok. Its path query must use a filter that
  excludes the Null area `ANavRefinementBlocker` boxes make, and wait while blockers are being placed.
  *Done 2026-12-09*: the likely cause was that the plain path crossed the lift's navmesh link, which no agent route may do
  (the agent search cuts it at the lobby, and a lift whose lobby isn't on the navmesh has no usable link). Validation now
  uses the agent search, counts queued dirty areas as rebuilding (with a warning) and reports `slope_blockers`. The
  max-slope case itself wasn't re-run.
- [x] **A3. The lift.** Find out why agents never used `Lift_1` in MCP Validation (placement: upper lobby pad against
  the platform's edge at x 23, or routing). Fix, or make validation say what's wrong with the placement.
  *Done 2026-12-09*: placement. Its lower lobby (23, −7, 0) is under the platform, whose fill-underneath reaches the
  ground, so the link joins nothing. `validate_layout` now checks every lift lobby against the link's snap and says so.
  Moving it to (22, −7) with the rear door at stop 0 made disabled agents ride it (seen with `get_agents`: queued,
  riding, up on the platform); the project was left as it was.

## B. Debugging tools (the friction met while chasing A3)

- [x] **B1. `get_agents`**: filter by spawner, area box, state, personality; limit. Per agent: id, spawner,
  personality, disabled / hurried, location, state (Walk / Queue / Retry / Dwell / Hesitate / riding a lift), step
  index and target, route summary (zones crossed, lift leg), seconds in the state, last path failure or stuck reason.
  Read from Mass fragments and the StateTree's active state, the zone and lift subsystems (by agent).
  *Done 2026-12-09* (`CrowdAgentInspector`, failures from `UCrowdAgentDiagnostics`). Not done: seconds in the state.
- [x] **B2. `explain_route`**: from (point or object), to (point or waypoint name), personality (or spawner). Returns
  the path the agent's cost search finds (points, zones with their way, lift legs, cost in seconds) or why there is
  none: a blocked zone kind, against a mandatory flow, a slope blocker, off the navmesh, no link at a lift lobby. A1
  builds on it. *Done 2026-12-09* (`UBaseControllerProcessor::ExplainPath`; no lanes, queues or alternating state).
- [x] **B3. Navmesh in captures and by query.** `capture_view` `navmesh: true` overlay (walkable polygons by area,
  slope blockers, lift links, lane-zone strips); `query_navmesh` {point(s)}: on the navmesh, nearest point, reachable
  from another point. `get_layout` gives a lift's lobby location per stop.
  *Done 2026-12-09*: overlay drawn on the CPU (no lane-zone strips or link lines; lobbies as dots), `query_navmesh`,
  `lobbies`. `capture_view` `z_range` (from B4) came with it.
- [x] **B4. Readable captures.** ~~`capture_view` `z_range` [min, max] (one floor; upper floors hid lower ones)~~ (done with B3),
  `color_agents_by` personality / state, a brighter lit mode than the darkroom lighting for the heatmap view.
  *Done 2026-12-09*: `agents` personality / state / failing (dots drawn on the CPU, the crowd mesh hidden, only `z_range`'s
  floor), `exposure` (fixed, default +7 stops), and `heatmap` laid over the flat colours. Lit floors and walls stay dark.
- [x] **B5. `get_log`**: recent game log lines, filters by category, verbosity and since-seconds (a ring buffer from an
  `FOutputDevice` the server adds). *Done 2026-12-09* (`FLayoutAgentLogBuffer`).
- [x] **B6. Outcomes in `get_metrics`**: per spawner arrived (despawned at its end), still walking, stuck events,
  journey times (mean / p90; the report builder already computes journey times from the recording).
  *Done 2026-12-09*: `arrived` and `failing` per spawner, `journeys` (median and p95, as the report has them; no p90).
  Stuck events are per agent in `get_agents` (`last_failure.count`), not summed.
- [x] **B7. Live zone and lift state** in `get_layout` (or `get_agents`' companion): a lift's cabin phase, floor,
  calls, riders and lobby queues; a gantry's queue length and, alternating, its current way.
  *Done 2026-12-09*: `live` on lifts (`UCrowdLiftSubsystem::GetStatus`) and on gated or alternating zones
  (`UCrowdZoneSubsystem::GetZoneStatus`) in `get_layout`.

## C. Smaller tool gaps

- [x] C1. `list_object_types`: `default_size` for lane zones, escalators, gantries, lifts and Density Areas (their class
  scale, as `GetSpawnTransform` gives).
- [x] C2. `navmesh_settings` lists no obstacle categories: layout objects aren't registered with
  `UNavRefinementSubsystem::RegisterObstacle`, so category tolerances do nothing. Find out whether that's intended.
  *Checked 2026-12-09*: nothing in the project calls `RegisterObstacle` (junbo's slope adjuster, 2026-11-28), so the default
  tolerance does nothing either; only max slope works. Not wired here: registering every wall would change the navmesh of
  every station, junbo's call. `navmesh_settings` now says so.
- [x] C3. `undo` / `redo` report `changed: []` when they delete objects: also list `deleted` ids.
- [x] C4. `import_floorplan` findings: no `fix` on findings whose state is ok.
- [x] C5. `run_simulation` / `get_metrics` `time` keeps counting over restarts while congestion times start at 0: give
  the replay timeline's time too (`timeline_time`), or say which clock each is.
- [x] C6. `import_floorplan generate`: say when the generated objects reach past the level's default platform (after
  `fit_floor`), so the agent calls `fit_floor` again.

## Order

B1 → B2 → A1 (uses B2) → A2 → A3 (with B1–B3 to diagnose) → B3 → B6 → B5 → B4 → B7 → C1–C6.
