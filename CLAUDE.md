# CLAUDE.md

## Project

Crowd simulation of Singapore MRT stations, built in Unreal Engine 5.8 (C++ module `Gam300`).

MVP scope: AI agents, nav mesh, waypoints, density heatmap, throughput gate, runtime gizmos for placing/moving walls.

**Target: a standalone packaged `.exe`.** The simulator must run without the Unreal Editor — users edit the station layout (floors/walls/barriers) and run the crowd simulation inside the running game. Anything that only works in the editor (editor-only modules, editor utilities, placing actors in the level by hand, `WITH_EDITOR` code paths) doesn't count as done for the product; runtime features must work in a Development/Shipping `.exe`.

- Main working level: `/Game/Heatmap/Prototype1` — copy of `testCrowd` with Mass crowd spawner, 4 waypoints, density heatmap, platform nav fix. All levels are World Partition (actors in `Content/__ExternalActors__/<map path>/`).
- Other levels: `test1` (early actor-agent test), `testCrowd` (Mass spawner test), `Heatmap/HeatmapTest` (heatmap test, actor agents), `Heatmap/MetaAudio` (crowd audio test). Don't modify teammates' levels — duplicate into a new level instead.
- Agents: **Mass** (`ACrowdSpawner` + `UCrowdAgentProcessor`). The older actor agents (`ATestCharacter` + `ATestAIController`, Blueprint `testcharbp`) are still in `test1`/`HeatmapTest` but are legacy.
- C++: `Source/Gam300/`. Blueprints: `Content/CustomBlueprints/` (`testcharbp`, `waypointbp` = child of `AWaypoint`), `Content/CrowdCrush/` (game mode + camera pawn). Mass config: `Content/Mass/Config/DA_CrowdAgent`.

## Feature review (required after every feature)

After implementing any feature (not for one-line fixes, questions or docs-only changes), and before reporting it as done, run two reviewers that must reach agreement:

1. **Spawn two `code-reviewer` agents in parallel** (`.claude/agents/code-reviewer.md`). Give each one the feature summary, the changed and new files, and its lens: **reviewer A** leads with correctness, **reviewer B** with readability and modularity.
2. **Cross-feed:** use SendMessage to give A's findings to B and B's findings to A. Each one answers agree / disagree (with evidence) / agree with change for every finding of the other, and updates its own list.
3. **Repeat step 2** with the updated lists until both agree on the same findings and verdict, up to **3 rounds**. If they still disagree after that, read the code yourself and decide, and say so in the report.
4. **Apply the agreed fixes**, rebuild, and rerun the tests. If the fixes were substantial, run one more short round with the same two reviewers on the new diff.
5. **Report** to the user: the agreed findings, what was fixed, anything left unfixed and why, and any unresolved disagreement.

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
- `UCrowdAgentProcessor` (auto-registered, game thread, Behavior group): same behaviour as `ATestAIController` — random `AWaypoint` ≠ current → navmesh path (mirrors `FMassNavMeshPathFollowTask::RequestPath`: `FindPath` → `FNavCorridor` → `RequestShortPath`) → stand 2–5 s → repeat. Path requests capped by `MaxPathRequestsPerFrame` (50). Waypoints re-collected every 1 s and projected onto the navmesh.
  - Each agent walks to its own random reachable spot within `ArrivalSpread` (live setting, 2 m) of the waypoint, so arrivals don't stack on one point.
  - Each agent keeps a fixed sideways lane in the walkable corridor (`ApplyLane`: path points shifted along their portal's Left→Right, up to `LaneSpread`, live setting, 1.2 m), so streams spread across walkways instead of walking single file.
  - `PathVersion` bumps when the navmesh rebuilds **or** the waypoints are added/moved/removed; walking agents with an older path re-plan.
- `UCrowdCollisionProcessor` (after Movement): hard non-overlap rule — pairs of agents whose bodies overlap are pushed apart (half each, ≤ `MaxPushPerFrame` 15 cm). Body radius = `PersonalSpace` live setting (0.28 m, allows ~4 p/m²); ignores agents > 1 m apart vertically. Neighbours from `UMassNavigationSubsystem`'s obstacle grid (needs `AIModule`).
- `UCrowdGroundProcessor` (game thread, after `MassNavigationSmoothHeightProcessor` and the collision step): sets each agent's Z to the navmesh directly under it. The engine sets Z from the move target on the path, and a navmesh path is a straight 3D line between corners, so where a ramp lines up with the walking direction agents floated along a line from the ramp top through the air (up to 2 m). Set exactly, not smoothed — the engine pulls Z back toward the path every frame first, so smoothing would settle part way up.
- **Live agent settings** (`UCrowdSettingsSubsystem` / `FCrowdSettings`, Layout Editor → **Agents**): walking speed (m/s, per-agent ±10% kept, capped by `DA_CrowdAgent` MaxSpeed 2 m/s), waiting time min/max, arrival spread, lane spread, personal space. Read by the processors every frame, one set for the whole crowd. To add a setting: `UPROPERTY` on `FCrowdSettings` (user units, clamp in `SetSettings`), read it in the processor, add a control in `UImGuiSystem::DrawAgentSettingsSection`. Future crowd spawners/despawners get their own system (design to come).
- Technical processor tunables (`MaxPathRequestsPerFrame`, `ArrivalDistance`, `MaxPushPerFrame`, ...): Project Settings → Mass → Processor CDOs (no recompile).
- The engine's `UMassNavMeshPathFollowProcessor` (Tasks group) moves agents along the path.
- Avoidance (`DA_CrowdAgent` → Obstacle Avoidance, moving parameters) tuned 2026-09-29 for dense crowds: `startOfPathAvoidanceScale` 0 → 0.5, `endOfPathAvoidanceScale` 0.1 → 0.5, `obstacleSeparationStiffness` 250 → 450, `separationRadiusScale` 0.9 → 1.0. The engine defaults switch avoidance nearly off when agents start and stop, which is where they clumped. Mass agent radius is the engine default 40 cm.
- Agents have no walk animation yet (T-pose).
- `testCrowd` spawns 10,000 agents in a 25 m radius (~4 p/m², unrealistically dense); `Prototype1` uses 100.

## Play / pause

`UCrowdSimulationSubsystem` (`SetPaused`/`IsPaused`, Blueprint-callable) is the one place pausing happens; the Layout Editor's **Simulation** section has the Play/Pause button.
- Pausing is the engine game pause (`SetGamePaused`): world time stops and every actor, physics and Mass freeze together, so anything added later (cars, events) freezes too. Mass isn't ticked at all, so agents stay rendered.
- **Don't use `UMassSimulationSubsystem::PauseSimulation`**: it stops the representation processors, and the instanced skinned meshes drop every agent not re-submitted each frame — the whole crowd disappears.
- The layout editor keeps working while paused: `UImGuiSystem::IsTickableWhenPaused` is true; `KeepPlayerToolsRunning()` makes the player's pawn, every actor it owns (the gizmo) and their components tick when paused, marks the pawn's Blueprint input bindings `bExecuteWhenPaused`, and sets the player controller's `bShouldPerformFullTickWhenPaused` (protected in C++, set by reflection) — without it the camera view doesn't update and mouse look is dropped.
- The navmesh still rebuilds while paused (the navigation system ticks regardless), so agents re-plan around walls placed during a pause once play resumes.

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
- **Layout editor type "Throughput Gate"**: placed standing on the floor (lifted by half `PlaneSize.Y`), level-placed gates are adopted at BeginPlay like waypoints. The layout editor turns on `SetShowPlaneInGame` and `SetClickable` (plane blocks `ECC_Visibility` so it can be clicked). Scale it with the gizmo to cover the opening; the label/floor arrow follow scale changes (`Plane->TransformUpdated`). Moving/rotating a gate drops crossings in progress, so dragging it over standing agents doesn't count them. Placement clicks go through gates (they're ignored in the placing trace) but selection clicks hit them. Layout → **Throughput** section lists every gate's count and flow rate, with Reset counts, and warns when a gate's bottom is > 40 cm above the navmesh (the pivot is centred, so gizmo height-scaling lifts the bottom; agents' proxy spheres only reach ~80 cm). Layouts store gates by type + transform only: per-gate `PlaneSize`/tint/`RateWindow` set in the level are lost on load. Layout files before version 5 have no gates, so loading them keeps the current ones.
  - Not done (reviewed): pivot at the plane's bottom edge (would move every gate already placed in levels), a dedicated selection trace channel. **Check in-game** that the gizmo handles can still be grabbed on a gate, since the plane now blocks Visibility clicks.
- Placed in `Prototype1` as `ThroughputTrigger_South`.

## Crowd ambient audio

One looping, non-spatial (2D) ambience whose loudness follows how many Mass agents are near the camera — no per-agent sounds. Nothing is placed in the level: both parts start automatically in every Game/PIE world (harmless in levels without agents — no sound is loaded or played).
- `UCrowdAudioProcessor` (auto-registered Mass processor, game thread, after Movement): every `SampleInterval` (0.1 s, Processor CDO) sums a weight for each agent within `Radius` of the camera (`PlayerCameraManager` location). Weight is an inverse square law on the **squared** distance (no square root): `(1 - d²/R²) / (1 + d²/N²)` with R = `Radius`, N = `NearRadius` — 1 at the camera, ≈0.5 at `NearRadius`, falls as 1/d², windowed to exactly 0 at `Radius` so agents don't pop. Agents within `NearRadius` are also summed into a separate near score. Hands both to the subsystem.
- `UCrowdAudioSubsystem` (`UTickableWorldSubsystem`, not tickable when paused — the sound pauses with the game): `Intensity = pow(clamp(Score / ScoreForFull), IntensityExponent)`, smoothed with `AttackTime`/`ReleaseTime`; scores older than 1 s count as 0. Creates the audio component lazily (`CreateSound2D`, not auto-destroyed) and stops it below `SilenceThreshold`. Sets volume = `MasterVolume × Intensity` (if `bScaleVolumeWithIntensity`) and the float parameters `Intensity` / `NearIntensity` for a MetaSound. Score → volume is **not linear** (power curve, capped at `ScoreForFull`).
- Settings: `UCrowdAudioSettings` (`UDeveloperSettings`, **Project Settings → Game → Crowd Audio**, saved in `Config/DefaultGame.ini` `[/Script/Gam300.CrowdAudioSettings]`, so they ship in the `.exe`). Needs the `DeveloperSettings` module (`Gam300.Build.cs`). Deliberately **not** in the ImGui layout editor. Current tuning: `IntensityExponent` 4.
- Sound: `/Game/Audio/CrowdAudio` (Sound Wave, Looping on). Loaded through a soft reference, so `/Game/Audio` is in `DirectoriesToAlwaysCook` (`DefaultGame.ini`).
- Debug (not in Shipping): console `crowd.audio.debug 1` draws translucent spheres at the listener (cyan = `Radius`, orange = `NearRadius`, built with `DrawDebugMesh` since there's no solid debug sphere) and an on-screen score/intensity readout.
- New `UDeveloperSettings` classes only get a Project Settings page after a **full editor build** and restart — a class added by Live Coding exists but has no settings page.
- Test level: `/Game/Heatmap/MetaAudio` (has a `CrowdSpawner`, waypoints, heatmap, throughput trigger).

## Level geometry and navmesh

- **Box meshes whose bottom sits below the floor are hollow to Recast**: it generates walkable navmesh *inside* them at ground level (disconnected island). Agents spawned there are invisible but still counted by the heatmap. Fix: tick **Fill Collision Underneath for Navmesh** on the mesh component and Build → Build Paths. Done in `Prototype1` (Cube, Cube2–5); **not** done in `test1`/`testCrowd`. Any new box-built station geometry needs it.
- `Prototype1` navmesh is `RuntimeGeneration = Dynamic`, so walls placed/moved at runtime cut it. Every rebuild fires `OnNavigationGenerationFinishedDelegate`; `UCrowdAgentProcessor` then re-plans walking agents' paths. `ACrowdSpawner` waits for the first build if the navmesh isn't ready at BeginPlay. Other levels are still `Static`.
- The `RecastNavMesh` actor must sit at (0,0,0) (origin aligned with the tile size), otherwise the saved navmesh is discarded and rebuilt on every load. It's an external actor — save the level with Ctrl+S after Build Paths.
- `Prototype1` navmesh `AgentRadius` is 40 to match the Mass agent radius (was 35: paths went through gaps agents didn't fit). Step height is 35 cm.
- **Ramps made from tilted slabs**: the side edges rise out of the floor at the ramp's foot, and while they're under the 35 cm step height the navmesh treats them as steps. Paths then cut over the corner of the ramp's foot, and agents got stuck there pushing against Mass's wall avoidance. Fixed for `Cube4` by removing its 3° roll and making it steeper, so the side edges clear the step height almost immediately. Keep new ramps steep enough, with no roll.
- `ActorTools.set_actor_transform` (MCP) resets unset location/scale to identity when modifying an actor — always pass the full transform.

## Standalone build and runtime layout editor

The runtime layout editor (merged from the `gizmo` branch) is how users build a station in the `.exe`:
- `BP_CCGameMode` (`Content/CrowdCrush/`, set as `GlobalDefaultGameMode`) → `BP_CCPawn`: free-fly camera (WASD, Q/E, arrows, mouse look), spawns the gizmo on BeginPlay, applies gizmo moves to the selected actor.
- `BP_TransformGizmo` (`Content/Mytaverse/TransformGizmo/`, third-party asset pack): runtime move/rotate/scale gizmo; only attaches to actors tagged `Selectable`.
- `ULayoutEditorSystem` (world subsystem): spawns/deletes placed objects — hard-coded types Wall, Pillar, Barrier, Box (engine basic shapes, movable `StaticMeshActor`s) **Waypoint** (spawns `waypointbp`; a type can be an `ActorClass` instead of a mesh) and **Throughput Gate** (`AThroughputTrigger`, see Throughput counter), all tagged `LayoutObject` + `Selectable`. On `OnWorldBeginPlay` it adopts the waypoints already placed in the level, so every waypoint can be moved, deleted and saved. Deleting all waypoints is safe (agents just stop getting destinations); the panel warns when there are none.
- `UImGuiSystem` (tickable world subsystem, `Plugins/ImGui`): Layout Editor window (place, list, delete, save/load, Exit). Drives the Blueprint gizmo by reflection — renaming `ActivateGizmo`/`DeactivateGizmo`/`Target` in the Blueprint breaks it. Selected objects get a silhouette outline (Custom Depth + `/Game/CrowdCrush/M_SelectionOutline` on a transient post-process volume) and a name label. ImGui multi-viewports are on, so screen positions are in desktop space — offset by the main viewport's `Pos`.
- `LayoutEditorSystem` sets `bFillCollisionUnderneathForNavmesh` on placed built-in shapes so the navmesh isn't generated inside them (not on imported models, see below).
- `FLayoutSaveLoad`: layouts saved as JSON in `Saved/Layouts/<name>.json`, objects stored by type name. File `Version` 2 includes waypoints; loading a version-1 file keeps the level's current waypoints instead of removing them all. Version 4 adds imported models (see Model import → Layouts). Version 5 adds throughput gates.

Model import (`UModelImportSubsystem`, world subsystem): users bring their own `.gltf`/`.glb` models in with Layout Editor → Add → **Import model...** (Win32 `GetOpenFileNameW`, so it works in the `.exe`) or by dragging files from Explorer onto the game window. The drop target is an invisible Slate widget at the lowest Z order of the game viewport that handles only `FExternalDragOperation` and leaves mouse input alone. glTFRuntime (`Plugins/glTFRuntime`) loads the whole first scene as one static mesh with a centred pivot and complex-as-simple collision. That mesh becomes a new type in the Add palette (`ULayoutEditorSystem::AddObjectType`), and placing mode starts. The mesh config must keep `bAllowCPUAccess` and `bBuildNavCollision`. Without CPU access, a packaged build discards the vertices before the collision is cooked, so the model can't be clicked. Without nav collision, the navmesh isn't cut and agents walk through the model. `Outer` (the subsystem) only stops glTFRuntime from logging an error. Files with no mesh are rejected. `/glTFRuntime` is in `DirectoriesToAlwaysCook` because the plugin loads its base materials by path.
- **Cache:** every import is copied to `Saved/ImportedModels/<type name>/`.
  - **Referenced files:** the external buffer and image files the model refers to (for a `.gltf`, or a `.glb` whose JSON chunk lists uris) are copied too, URL-decoded if the name as written doesn't exist (as glTFRuntime does for images; it looks buffers up only as written). Paths are checked *after* decoding, plus an `IsUnderDirectory` check before writing, so `%2E%2E%2F` can't write outside the folder. If some files can't be copied, the cached copy is loaded once straight away and discarded if it fails.
  - **Startup:** the cache is loaded again on every start, in import order (folder creation time), so models stay in the palette. The folder name is the type name, so saved layouts find the model again.
  - **Folders that don't load at startup:**
    - a folder that is readable but won't load (no model file, or an invalid one) is moved to `Saved/ImportedModels_Broken/`; moving it back retries it;
    - a locked one (antivirus, sync tool, another instance) is skipped and retried next start. Only the model file is checked for locks; a locked `.bin`/texture usually leaves the folder in place too, since a folder with an open file can't be moved;
    - a folder whose name isn't a clean type name, or is already taken by another type, is skipped (not renamed); the user renames the folder.
    - All of these are reported in the panel. Folder moves are atomic renames without retries.
  - **Duplicates:** importing a model whose MD5 (the model file plus its referenced files, streamed) matches an imported one reuses that type instead of adding a copy. The import-time hash is saved as `ModelHash.md5` in the folder, so an incomplete copy keeps the original's hash, and startup doesn't re-hash. The file is only used if it's exactly 32 hex digits (the engine's parser asserts otherwise); anything else is re-hashed.
  - **Names:** type names are cleaned up (no `##`, no trailing dots/spaces, `Model` if empty, no Windows device names like `CON`).
  - **No navmesh fill:** imported types have `FLayoutObjectType::bSolidUnderneath` off, so no navmesh fill under the model. Built-in shapes keep it on.
    - Upside: arches and gantries stay walkable.
    - Downside: a closed model taller than an agent (kiosk, ticket machine) can get an unreachable navmesh island inside it, the hollow-box problem under *Level geometry and navmesh*. Agents aren't spawned there, but a waypoint placed in or next to it may be projected onto the island.
    - A per-type checkbox would be the proper fix if this bites.
- **Removing:** the **x** next to an imported model's button removes it: its placed objects, its palette entry and its cache folder.
  - **Folder delete:** the folder is first renamed to `Saved/ImportedModels_Removed/<GUID>` (all or nothing; leftovers are cleared at the next start), then deleted. The same applies to a half-made copy after a failed import; if that can't be deleted either, the type keeps pointing at it so **x** can retry. If the rename fails, nothing is removed and the panel says why. Only folders directly inside the cache can be deleted.
  - **Removed types:** they stay in the array with `FLayoutObjectType::bRemoved`, because they are referred to by index. `ULayoutEditorSystem::OnObjectTypeRemoved` fires first, so the UI drops placing mode and takes the gizmo off that type's objects. The next `AddObjectType` reuses a removed entry (`AddTypeSlot`), so import/remove cycles don't grow the list; the reused type appears at the old position in the palette.
- **Layouts** (file version 4):
  - **Save:** saving copies the cache folder of every imported model that placed objects use into `Saved/Layouts/<name>_Models/<type name>/`. It also lists each model in the file's `Models` (name, MD5, model file). Copying the `.json` together with `<name>_Models` shares a layout with its models.
    - **Folder replacement:** the copies go to `<name>_Models.tmp`. Then the old folder is renamed to `.old`, `.tmp` takes its place, the `.json` is written, and `.old` is deleted. These are all-or-nothing renames, and any failure puts the old folder back. A save that was interrupted is tidied up at the next save.
    - **No usable cache copy:** a model with no complete copy in the cache (`FCachedModel::bComplete`, e.g. copying into the cache failed after loading the layout) is copied from the layout's previous copy (same hash, or same name if there's no hash), so re-saving never drops the only copy.
    - **Partial success:** `Save` returns false (red message) when the file was written but some models couldn't be copied.
  - **Load:** each model is matched by hash with one in the palette, so a renamed model is still found. If none matches, the layout's copy is imported without starting placing mode (`ImportModel(Path, OutTypeIndex)`). It then lands in the cache and palette, renamed `(2)` if the name is taken.
  - **Fallback:** a model found neither way falls back to its type name, as do files older than version 4. The message says when that may be a different model, and separately reports models whose saved copy failed to import and models that are missing entirely. Only files inside `<name>_Models` are imported.
- **Startup load is staggered:** `OnWorldBeginPlay` only lists the cache (`BeginLoadCachedModels`); an `FTSTicker` then loads one model per frame (`LoadNextCachedModel`), so several large models don't freeze the start (the ticker keeps running while paused). The Add section shows `Loading saved models n/N: <name>`, then `Loaded N saved models` or the broken/skipped report. Anything that needs the whole palette first calls `FlushPendingLoads()` (drains the rest synchronously): `ImportModel(Path, OutTypeIndex)` (so a model still waiting isn't added twice) and `FLayoutSaveLoad::Load`.
- **Palette order:** each import writes `ImportTime.txt` (UTC ticks) into its cache folder; startup sorts by it (folder creation time if the file is missing, then name), so copying or restoring folders doesn't reorder the palette.
- An individual import (dialog or drop) is still synchronous on the game thread, so one large model freezes the app for its load. Every world's BeginPlay starts the staggered load (the global game mode makes that every level). Truly async import (glTFRuntime's async API) is a possible follow-up.
- No size or triangle limit on imported models yet: a model in the wrong units, or with millions of triangles, loads at the wrong size or slows every navmesh rebuild (complex-as-simple collision + nav collision).

Packaging: `GameDefaultMap` = `/Game/Heatmap/Prototype1` (`DefaultEngine.ini`), also in `MapsToCook` (`DefaultGame.ini`). `Prototype1` stays in `/Game/Heatmap/`: moving it in the Content Browser while it wasn't open only moved its loaded actors (12 of 91) and broke the level. Development build (use `-nocompileeditor` while the editor is open — Live Coding blocks the editor target):
`& 'C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\RunUAT.bat' BuildCookRun -project=<path>\Gam300.uproject -platform=Win64 -clientconfig=Development -build -nocompileeditor -cook -stage -pak -archive -archivedirectory=C:\Users\theop\Documents\CrowdCrushBuilds -noP4 -utf8output -unattended`
First packaged 2026-09-28: builds, opens `Prototype1`, no errors/ensures, saved navmesh loads without rebuilding. Output: `CrowdCrushBuilds\Windows\Gam300.exe`.

Done 2026-09-28: Dynamic navmesh + agent re-planning, default map and cook list, test package, silhouette selection outline.

Open items for the standalone `.exe`:
1. **Hands-on test of the `.exe`** — placing walls, agents routing around them, outline/label, save/load and Exit haven't been checked by a person in the packaged build yet.
2. **Only runtime-placed objects are editable** — level geometry isn't tagged `Selectable`. Decide whether the station comes entirely from placed objects/saved layouts or level geometry must be editable too.
3. **Global game mode affects every level** (`test1`, `testCrowd`, `HeatmapTest`, `Prototype1`) unless overridden in World Settings.
4. **Check the Mytaverse gizmo pack's licence** allows shipping in the `.exe`.
   - Check that a packaged build loads the `Plugins/glTFRuntime` plugin and can import a model (moved there from `Content/External`).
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
- Add `InteractiveToolsFramework` to `Gam300.Build.cs` only if C++ runtime gizmos are needed (the current gizmo is a Blueprint).
- **No unstick safeguard yet**: an agent that can't make progress (e.g. trapped by runtime-placed walls or a bad ramp) stands there forever. Planned: re-plan when a walking agent makes no progress for ~3 s.
- The editor throttles to ~3 fps when its window isn't focused (*Editor Preferences → Performance → Use Less CPU when in Background*), which makes MCP `StartPIE` time out and simulations run slowly.
- The editor has crashed twice in Slate/PropertyEditor while stopping PIE (a Details panel still showing a PIE object) — not our code.
- `DensityHeatmap.cpp` rebuilds its Mass query every sample instead of once (minor).
- `Gam300.uproject` doesn't list the `NavCorridor` plugin (UBT warning; harmless, MassAI enables it).
- `TestLinkerComponent.cpp` debug log prints `"false"` in both branches.
- The `gizmo` branch committed a GitHub Actions runner (`actions-runner/`, incl. a ~99 MB zip) — repo bloat, probably belongs in `.gitignore`.

Fixed since the first review: broken `TestCharacter_Blueprint` external actor in `test1` (removed in `ed38afe`); missing `NavigationSystem` dependency in `Gam300.Build.cs`; deprecated Mass `ForEachEntityChunk` overload in `DensityHeatmap.cpp`; navmesh origin warning / rebuild on load in `Prototype1`; `AIModule` now listed in `Gam300.Build.cs`.

### Dead test code

`TestMoveComp`, `TestLinkerComponent` and `TestCharMoveComp` are unused experiments (the latter two add a constant offset every tick). `ATestCharacter` uses the default `UCharacterMovementComponent`, not `UTestCharMoveComp`.

## MVP status

| Feature | Status |
|---|---|
| AI agents | Mass crowd working in `Prototype1` (100 agents, navmesh paths, tuned avoidance, personal lanes, hard non-overlap, grounded on the navmesh). No walk animation yet. Legacy actor agents unfixed but unused |
| Nav mesh | Dynamic in `Prototype1` (runtime walls cut it, agents re-plan); platforms fixed |
| Waypoints | Random waypoint → wait → repeat; editable at runtime (add/move/delete/save). No routes yet (entrance → gantry → platform) |
| Density heatmap | Done — `ADensityHeatmap` counts actor + Mass agents |
| Throughput gate | Done: `AThroughputTrigger` plane (real overlap trigger with proxy spheres near planes) placed in `Prototype1` |
| Crowd audio | Done: ambient crowd sound driven by agents near the camera (`UCrowdAudioProcessor` + `UCrowdAudioSubsystem`, Project Settings → Crowd Audio); not yet checked in a packaged build |
| Wall gizmos | Runtime layout editor (place/move/save walls and waypoints in-game, silhouette outline, play/pause); placed walls affect navigation. Level geometry not editable |
| Standalone `.exe` | Development build packages and runs `Prototype1`; needs a hands-on test — see standalone open items |
