# CLAUDE.md

## Project

Crowd simulation of Singapore MRT stations, built in Unreal Engine 5.8 (C++ module `Gam300`).

MVP scope: AI agents, nav mesh, waypoints, density heatmap, throughput gate, runtime gizmos for placing/moving walls.

- Working level: `/Game/test1` (World Partition, actors stored in `Content/__ExternalActors__/test1/`)
- C++: `Source/Gam300/` — agents are actor-based (`ATestCharacter` + `ATestAIController`), not Mass
- Blueprints: `Content/CustomBlueprints/` — `testcharbp` (child of `ATestCharacter`), `waypointbp` (child of `AWaypoint`)

## Environment

- Claude Code runs in WSL2; the editor runs on Windows. WSL uses mirrored networking, so the editor's MCP server is reachable on `localhost`.
- The editor MCP server comes from the `ModelContextProtocol` plugin. EditorToolset, LiveCodingToolset and StateTreeToolset are enabled. PIE, logs, viewport capture, Blueprint/actor editing and Live Coding compiles are available through it.
- `Gam300.uproject` is shared with the team — don't enable plugins there without agreement.

## Density heatmap

`ADensityHeatmap` (`Source/Gam300/Public/DensityHeatmap.h`): the `Area` box sets the measured region; agents are bilinearly splatted onto a `CellSize` grid every `UpdateInterval`, converted to people/m², written to a transient texture and projected by a downward decal using `M_DensityHeatmap` (deferred decal, `HeatmapTex` param → emissive/opacity).
- Modes: Live (exponential smoothing, `SmoothingTime`) / Cumulative (time-average since BeginPlay or `ResetCumulative()`).
- Colour: Fruin walkway LOS A–F (default) or gradient up to `MaxDensity`.
- Counts all `AgentClass` pawns (default `ACharacter`) that aren't player-controlled, inside the box including its height — stacked floors in one box are summed into the same XY cell; use one heatmap per floor if that matters.
- Query from BP/C++: `GetDensityAt(Location)`, `GetPeakDensity()`.

## Known problems

Found 2026-09-26 by reviewing the source and running `test1` in Simulate.

### Bugs

1. **Waypoint list grows without bound** — `Source/Gam300/Private/TestAIController.cpp:29`. `initialized` is never set to `true`, so every controller re-appends every waypoint (9 controllers × 4 waypoints = 36 entries). The list is `static`, so it also persists and keeps growing across PIE sessions, and can hold locations of moved/deleted waypoints.
2. **Crash / hang depending on waypoint count** — `TestAIController.cpp:42,62`. 0 waypoints → `waypointList[0]` out of bounds. Exactly 1 waypoint → `do/while (newTarget == currTarget)` never exits and locks the editor.
3. **Orphan `TestAIController` placed in `test1`** — no pawn, but still runs BeginPlay/Tick and feeds bug 1. Should be deleted from the level.
4. **Nav mesh is `RuntimeGeneration = Static`** — moving walls at runtime won't update paths. Must be `Dynamic` before the wall gizmos work.
5. **No agent avoidance** — plain `AAIController`, `bUseRVOAvoidance = false`. Agents collide and shove each other. Plan: derive from `ADetourCrowdAIController`.
6. **Broken external actor** — `Content/__ExternalActors__/test1/8/AC/NAYZTQL6KOBE5882FH3YOY.uasset` is a `TestCharacter_Blueprint` whose class no longer exists. World Partition warns on every load. Added in `a75eefd`; safe to delete.

### Minor

- `Gam300.Build.cs` lacks `AIModule` and `NavigationSystem` dependencies (they're only in the `.uproject` `AdditionalDependencies`, which doesn't link them). Add `InteractiveToolsFramework` when runtime gizmos start.
- `TestAIController.cpp`: `EPathFollowingStatus::Type(3)` should be `EPathFollowingStatus::Moving`.
- `AcceptanceRadius = 1.f` is too tight for crowds; agents struggle to reach occupied waypoints.
- `TestAIController::MoveToLocation` only forwards to `Super` — can be removed.
- `TestCharacter::BeginPlay` calls `SpawnDefaultController()`, redundant with `AutoPossessAI = PlacedInWorldOrSpawned`.
- `TestLinkerComponent.cpp` debug log prints `"false"` in both branches.
- Nav mesh origin not aligned with tile size warning on load (harmless).
- Two `MassVisualizer` actors in `test1` are unused leftovers from the Mass plugins.

### Dead test code

`TestMoveComp`, `TestLinkerComponent` and `TestCharMoveComp` are unused experiments (the latter two add a constant offset every tick). `ATestCharacter` uses the default `UCharacterMovementComponent`, not `UTestCharMoveComp`.

## MVP status

| Feature | Status |
|---|---|
| AI agents | Prototype — needs bugs 1–3, 5 fixed |
| Nav mesh | Present — needs Dynamic generation |
| Waypoints | Random wander only; no routes (entrance → gantry → platform) |
| Density heatmap | Done — `ADensityHeatmap` + `/Game/Heatmap/M_DensityHeatmap`, placed in `test1` |
| Throughput gate | Not started |
| Wall gizmos | Not started |
