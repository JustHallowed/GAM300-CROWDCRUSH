# Crowd replay (timeline)

The **CrowdReplay** plugin records a run and lets the user go back in time on a timeline under the 3D view: see the
crowd, the layout and the analytics at any past moment, run the simulation on from there, or save the run as a
replay file. Everything is runtime code and works in the packaged `.exe`.

- [Using it](#using-it)
- [Why not Unreal's replay system](#why-not-unreals-replay-system)
- [How it works](#how-it-works)
- [What a resume restores, and what it doesn't](#what-a-resume-restores-and-what-it-doesnt)
- [Layout objects](#layout-objects)
- [Replay files](#replay-files)
- [Settings](#settings)
- [Randomness](#randomness)
- [New crowd behaviour and the replay](#new-crowd-behaviour-and-the-replay)
- [Adding something to the recording](#adding-something-to-the-recording)

## Using it

The Simulation bar under the 3D view has a second row: the timeline and a `time / end` readout.
- **Click or drag the timeline**: the game pauses and shows that moment. The live crowd is hidden and the recorded
  one drawn in its place; the layout objects, gate counts and heatmaps go back to how they were. The status reads
  *Viewing the past*; hovering a ⚠ icon lists anything that couldn't be shown (see [Layout objects](#layout-objects)).
- **Run from Here** (the Run button while viewing the past): the simulation carries on from that moment, **kept to
  the recording up to its end** (a guided run, status *Following the recording*; see [Guided run](#guided-run)), then
  simulates and records freely from there. If the layout was edited at that moment, or is edited during the guided
  run, what was recorded after it no longer applies and **is dropped** (like branching off).
- **Live**: back to the end of the recording, still paused. Edits made while viewing the past are undone by this.
- **Play Replay** (while paused): plays the recording on the timeline, from the head (from the start when the head is
  at the end), and stops at the end, still viewing the past. Each frame is a seek (`StartPlayback`, then
  `AdvancePlayback` from the paused `Tick`, in real time from `FApp::GetDeltaTime`, at most `MaxPlaybackStep` a frame);
  the cumulative heatmap is rebuilt when it stops. A seek puts the layout back as recorded, so anything that edits it
  stops playback first: selecting an object, undo/redo, paste, every layout agent tool (floorplan Generate/Clear are disabled while viewing the past); also dragging the timeline,
  Run from Here, Live and Restart.
- **Speed slider** (0.25×–8×, after Play Replay): `UCrowdSimulationSubsystem::SetSpeed`, the world's time dilation,
  so the live simulation runs faster or slower; Play Replay goes at the same speed. The timeline stays simulation time.
  Above 1× it's a maximum: a frame never simulates more than `MaxSimStep` (0.1 s), since bigger steps let agents skip
  through throughput gates; on slow frames the subsystem's `Tick` lowers the dilation (`GetEffectiveSpeed`, shown in
  brackets on the slider; the full 8× needs 80 fps) and caps hitch frames through `MaxUndilatedFrameTime`
  (`HitchHeadroom` 1.5× the last frame; the level's own limit while paused, so the camera keeps real time then).
- **Restart Simulation** starts a new, empty recording, on the latest layout (it goes back to the end first). So does
  loading a layout or opening a project. Saving a layout while viewing the past saves the past layout.
- **File → Save / Load Replay...** saves the recording as a `.ccreplay` file or loads one. A loaded replay replaces
  the run: it's shown paused at its end, and Run from Here carries on from any moment of it.

Only time the simulation ran is recorded: paused time doesn't count, so the timeline is simulation time.

## Why not Unreal's replay system

Unreal's replay (`UDemoNetDriver`) records **replicated** actors and plays them back in a separate, reloaded world
that can only be watched. The crowd is Mass entities and the layout is actors placed at runtime, neither
replicated; making them so (MassReplication plus replicating every layout actor) would still not allow editing a
past moment or running on from it. So the replay is a recorder of our own, built on the same state the layout
editor's undo and save/load already use.

The simulation is **not deterministic**: random choices are seeded per agent and per spawner (see
[Randomness](#randomness)), but movement, avoidance and collision depend on frame times and neighbours. So a past
moment can't be re-simulated from the start: it is rebuilt from what was recorded.

## How it works

`UCrowdReplaySubsystem` (world subsystem, Game and PIE worlds, ticks while paused) owns the recording:
- **Time axis**: `FReplayClock`, simulation seconds since the recording started (world time minus an offset). Resuming
  at a past moment rebases it, so the recording continues from there.
- **Agent track** (`FReplayAgentTrack`, plain data, no world): every `AgentSampleRate` (10 Hz) one Mass query over
  spawner agents (`FCrowdAgentFragment` + `FTransformFragment` + `FControllerIndexFragment` + const shared
  `FControllerStorageFragment`) adds a sample:
  - a pose per agent: 8 bytes (`FReplayPose`: 2 cm steps from a recording origin, about ±655 m; 16-bit yaw).
    About 4.8 KB per agent-minute: 300 agents for 30 minutes take about 45 MB;
  - its state when it changes (`FReplayAgentState`): step index, target waypoint (registered class + name),
    destination, wander and arrived-in-crowd flags;
  - once per agent: its spawner, entity config, personality (its id in the shared personalities, with its name and colour
    for a stand-in if it's deleted later; a `PP_*` asset by path), rolled `FCrowdPersonality`, and its
    step list (stored once per distinct list);
  - every spawner's batch timer (`ASpawnerWaypoint::GetSpawnTimerState`).
  Skipped while Mass is processing.
- **Other tracks** (`IReplayTrack`, registered with `RegisterTrack`): recorded, sought, truncated and saved in step
  with the agents. LayoutEditor registers the layout track (below).
- **Scrubbing** (`BeginScrub` / `Seek`): pauses, records the current moment (so Live comes back to edits made while
  paused), hides the `AMassVisualizer` actors and spawns an `AReplayPreviewActor`, one instanced static mesh with an
  instance per agent at the interpolated pose. Mass doesn't run while paused, so the live crowd can't be moved; the
  preview's mesh is the entity config's `UMassVisualizationTrait` static mesh, or `PreviewMeshFallback`. Each seek
  also puts the heatmaps' live map at that moment; letting go of the timeline (`SettleSeek`) rebuilds their
  cumulative map from the start up to it (`ADensityHeatmap::AddRecordedSample`, samples 0.2 s apart). Both are done by
  `FHeatmapReplayTrack` (LayoutEditor) through the tracks' `Seek` and `Settle` hooks: CrowdReplay has no heatmap code.
  The track skips the rebuild when the heatmaps already show that moment: `BeginScrub(LiveTime, bLiveIsRecordedEnd)`
  tells it what they show when scrubbing starts (the live end, or another moment after a guided run), and
  `OnRecordingReplaced` (called after a replay file is loaded) that they show a run that's no longer the recording.
- **Resume** (`PlayFromHead` → `RestoreAtHead`): tracks truncated at the head unless a guided run follows
  (`CanKeepFuture`: there is a recording after the head and every track `MatchesRecordingAt` it); every spawner agent
  destroyed; spawner timers put back (`RestoreSpawnerTimers`); agents alive at the head made again
  (`SpawnRecordedAgents`) with `UMassSpawnerSubsystem::SpawnEntities` and the same
  set-up as spawning (`ASpawnerWaypoint::InitAgentSteps` and `PlaceAgent`, which `SpawnAgent` uses too) plus the
  recorded step, personality, profile, destination and target waypoint (`AddAgentToWaypoint`), and adopted by their
  spawner (`AdoptAgents`) so Restart and deleting the spawner remove them. Without a guided run the agent track is
  cut at the head and goes on with the new entities. Mass draws the new agents only once it runs, so the preview stays and the crowd
  hidden until the frame after the first one seen unpaused. The resume message counts the agents made again and any
  that couldn't be.
- **Cap**: beyond `MaxRecordedMinutes` (plus 30 s) the oldest part is dropped (`TrimBefore`).
- **Live** (`ReturnToLive`): the hidden live crowd is shown again and the tracks seek to the end. If a seek deleted or
  made again a spawner or waypoint (`IReplayTrack::HasSeekDisturbedSimulation`), the hidden crowd isn't the end's
  any more (a deleted spawner destroys its agents), so the end is resumed from the recording instead. The cumulative
  heatmap is only rebuilt if a seek changed it.
- If something unpauses the game while the past is shown (not through Run from Here), the shown moment becomes live.

## Guided run

When the rest of the recording is dropped instead (an edit at the head, or during the run), `BranchRecordingAt` fires `OnRecordingCut(OldEnd, NewEnd)` and the editor says so; Run from Here asks first when `CanKeepFuture()` is false ([LayoutEditor.md](LayoutEditor.md#unsaved-changes-and-confirm-prompts)).


Run from Here doesn't throw away the rest of the recording. The live simulation runs on from the head (StateTree,
path following, avoidance), but `AdvanceGuidedRun` (from `Tick` instead of recording) keeps it to the recording until
the recording's end:
- **Nothing is recorded** meanwhile: the recording already holds this stretch. The timeline head shows the live moment.
- **Births and deaths are the recording's.** Spawners are held (`UCrowdSimulationSubsystem::SetSpawningHeld`, checked
  in `ASpawnerWaypoint::Tick`, so spawners placed meanwhile too). An agent that appears in the recording is made
  (`SpawnRecordedAgents`); one gone from it is destroyed.
- **Positions** (`CorrectAgents`, every frame): each agent is pulled across the floor towards its recorded position at
  that moment (interpolated, like scrubbing), the distance halving every `GuidedCorrectionTime`. One more than
  `GuidedRebuildDistance` off is made again there.
- **Decisions**: an agent whose step or target waypoint has differed from the recording for `GuidedStateGrace`, or
  that despawned while the recording still has it, is made again with the recorded state and seed (its StateTree
  starts from the root, as on a resume). The grace lets an agent a moment early or late at a waypoint catch up by
  itself. Agents are tracked by recorded index → live handle (`GuidedAgents`); `ClassifyGuidedAgent` decides per agent
  (none, pull, make again). Agents that can't be made (spawner or steps gone) are logged and not tried again.
- **The layout follows the recording**: every `LayoutSampleInterval` each track is first asked whether the world is
  still as it put it (`IReplayTrack::MatchesRecordingAt`; the layout track compares every object's
  `FLayoutObjectState`, the dry-run counterpart of `Seek`; map objects it can't bring back and types not in the
  palette don't count). If the moment now differs (an edit recorded then), the editor drops its selection
  (`OnGuidedLayoutChanging`) and the tracks are sought to it, so later recorded edits come back. Gates count live
  crossings throughout.
- **Handover** at the recording's end (`FinishGuidedRun`): the agents at the end are linked to their live entities
  (`BranchRecordingAt`: `AgentTrack.Truncate` + `RestoreAt`, which drop nothing there), tracks truncated, spawner
  timers and streams put as recorded then (run on by the time since that sample), spawning released; recording
  carries on.
- **Ends early**:
  - The layout was edited (UI, undo, paste, layout agent): the recording is cut at the last moment it was followed
    and the free run goes on with the edit. Agents born in the recording after that moment are removed, as their
    spawners, put back as then, make them again.
  - Scrubbing, Play Replay or loading a file: the run stops following without dropping anything. The live crowd is
    then behind the end, so **Live** makes the end's crowd from the recording (`bLiveCrowdStale`), and Run from Here
    starts a new guided run.
  - Restart or a new recording.

It's close to the recorded run, not identical: positions drift between corrections, and agents made again plan new paths.

## Timeline markers

Spans of the timeline worth a look, drawn as translucent bands over it. CrowdReplay only holds and draws them; what
they mean is up to whoever sets them:
- `SetMarkers(Source, Markers)` replaces one source's list (`FReplayTimelineMarker`: `Start`, `End`, `Label`, `Color`,
  optional `Focus` point; markers compare field by field), and does nothing if that list is unchanged;
  `ClearMarkers(Source)`; `GetMarkers()`. There is no change event: the timeline reads `GetMarkers()` every frame. Not
  saved in replay files: their source works them out again from the recording.
- `GetRecordingRevision()` goes up only when the whole recording is replaced (`ResetRecording`: Restart, a layout
  loaded; a replay file loaded): a source then measures everything again.
- Trimming to the cap and cuts (`BranchRecordingAt`: Run from Here after an edit, the end of a guided run) don't change
  the revision: every sample left keeps its index and what was recorded at it (`FReplayAgentTrack::GetBaseSample`,
  `GetEndSample`, `GetSampleTime`). A trim raises `GetBaseSample()`. A cut drops the samples after it and the recording
  goes on from there, reusing those indices at other times (the first may be a new sample at the cut time). So a
  source that measured up to sample N sees a cut by `GetEndSample() <= N` or `GetSampleTime(N)` differing from the
  time it saw, and drops what it measured after the last sample whose time still matches.
- In the Simulation bar: hovering a band shows its label, times and, for a marker with a `FocusTime` and `Focus`
  (congestion: its worst moment), a picture of that moment (`UImGuiSystem::DrawMarkerTooltip`, `UReplaySnapshotSubsystem`,
  see below); clicking it (without dragging) seeks to the moment clicked and, if it has a focus, moves the camera to a
  clear view of that point (`UImGuiSystem::JumpToMarker`, `FocusCameraOn`, using `FrameCameraOn`: see
  [LayoutEditor.md](LayoutEditor.md#camera-framing)). With no clear view, the replay message says how much of the spot
  is in sight (nothing is said when there's no pawn to move).
- The one source today is **congestion** (`UCongestionMarkerSubsystem`, LayoutEditor): every recorded sample is
  measured with an `FDensityProbe` per level of each heatmap (CrowdHeatmap), each cell judged by its kind of area's Fruin table, and runs at or above each level D, E, F for at least
  `MinCongestionSeconds` become bands in that level's LOS colour with their worst spot (by its kind of area's table) as the focus; bands are
  drawn opaque, so the worse level covers the milder one it lies in. The Congestion filter (checkboxes per level, Clear filter = all) and the
  ◀ ▶ buttons (previous / next shown band) sit after the speed slider. See [CrowdHeatmap.md](CrowdHeatmap.md).
- **Pictures of a marker's moment** (`UReplaySnapshotSubsystem`, LayoutEditor; `FindOrRender(Marker)`):
  - When: once the pointer has rested on a band for `UImGuiSystem::SnapshotHoverDelay`, so sweeping across the timeline
    renders nothing. The delay is keyed on the marker's source and start, which stay while a live congestion's band
    grows (its end doesn't).
  - Cache: `Width` × `Height` pictures, up to `MaxCached`, least recently used dropped; all dropped, and the picture's
    crowd actor made again (its mesh comes from the recording), when the recording is replaced
    (`GetRecordingRevision`). Dropped textures are let go a few frames later (`ImGuiTextureLifetime::ReleaseAfterDrawn`,
    shared with the Add palette's thumbnails), as ImGui may still draw them.
  - Throttling: every new picture waits for the GPU. A live congestion's worst moment and spot move as its peak rises, so
    a band (same `Start`) that had a picture made less than `LiveBandRefreshSeconds` ago gets that one back; a band whose
    picture couldn't be made returns null for `FailureRetrySeconds` before it's tried again.
  - How: one scene capture (`SCS_FinalColorLDR`) with `bCameraCutThisFrame`, so exposure starts afresh rather than
    adapting from the last picture (the project's auto exposure is off, `r.DefaultFeature.AutoExposure=False`; this
    only matters in a level whose post-process volume turns it on), and post-process materials off (the layout
    editor's selection outline is one, in an unbound volume). Read back into an opaque `UTexture2D` for `ImGui::Image`:
    scene captures leave alpha empty, and the picture would be drawn see-through.
  - What: the view `FrameCameraOn` finds for the focus from `MakePlayerFramingRequest` (along the player's heading,
    pawn and gizmo not in the way). It shows the recorded crowd at `FocusTime` (a preview actor from
    `UCrowdReplaySubsystem::SpawnPreviewActor`, visible to scene captures only and emptied right after, so other
    captures such as the layout agent's never see it) in the layout as it is when the picture is taken. Left out: every
    other crowd (`UCrowdReplaySubsystem::GetCrowdDrawingActors`: the live Mass visualizers and the scrubbed crowd), the
    heatmap overlays, the player's pawn and gizmo; the ImGui panels and HUD are never in a scene capture.
  - Caveat: the picture is taken the first time it's shown and then cached, with the layout and the player's heading of
    that time: a layout edited since that moment shows as it was when the picture was taken, not as it was then, and
    the view may differ from a later jump's. Meant to grow into report screenshots.

## What a resume restores, and what it doesn't

Restored: each agent's position, heading, step, target waypoint and destination, personality and profile, steps;
spawner timers; layout objects; gate counts and their flow-rate window; heatmaps (cumulative from the recording).

Not restored (they start afresh):
- the StateTree's place: each agent starts again from the tree's root. Claim Waypoint keeps the restored target
  (`ClaimWaypointTask` returns early when `TargetWaypoint` is set), so it walks on to the same waypoint; an agent
  that was lingering or waiting re-rolls;
- remaining Wait / Linger / Retry times, the current path (planned again), velocity and avoidance state;
- agents on their End step (they would despawn on their first frame);
- agents whose spawner or step list can't be found any more (counted in the resume message);
- a spawner's Pause spawning, the camera, the selection, undo history.

Agents of the old `ACrowdSpawner` (`Prototype1`) aren't recorded: they have no steps.

## Layout objects

`FLayoutReplayTrack` (LayoutEditor; registered by `ULayoutReplaySubsystem` at BeginPlay):
- **Names:** a renamed point (layout editor Name box, 2026-11-24) is a recorded change like any other, and a seek renames it back (`FLayoutObjectState::ApplyTo` calls `SetWaypointName`). A rename refused because another point still holds the name is retried after the rest of the seek (`LayoutWaypointNames::ApplyWaypointNames`, shared with layout loading); two points that swapped names first move aside to a free `<name>~`, and one whose name is still taken after that keeps the name it had before the seek (logged as a warning). Agents' steps and samples recorded by the old name still find the point through the waypoint subsystem's alias.
- Nothing reports that an object moved (the gizmo moves actors directly), so every `LayoutSampleInterval` (0.25 s)
  each layout object's `FLayoutObjectState` is refreshed and compared with its last recorded one. A change is an
  event: placed or changed (the whole object: type name, level actor name, state) or deleted. Objects have the
  track's own ids, as undo's are cleared by every layout load.
- Gate counts are recorded when they change; a drop is a Reset counts.
- The track resets at BeginPlay, possibly before the level's waypoints, spawners and gates are adopted and named: its
  first recording, if within 0.5 s, is stamped at the start, so they don't vanish when seeking to 0.
- **Seek** works like undo (`ULayoutUndoRedoSystem::ApplyChange`): objects not there at that moment are deleted,
  existing ones get `ApplyTo` (the same actor keeps its spawned agents and waypoint claims), missing ones are made
  again with `SpawnObjectAt` + `ApplyBeforeBeginPlay` (so waypoints get their name back). Then gate counts are put
  back (`AThroughputTrigger::RestoreCounts`).
- **Level objects** (the map's own) are never deleted by a seek, since they couldn't come back: one deleted at that
  moment stays shown. One deleted since can't be shown. Both are listed in the ⚠ tooltip.
- An imported model type not in the palette is left out (⚠).
- A seek that changes anything clears undo history; the timeline takes the gizmo off and clears the selection.
- Edits made while viewing the past are kept by Run from Here (they're recorded right after it) and undone by Live
  or another seek.

## Known gaps

- After a seek, the cumulative heatmap is rebuilt from the recording: it counts Mass agents only (not `AgentClass`
  pawns), at 0.2 s steps, and only the time still kept. Live keeps the heatmap's own map only if no other moment was
  settled on. Snapshotting the cumulative arrays at `BeginScrub` would fix it.
- Restart while viewing the past after a disturbing seek rebuilds the crowd at the end (`ReturnToLive`) only for
  Restart to remove it: wasted work, not wrong.
- A spawner made again by a seek comes back with Pause spawning off (not in `FLayoutObjectState`).
- Not yet tried in PIE or the `.exe`: the preview mesh, hiding the visualizer, and agents walking on after a resume
  (tests resume real entities but don't tick Mass).

## Replay files

`.ccreplay`, in `Saved/Replays` (editor and PIE) or `%LOCALAPPDATA%/CrowdCrush/Replays` (the `.exe`), like named
layouts. Format (little-endian `FArchive`):
- header: magic `CCRP`, file version (1), compressed flag, uncompressed size;
- payload (zlib when `bCompressFiles`): recording version, level package name, start and end time, the agent track
  (its own version first: 2 since random seeds were added, 3 since the personality's Defiance and the agent's `bLastWalkFailed` (lane zones) were added, 4 since the personality's id, name and colour (`ProfileRef` is the id; `CrowdReplay::ResolveRecordedProfile`: the personality with that id even renamed, else a stand-in with the recorded name and colour, else for an older file the copy of the asset path), 5 since the personality's `bDisabled`, 6 since its `BlockedZones`, 7 since `bAboardLift`/`LiftExit`: an agent in a lift's cabin is recorded as getting out at its stop and restored there, the cabin's own state is the lift track's; older versions still load), then each track as `name + byte block` (its own version first; a track this build doesn't
  have is skipped).

Every version is checked: a file with a newer one is refused. Steps are stored by path with the mode by name
(`FControllerEntryPaths`, shared with layout files). Loading reads and checks the whole file before anything is
replaced (`ReplayArchive::SerializeArray` bounds every count by the bytes left; the agent track checks its indices;
each track's `CanLoad`), so a damaged file, or one from a newer build, leaves the run as it was.

Object references are paths; step types go through `[CoreRedirects]` on load like layout files. Loading pauses,
removes the live crowd, replaces the layout's placed objects with the replay's (level objects matched by name) and
shows the end. A replay recorded on another level loads with a warning. Imported model files aren't in the replay.

## Settings

Project Settings → Game → **Crowd Replay** (`UCrowdReplaySettings`, `DefaultGame.ini`):
`AgentSampleRate` (10 Hz), `LayoutSampleInterval` (0.25 s), `MaxRecordedMinutes` (30), `PreviewMeshFallback`,
`PreviewMaterial` (e.g. a tint for the scrubbed crowd), `bCompressFiles`; for the [guided run](#guided-run)
`GuidedCorrectionTime` (0.3 s), `GuidedRebuildDistance` (2 m), `GuidedStateGrace` (1 s).
A mesh or material set here is loaded by soft path: put it somewhere `DirectoriesToAlwaysCook` covers.

## Randomness

Scrubbing involves no random choice at all: it plays recorded poses. For **Run from Here**, every random choice draws
from a seeded `FRandomStream`, never `FMath`, and the replay records where each stream was, so a resumed run makes
the same choices again:

- **Each agent** has its own stream, `FCrowdAgentFragment::Random`, seeded by its spawner. It also keeps
  `DecisionSeed`: the stream's seed at its last *decision point* (`MarkDecisionPoint`, called when it spawns, claims a
  waypoint after picking it, and releases one). The replay records `DecisionSeed` in `FReplayAgentState`, and
  `RestoreAtHead` seeds the stream with it. A restored agent's StateTree starts again from its root, so it redoes
  everything since that decision point with the same numbers.
- **Each spawner** has its own stream, `ASpawnerWaypoint::spawnRandom`, seeded afresh in BeginPlay and
  `RestartSpawning`. It is recorded with the spawner's timer (`FSpawnTimerState::RandomSeed`,
  `FReplaySpawnerTimer::RandomSeed`) and restored with it. Its next batches come at the same times, at the same
  points, with the same personalities and agent seeds.

| Random choice | Where | Stream | In the replay |
|---|---|---|---|
| Waypoint of a set | `CrowdDestinationChoice::ChooseWaypoint` (Claim Waypoint; the old `ChooseRandomWaypoint` when it can't weigh) | Agent: one draw when it weighs, one more for the fallback | Result in the state (class + name), kept on a resume (Claim Waypoint returns early when it has a target). The pick weighs live costs (queues, crowds, vision), not only the seed, so a resumed agent that claims again may pick another member |
| Point inside the waypoint's area | `GetWalkDestination` (Claim Waypoint) | Agent | `Destination` in the state |
| Linger and wander rolls | Personality Roll condition | Agent | Rolled again from the decision point: same results |
| Linger and wait durations | Pick Duration | Agent | Same |
| Personality, walk speed, personal space | `UCrowdPersonalityProfile::Roll(Stream)` | Spawner | Stored once per agent |
| Agent's own seed | `ASpawnerWaypoint::SpawnAgent` | Spawner | `DecisionSeed` in the state |
| Spawn position in the spawn area | `ASpawnerWaypoint::SpawnAgent` | Spawner | Poses are recorded |
| Wait before the next batch | `spawnDelayVariance` | Spawner | The spawner's timer and stream |
| New destination when a waypoint moves or the navmesh rebuilds | `RefreshAgentsOf` | Unseeded, one point for all its agents | `Destination` in the state |
| Wake-up spread after a navmesh change | `SignalAgents` | Unseeded | Not recorded (timing only) |
| Wander's target point | Engine task Find Random Reachable Target in `ST_Crowd` | Unseeded (engine) | Not recorded: a resumed wanderer walks somewhere else |

What is the same after Run from Here, and what isn't:
- **The same**:
  - each agent's next waypoint of a set and point in it;
  - its linger and wander rolls and their durations, in the order it meets them;
  - each spawner's batches.
- **Not bit-identical**:
  - Positions drift: avoidance, collision and path following depend on frame times and on the neighbours.
  - Choices that depend on timing can go differently, such as a Retry after a failed path, a crowd arrival, or a
    re-plan after a navmesh change. After such a branch the agent's later draws shift, because it takes numbers from
    its stream in a different order.
  - An agent that was mid-linger lingers again from the start, for the same duration: the tree restarts at its last
    decision point.
- **Old recordings**: a version 1 file has no seeds (`bHasSeed` is false). Its agents and spawners get fresh seeds, as
  before seeds were recorded.

A waypoint deleted since is picked again from the step. A waypoint that moves and settles gives its agents a new
random point (the waypoint subsystem's own behaviour).

## New crowd behaviour and the replay

Scrubbing only plays recorded positions, so it shows any behaviour correctly. **Run from Here** rebuilds agents from
a fixed set of recorded fields: anything new outside it starts afresh on resume, silently. When agent behaviour
changes, check this list.

Works without replay changes:
- StateTree tasks and conditions that only read fragments the replay already restores: restored agents start their
  tree from the root and run them.
- Fragments added by `DA_CrowdAgent`'s traits: restored agents are spawned from the same entity config.
- Set-up of new agents done in `ASpawnerWaypoint::InitAgentSteps` or `PlaceAgent`: spawning and resuming both call
  them. **Set-up written anywhere else in `SpawnAgent` is skipped on resume**: put it in those two.
- Smart pathing's reconsidering state (`UCrowdZoneSubsystem::Reconsidering`, a handle-keyed map: the baseline wait an agent compares its route with, when it looks next): deliberately not recorded; a restored agent starts afresh (its first look after resuming is its new baseline).
- New step types (e.g. Loop or Queue once they do something): step lists are stored by type path.

Needs replay work, or it's lost on resume:
- **A new random choice** must draw from the agent's `Crowd.Random` (or the spawner's `spawnRandom`), never `FMath`,
  or a resumed agent rolls differently. Use a task's `GetDependencies` with `FCrowdAgentFragment` as **ReadWrite**,
  because drawing advances the stream. A new task that changes what the replay records of an agent (step, target,
  destination, a new recorded field) calls `Crowd.MarkDecisionPoint()` after its draws.
- **A new field the behaviour depends on** in `FCrowdAgentFragment`, `FControllerIndexFragment` or
  `FCrowdGroundFragment`, or a new per-agent fragment: record and restore it (checklist below). The test
  `CrowdCrush.Replay.Contracts.AgentFieldsKnown` fails on a field of those three it doesn't know, until it's added to
  its Recorded list or to NotRecorded with the reason. A new fragment needs adding to that test too.
- **StateTree instance data** (a task's own state, e.g. a queue position or a timer) isn't recorded: move what must
  survive into a fragment field and record that.
- **State kept outside Mass and keyed by entity handle** (a subsystem's list of agents, e.g. a future queue):
  resumed agents are new entities with new handles, so `RestoreAtHead` must rebuild it, as it does waypoint claims
  with `UWaypointHandlerSubsystem::AddAgentToWaypoint`.
- **Which agents are recorded:** only entities with steps (`FControllerIndexFragment` and the shared
  `FControllerStorageFragment`), and only ones an `ASpawnerWaypoint` spawned can be made again (the spawner is found
  through its `GetSpawnedAgents`). Agents from another spawner class need `SampleAgents` and `RestoreAtHead` taught
  about it.
- **Animated agents:** the scrub preview draws one instanced **static** mesh, from the entity config's
  `UMassVisualizationTrait::StaticMeshInstanceDesc`. If `DA_CrowdAgent` moves to skinned or animated meshes, the
  preview draws `PreviewMeshFallback` instead (nothing if it's empty), unposed: `AReplayPreviewActor` would need to
  learn the new representation.

## Lifts

`FLiftReplayTrack` (CrowdReplay, registered by `UCrowdReplaySubsystem` itself; track name `Lifts`, version 1) records every lift's cabin pose (`CrowdLift::FCabinPose`: phase, stop, target, direction, seconds into the phase, height, calls and requests) every 0.1 s, only when one differs from the last sample (a resting cabin costs nothing). A seek puts each lift's cabin in the pose recorded at that moment (height and phase seconds eased between two samples of the same trip); the lift actor draws it on its next tick, which runs while paused, so the cabin travels, its doors open and its arrows light in the replay, with the recorded riders (their poses are the agent track's) in it. Lifts are matched by where their cabin stands (`FCrowdLiftSetup::CabinCentre`, within 1 m), not by id, since ids are made again whenever a lift is. Run from Here carries on from the pose with riders placed where the lift would let them out (`bAboardLift`), so the cabin runs empty. Test `CrowdCrush.Replay.Lift`. Not seen by eye.

## Adding something to the recording

- **New per-agent state** that matters on resume:
  - add it to `FReplayAgentState`, and to its `IsSameAs` and `Serialize`;
  - bump `FReplayAgentTrack::Version`, and read the new field only when the file's version is new enough, so older files
    still load (as `DecisionSeed` does from version 2);
  - fill it in `SampleAgents` and apply it in `RestoreAtHead`;
  - list the field as Recorded in `CrowdCrush.Replay.Contracts.AgentFieldsKnown`.
- **A new layout setting**: add it to `FLayoutObjectState` (undo and copy need it anyway) and to
  `FLayoutObjectState::Serialize`, then bump `FLayoutReplayTrack::Version` (2: lane zones' settings, read only from version 2 files; 3: waypoints' arrival area and tolerance; 4: Density Areas' kind of area; 5: a spawner's personality by id, and its asset (`PersonalityAsset`, which older files' asset path is read into); 6: made by the floorplan importer (5 on branch weixuan-v2 alone)).
- **A new part of the world** (e.g. trains): implement `IReplayTrack` in the plugin that can see it and register it
  with `UCrowdReplaySubsystem::RegisterTrack` at BeginPlay. Give it a unique `GetTrackName`.
