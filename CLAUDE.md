# CLAUDE.md

## Project

Crowd simulation of Singapore MRT stations, built in Unreal Engine 5.8 (C++ module `Gam300`).

MVP scope: AI agents, nav mesh, waypoints, density heatmap, throughput gate, runtime gizmos for placing/moving walls.

**Target: a standalone packaged `.exe`.** The simulator must run without the Unreal Editor — users edit the station layout (floors/walls/barriers) and run the crowd simulation inside the running game. Anything that only works in the editor (editor-only modules, editor utilities, placing actors in the level by hand, `WITH_EDITOR` code paths) doesn't count as done for the product; runtime features must work in a Development/Shipping `.exe`.

- Main working level: `/Game/Heatmap/Prototype1` — copy of `testCrowd` with Mass crowd spawner, 4 waypoints, density heatmap, platform nav fix. All levels are World Partition (actors in `Content/__ExternalActors__/<map path>/`).
- Other levels: `test1` (early actor-agent test), `testCrowd` (Mass spawner test), `Heatmap/HeatmapTest` (heatmap test, actor agents), `Heatmap/MetaAudio` (crowd audio test). Don't modify teammates' levels — duplicate into a new level instead.
- Agents: **Mass** (`ACrowdSpawner` + `UCrowdAgentProcessor`). The older actor agents (`ATestCharacter` + `ATestAIController`, Blueprint `testcharbp`) are still in `test1`/`HeatmapTest` but are legacy.
- C++: `Source/Gam300/`. Blueprints: `Content/CustomBlueprints/` (`testcharbp`, `waypointbp` = child of `AWaypoint`), `Content/CrowdCrush/` (game mode + camera pawn). Mass config: `Content/Mass/Config/DA_CrowdAgent`.

## Code organisation: features become plugins

Features are meant to live in their own plugins: **CrowdSim** (agents, spawner, waypoints, crowd settings, play/pause), **CrowdAnalytics** (heatmap, throughput), **CrowdAudio**, **LayoutEditor** (layout editor, save/load, ImGui panel). `Gam300` stays as a thin game module with the legacy `Test*` code and the automation tests. Dependencies only go one way: LayoutEditor → CrowdSim; CrowdAnalytics and CrowdAudio depend on neither.

The move is planned for a later stage — until then all code stays in `Source/Gam300`. Step-by-step plan (target layout, `.uplugin`/`Build.cs` templates, the `CoreRedirects` every moved class/struct/enum needs, checks): **[Docs/PluginMigration.md](Docs/PluginMigration.md)**. Don't start the migration unasked.

Writing code now, keep it easy to split:
- One feature per set of files; include another feature's header only when needed — each cross-include becomes a plugin dependency. Nothing in CrowdSim may include LayoutEditor, ImGui or analytics headers (no cycles).
- No new hard-coded `/Game/...` asset paths in C++ — use a `UPROPERTY` on the actor or a settings class. Existing ones are listed in the migration doc.
- Don't build new features on the legacy `Test*` classes; they stay behind in `Gam300`.
- A new feature that fits none of the four plugins gets its own plugin in the plan — add it to the doc's target layout.

After the migration (update this section then): new code goes in its plugin with that plugin's `<MODULE>_API` macro; new module dependencies go in that plugin's `Build.cs` (and the engine/project plugin in its `.uplugin` `"Plugins"`); moving or renaming a reflected type needs a new `CoreRedirects` entry; a new plugin or module needs a full build with the editor closed.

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
- Placed in `Prototype1` as `ThroughputTrigger_South`.

## Crowd ambient audio

One looping, non-spatial (2D) ambience whose loudness follows how many Mass agents are near the camera, plus a small pool of spatialised **discrete voices** on the nearest agents (density bed + limited voices, the usual commercial pattern). Nothing is placed in the level: both parts start automatically in every Game/PIE world (harmless in levels without agents — no sound is loaded or played).
- `UCrowdAudioProcessor` (auto-registered Mass processor, game thread, after Movement): every `SampleInterval` (0.1 s, Processor CDO) sums a weight for each agent within `Radius` of the camera (`PlayerCameraManager` location). Weight is an inverse square law on the **squared** distance (no square root): `(1 - d²/R²) / (1 + d²/N²)` with R = `Radius`, N = `NearRadius` — 1 at the camera, ≈0.5 at `NearRadius`, falls as 1/d², windowed to exactly 0 at `Radius` so agents don't pop. Agents within `NearRadius` are also summed into a separate near score. Hands both to the subsystem.
- `UCrowdAudioSubsystem` (`UTickableWorldSubsystem`, not tickable when paused — the sound pauses with the game): `Intensity = pow(clamp(Score / ScoreForFull), IntensityExponent)`, smoothed with `AttackTime`/`ReleaseTime`; scores older than 1 s count as 0. Creates the audio component lazily (`CreateSound2D`, not auto-destroyed) and stops it below `SilenceThreshold`. Sets volume = `MasterVolume × Intensity` (if `bScaleVolumeWithIntensity`) and the float parameters `Intensity` / `NearIntensity` for a MetaSound. Score → volume is **not linear** (power curve, capped at `ScoreForFull`).
- Settings: `UCrowdAudioSettings` (`UDeveloperSettings`, **Project Settings → Game → Crowd Audio**, saved in `Config/DefaultGame.ini` `[/Script/Gam300.CrowdAudioSettings]`, so they ship in the `.exe`). Needs the `DeveloperSettings` module (`Gam300.Build.cs`). Deliberately **not** in the ImGui layout editor. Exception, for tuning only: the space-reverb parameters can be overridden for one play session in the ImGui **Crowd Audio Reverb** debug window (not in Shipping; open it from the `CrowdCrush` debug window). It shows the live measurement and reverb, toggles `crowd.audio.debug`, overrides every Space Reverb setting plus the effect `Gain`, and can force a fixed decay/wet. Nothing is saved — copy values you like into Project Settings. Implemented as `CrowdAudio::FSpaceTuning` (what the reverb code reads, from `GetSpaceTuning()`: the project settings, clamped by `ClampSpaceTuning`, or the override) and `FSpaceOverride` (`UCrowdAudioSubsystem::SetSpaceOverride`). Current tuning: `IntensityExponent` 4.
- Sound: `/Game/Audio/CrowdAudio` (Sound Wave, Looping on). Loaded through a soft reference, so `/Game/Audio` is in `DirectoriesToAlwaysCook` (`DefaultGame.ini`).
- **Discrete voices** (settings category *Crowd Audio → Discrete Voices*; inert until `DiscreteSound` — or in Footsteps mode `FootstepSounds` — is set, no sound asset assigned yet):
  - Pure helpers in `CrowdAudioVoices.h/.cpp` (`namespace CrowdAudio`, unit-tested): `InsertNearest`/`FinishNearest` (bounded max-heap top-K), `RankKey` (stickiness), `IsVoiceCandidate` (acquire/release distance gate), `AssignVoices` (stable slot per entity), `StepGain` (linear fade), `AdvanceStepPhase` (footstep cadence), `PickOtherIndex` (no-repeat footstep pick).
  - The processor's same pass collects the `MaxDiscreteVoices` (8) nearest agents within `DiscreteRadius` (8 m); agents that already have a voice stay candidates out to `DiscreteRadius × DiscreteReleaseScale` (1.25) and rank as if `DiscreteStickiness` (0.8) times their distance away, so voices don't flicker at the edge. Speed comes from `FMassVelocityFragment` (optional requirement, 0 if absent). In Footsteps mode agents slower than `FootstepMinSpeed` don't become candidates (a standing agent makes no sound), unless they already have a voice (no flicker when they pause).
  - The subsystem keeps one slot + one `UAudioComponent` per voice (created lazily with `FAudioDevice::CreateComponent`, null-safe without an audio device, `UPROPERTY(Transient)` so GC-safe, destroyed in `Deinitialize`). An agent keeps its slot while among the nearest; a dropped agent fades out (`DiscreteFadeOutTime`) and gets the same slot back if it returns; newcomers take a free slot or the quietest fading one, but only once its gain is below `CrowdAudio::MaxStealGain` (0.05) — otherwise they wait for a later sample, so departing voices aren't cut off. Destroyed entities just drop out of the next sample and fade. Voices move smoothly between the 0.1 s samples. Random loop start (`bDiscreteRandomStartTime`). No random pitch/volume in code: do that in the MetaSound. In Loop mode a wanted voice whose component stopped by itself (concurrency, non-looping sound) is restarted.
  - `DiscreteVoiceMode`: **Loop** (each voice loops `DiscreteSound`) or **Footsteps** — distance-based cadence (agents are T-pose, no anim notifies): one step per `FootstepStrideLength` (0.75 m) walked, none below `FootstepMinSpeed` (0.3 m/s), random first-step phase per voice so steps don't sync. Each step restarts the component with a random sound from `FootstepSounds` (never the same twice in a row), sets the float `Speed` (m/s) and fires the MetaSound trigger `Step` (after `Play`, triggers only reach a playing sound) — so a footstep MetaSound must play its step from only one of *On Play* or the `Step` trigger, otherwise every step sounds twice. Loop mode also sends `Speed` every frame. Animation-driven steps, surface types and a far-field footstep layer are deferred.
  - Attenuation: `DiscreteAttenuation` asset, or a built-in sphere (full volume within 1 m, silent at the release radius, blending to non-spatialised between 1.5 m and 0.5 m from the camera). Give an asset a 1–2 m non-spatialised radius. Optional `DiscreteConcurrency` (e.g. Stop Farthest Then Oldest) as a safety net.
  - The ambience volume is scaled by `1 - AmbienceDuck × (Σ voice gains / MaxDiscreteVoices)` (ducked by `AmbienceDuck` at most) so the nearest agents aren't heard twice. Only voices actually making sound count: a component exists and (Loop) is playing or (Footsteps) its agent is walking. Scores and the `Intensity`/`NearIntensity` parameters are unchanged.
  - Voice assets are loaded once per world (changing them needs a new PIE session); the built-in fallback attenuation's `FalloffDistance` is likewise fixed when each voice component is created. If the sound for the current mode doesn't load (renamed, not cooked), voices switch off for that world with one log Warning. Assets outside `/Game/Audio` need adding to `DirectoriesToAlwaysCook`.
- **Space reverb** (settings category *Crowd Audio → Space Reverb*, `bSpaceReverb`): `UCrowdAudioSubsystem::UpdateSpace` traces a fan of `SpaceHorizontalRays` (16) `ECC_Visibility` rays plus one up (a few per frame), so level geometry and layout-editor walls both count; the pawn and the actors it owns (gizmo) are ignored, start-penetrating hits count as misses. A camera more than 2.5 m above the floor probes from 1.7 m above the floor below it (`ProbeOrigin`), so the top-down editing view hears the station, not open air; the floor is the navmesh below the camera (a trace would land on wall tops), falling back to a Visibility trace without navmesh. When the probe origin jumps > 1 m the whole fan is retraced. Ray counts are clamped in code too (the ini isn't). Pure helpers in `CrowdAudioSpace.h/.cpp`: size = **median** horizontal distance (misses = `SpaceProbeRadius`; corridors and pillars don't skew it), enclosure = fraction of rays that hit, times an open-sky penalty without a ceiling: `OpenSkyEnclosure` (0.35) with walls on half the sides or fewer, fading to none with walls all round (the layout editor has no ceilings, so a walled-in station still counts as enclosed). Smoothed with `SpaceAttackTime` (1 s, going into a more enclosed space) / `SpaceReleaseTime` (2 s, coming out) — for size the other way round, since size *falls* going in. Then decay `SpaceMinDecay`..`SpaceMaxDecay` by size (`SpaceSmallSize`..`SpaceLargeSize`; `MakeSpaceMapping` sorts the pairs and caps both sizes at the probe radius — a small size beyond it locks the decay at the minimum), wet = `SpaceMaxWet × enclosure`. Throttling is `ShouldApplyReverb` (pure, tested). Switching space reverb or crowd audio off resets the measurement (`ResetSpace`), and `SpaceEnclosure`/`SpaceSize` read 0.
  - Applied with `UGameplayStatics::ActivateReverbEffect` (priority 1, wet = its volume). It's the **world-wide master reverb**: every sound with a reverb send gets it, and an `AudioVolume` of priority ≥ 1 overrides it. Two runtime-created `UReverbEffect`s are used in turn — the engine only re-reads (copies) a reverb when handed a different object or wet level, so a changed decay on the same object is never applied. They're outered to the transient package, not the subsystem: the audio device keeps a reference to the last reverb until its next update, which would otherwise keep the old world alive past a map change. The tag is per world (`CrowdAudioSpace_<world id>`). Only `DecayTime` changes; `Gain` is fixed at 1.0 (engine default 0.32 is barely audible on a crowd bed). It's the only level the audio mixer's reverb uses: `LateGain` is never read and `ReflectionsGain` only counts with early reflections, which `UReverbEffect` bypasses by default. Current tuning (2026-10-24, set loud for audition, confirmed audible in `MetaAudio`): `SpaceMaxWet` 1, decay 2–10 s. Re-activated every 2 s anyway (an audio device `Flush` drops it). Runs even while the crowd is silent.
  - The 2D ambience gets non-attenuating, non-spatialised attenuation overrides with a full Manual reverb send (`bAllowSpatialization` on, or the component ignores them): without attenuation a 2D sound only sends its sound class's `Default2DReverbSendAmount`, 0 by default. Voices with the built-in attenuation send fully too; a `DiscreteAttenuation` asset uses its own reverb-send settings. The ambience MetaSound also gets `SpaceEnclosure` (0–1) and `SpaceSize` (m). Heard in PIE (walled room vs open, reverb on/off); not yet checked in the `.exe`.
  - Known tuning issue: open air measures as the largest size, so it maps to the longest decay (kept quiet only by wet ≈ 0). Fix if it bothers: shorten decay with low enclosure. (The "leaving a room briefly sounds like a big hall" effect was size smoothed the wrong way round — fixed 2026-10-24, not yet re-auditioned.)
  - Planned: move the space reverb into its own `UCrowdAudioSpaceSubsystem` (it needs nothing from the crowd).
  - Verbose log per application (`LogTemp` Verbose): `CrowdAudioSubsystem: space enclosure … size … -> reverb decay … wet …` — useful through the MCP, which can't run console commands such as `crowd.audio.debug`.
- Code layout: `CrowdAudioSubsystem.cpp` has the ambience (`UpdateIntensity`, `UpdateAmbience`), the voices (`UpdateVoices` …) and the space reverb (`UpdateSpace` → `TraceProbe`, `SmoothSpace`, `ApplyReverb`); `Tick` just calls them in order. All debug drawing is in `CrowdAudioSubsystemDebug.cpp` (one function per part, compiled out of Shipping).
- Debug (not in Shipping): console `crowd.audio.debug 1` draws translucent spheres at the listener (cyan = `Radius`, orange = `NearRadius`, built with `DrawDebugMesh` since there's no solid debug sphere), the space-probe rays (green = hit with a dot on the hit point, red = nothing within `SpaceProbeRadius`, short magenta = started inside geometry, yellow = camera down to the floor-level probe origin) and a second readout line `Space reverb  hits n/16, ceiling / no ceiling[, probing from the floor below] -> enclosure, size (% small..large) -> decay, wet` (or `Space reverb  off`), wire spheres for the voice acquire (green) / release (dark green) radii, a marker above each voiced agent (bright = faded in), and an on-screen score/intensity/`voices n/N` readout.
- Tests: `CrowdCrush.Audio.*` (NearestSelection, CandidateBand, Stickiness, VoiceAssignment, GainFade, FootstepCadence, FootstepPick, Smoothing, SpaceProbeGeometry, SpaceSummary, SpaceMapping, ReverbThrottle, SettingsDefaults).
- New `UDeveloperSettings` classes only get a Project Settings page after a **full editor build** and restart — a class added by Live Coding exists but has no settings page.
- Test level: `/Game/Heatmap/MetaAudio` (has a `CrowdSpawner`, waypoints, heatmap, throughput trigger, and a roof slab `Cube12` at 21.7 m — a camera above it correctly hears open air). Renaming it through the MCP fails: the editor's "text files may need Find/Replace" dialog is auto-cancelled (its own `Saved/` files mention the name), so rename by hand.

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
- `ULayoutEditorSystem` (world subsystem): spawns/deletes placed objects — hard-coded types Wall, Pillar, Barrier, Box (engine basic shapes, movable `StaticMeshActor`s) and **Waypoint** (spawns `waypointbp`; a type can be an `ActorClass` instead of a mesh), all tagged `LayoutObject` + `Selectable`. On `OnWorldBeginPlay` it adopts the waypoints already placed in the level, so every waypoint can be moved, deleted and saved. Deleting all waypoints is safe (agents just stop getting destinations); the panel warns when there are none.
- `UImGuiSystem` (tickable world subsystem, `Plugins/ImGui`): Layout Editor window (place, list, delete, save/load, Exit). Drives the Blueprint gizmo by reflection — renaming `ActivateGizmo`/`DeactivateGizmo`/`Target` in the Blueprint breaks it. Selected objects get a silhouette outline (Custom Depth + `/Game/CrowdCrush/M_SelectionOutline` on a transient post-process volume) and a name label. ImGui multi-viewports are on, so screen positions are in desktop space — offset by the main viewport's `Pos`.
- `LayoutEditorSystem` sets `bFillCollisionUnderneathForNavmesh` on placed objects so the navmesh isn't generated inside them.
- `FLayoutSaveLoad`: layouts saved as JSON in `Saved/Layouts/<name>.json`, objects stored by type name. File `Version` 2 includes waypoints; loading a version-1 file keeps the level's current waypoints instead of removing them all.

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

- **The game target (`Gam300`, used by the packaged `.exe`) doesn't compile** (found 2026-10-24): `WaypointHandlerSubsystem.h:65-66` logs `typeid(WaypointType).name()`, and the game target builds without RTTI (C2027 undefined `type_info`). The editor target is unaffected.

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
| Crowd audio | Done: ambient crowd sound driven by agents near the camera (`UCrowdAudioProcessor` + `UCrowdAudioSubsystem`, Project Settings → Crowd Audio). Discrete voices (loop or footsteps) on the nearest agents implemented but not yet built/tested in the editor and no sound assigned; not yet checked in a packaged build |
| Wall gizmos | Runtime layout editor (place/move/save walls and waypoints in-game, silhouette outline, play/pause); placed walls affect navigation. Level geometry not editable |
| Standalone `.exe` | Development build packages and runs `Prototype1`; needs a hands-on test — see standalone open items |
