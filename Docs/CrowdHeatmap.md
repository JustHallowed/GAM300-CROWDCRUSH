# Crowd heatmap and density probe (CrowdHeatmap plugin)

The density heatmap, the probe that measures density, Fruin's levels of service per kind of area (walkway, stairway,
queuing), levels for stacked floors and the Density Area box, in a plugin of their own that depends on none of ours
(moved out of CrowdAnalytics on 2026-11-17; CrowdAnalytics keeps the throughput gate). Anything that wants density
numbers uses the probe; nothing in this plugin knows about the replay, the layout editor, escalators or the navmesh.

Kinds of area, levels and the Heatmap panel were added on 2026-11-22: covered by tests (`CrowdCrush.Heatmap.*`); levels,
the Show areas planes and Density Areas over escalators seen working in PIE the same day; not yet tried in the `.exe`.

## ADensityHeatmap

`DensityHeatmap.h`: the `Area` box sets the measured region; agents (`AgentClass` pawns and every Mass entity with an
`FTransformFragment`) are bilinearly splatted onto a `CellSize` grid every `UpdateInterval`, turned into people/m²,
written to a transient texture and projected by a downward decal (`/Game/Heatmap/M_DensityHeatmap`).
- Live (smoothed over `SmoothingTime`) or Cumulative (`ResetCumulative`) mode; Fruin LOS A–F colours (default), each
  cell by the table of its kind of area (below), or a gradient up to `MaxDensity`. Query: `GetDensityAt(Location)`,
  `GetAreaTypeAt`, `GetLevelOfServiceAt`, `GetPeakDensity()` (densest cell), `GetWorstLos()` (worst level of service of any cell,
  each by its own table), `GetLevelPeaks()` (both per level).
- Settings as one struct (`FDensityHeatmapSettings`: Fruin tables, levels, colours, mode, smoothing, cell size):
  `GetSettings` / `ApplySettings` (made valid first; only new level heights or cell size make new, empty grids). The
  layout editor saves them with the layout ([below](#the-layouts-side-heatmaplayoutsubsystem)).
- The grid maths is one `FDensityProbe` per level (`FDensityProbe::FromHeatmapLevels`, kept in `FDensityHeatmapLayer`
  with that level's densities, texture and decal), so the heatmap and probes made the same way give the same numbers.
- `GetSetupRevision()` goes up when what's measured changes in a way the `Area` and `CellSize` don't show (levels, area
  boxes, Fruin tables), so the congestion markers know to measure again.
- `AddRecordedSample` / `RefreshDisplay` show recorded positions (the replay timeline's heatmap track in LayoutEditor).
- A heatmap moved, turned or resized any way (`SetActorLocation` as well as `SetArea`) re-measures its area: `Sample`
  and `AddRecordedSample` set the probe up again when the `Area`'s transform, extent or `CellSize` no longer match it
  (the grid and texture are made again only if the number of cells changes).
- Ticks in `TG_PostUpdateWork` and skips the Mass query while `IsProcessing()`.
- Levels without one get it from `URuntimeHeatmapSubsystem` (LayoutEditor), sized to the layout.

## Kinds of area and Fruin's tables

`FruinScale.h`: `EFruinAreaType` Walkway / Stairway / Queuing, and `FFruinScale`, the density (people/m²) each of B–F
starts at (A at 0). `FFruinScales` holds one per kind (`ADensityHeatmap::Scales`); the standard values are Fruin's
(*Pedestrian Planning and Design*, 1971, ft² per person turned into people/m²):

| Kind | B | C | D | E | F |
|---|---|---|---|---|---|
| Walkway | 0.31 | 0.43 | 0.72 | 1.08 | 2.17 |
| Stairway | 0.54 | 0.72 | 1.08 | 1.54 | 2.70 |
| Queuing | 0.83 | 1.08 | 1.54 | 3.59 | 5.38 |

- `GetLevel(Density)`, `GetMinDensity(Level)`, `MakeValid()` (rising, at least 0.01 apart).
- `GetLevelValue(Density)`: the level as a number (0 at A's start, 1 at B's, ... 5 at F's, straight lines between, on
  past F), so densities of different kinds can be compared: a cell is at level L or worse when it reaches L's index.
  The congestion markers and `GetWorstLos` use it. `FruinLOS::GetLevelFromValue` turns it back into a letter, and
  `FruinLOS::GetLosColor` gives each level of service the heatmap's colour (the panel's legend uses the same).
- `GetFruinAreaTypeName` / `FindFruinAreaType` (case ignored): the kinds' names in layout files, the UI and the layout
  agent.
- In code and comments, "level" is a floor of the station (`FHeatmapLevel`) and "LOS" a level of service.
- `FruinLOS::GetLevel` / `GetMinDensity` are the standard walkway table, for code with no kind at hand.
- Where a kind comes from: `ADensityHeatmap::SetAreaBoxes(TArray<FDensityAreaBox>)`, boxes (a box component's
  transform and unscaled extent; only the turn about the vertical counts: a pitched or rolled box is taken as if level,
  `GetYawOnlyTransform`) marking the cells whose centre is inside one
  across the floor, on the levels its height reaches into; later boxes win; the rest is walkway. CrowdHeatmap doesn't
  know where boxes come from: the layout editor gives escalators (stairway) and Density Areas.
- **`ADensityArea`** (`DensityArea.h`): the placeable box (layout editor type **Density Area**), its `AreaType`
  (default Queuing), drawn as lines in its kind's colour (`GetAreaTypeColor`: walkway green, stairway orange, queuing
  purple), no navmesh effect; it blocks no trace channel (`SetClickable` turns on query collision with every channel
  ignored), so placing objects on the floor under it, other clicks and the crowd audio's probes go through it, and the
  layout editor's `TraceUnderMouse` finds it with a trace against its box alone (`LineTraceComponent`), winning over what's
  behind it unless that's an object standing inside it (like a lane zone); 1 m per unit of scale (default 5 × 5 × 2 m), pivot
  in its middle. Keep it on its own floor: its height decides which levels it marks.

## Levels

A station with a platform above a concourse: `ADensityHeatmap::Levels` (`FHeatmapLevel`: name, floor height, shown).
No levels: one grid over the whole area, as before.
- `HeatmapLevels::GetBands`: each level takes the agents from halfway down to the level below up to halfway to the
  level above (the lowest from the area's bottom, the highest to its top; a band's top belongs to the next one), so an
  escalator is split at its middle and floors never stand in two bands.
- Each level has its own grid, texture and decal (the `Decal` component for the lowest, made at runtime for the rest),
  the decal covering only its band: it colours its own floor and its half of an escalator, not the floors above or
  below. A hidden level (`bVisible` false) isn't drawn (from above, hiding the platform shows the concourse under it).
  `SetHeatmapVisible` / `IsHeatmapVisible` show or hide all of them. `GetLevelBands()` gives each level's band (what other
  plugins use); `GetLevelLayers()` (the grids themselves) is for tests.
- `HeatmapLevels::Detect(Patches)`: levels from flat walkable patches (height, area): patches within 25 cm of each other
  are one floor (area-weighted height), floors under 20 m² are dropped (box tops, landings, stair treads), floors less
  than 2.5 m apart are one level at the bigger one's height (a mezzanine closer than that has to be added by hand);
  heights in whole cm.
- `HeatmapLevels::HaveSameHeights(A, B, Tolerance)`: as many levels, each within the tolerance. With 0 it decides whether
  a heatmap's grids are made again (a rename or hide doesn't: nor does it change `GetSetupRevision`, so the congestion
  markers aren't measured again for it) and whether a level was edited by hand; with `FDetectParams::FloorTolerance` (25
  cm) whether detected levels replace the current ones, so a wall placed on a floor doesn't wipe the maps.
  `MakeLevels` names them "Level 1", "Level 2"... from the bottom, keeping the previous names (by height) when the count
  is the same.

## The layout's side (UHeatmapLayoutSubsystem)

`UHeatmapLayoutSubsystem` (LayoutEditor, Game/PIE, ticks while paused) is the glue:
- Owns the layout's `FDensityHeatmapSettings` and gives them to every heatmap in the world (the runtime one, or the
  level's own; before any layout sets them, the first heatmap's own settings are the starting point). Saved in the
  layout file's `Heatmap` (version 13: `Settings` and `bAutoLevels`); a file without it gets the defaults.
- Every 0.5 s collects the area boxes (`CollectAreaBoxes`: each escalator's walkway box as a stairway, then Density
  Areas in layout order) and gives them to the heatmaps when they change.
- Levels: while `bAutoLevels`, found again 0.5 s after the navmesh finishes building
  (`OnNavigationGenerationFinishedDelegate`; also at BeginPlay and after a layout load) from the navmesh polygons inside
  the heatmaps' areas tilted under 10° (`CollectWalkablePatches`: escalator ramps and slopes left out). Adding, removing
  or moving a level by hand (`SetSettings`) turns it off; renaming or hiding one doesn't; `DetectLevels` turns it on.
- **Show areas** (`SetShowAreas`, session only): each visible level as a see-through slab in its colour (`GetLevelColor`)
  across each heatmap 5 cm above its floor, and the splits halfway between levels (where an escalator's agents go from
  the lower level's grid to the upper's) as fainter white slabs: real 3D objects, so they pass through walls and hide
  behind floors. Transient `StaticMeshActor`s the subsystem owns (`AreaPlanes`; removed when hidden or with the world),
  made from the engine cube and `Widget3DPassThrough_Translucent`, both hard references set by `ConstructorHelpers` so
  they're cooked; no collision, navmesh effect or shadow; updated every frame while shown.
- The **Heatmap** panel (View → Heatmap, `ImGuiHeatmap.cpp`, one function per section): **Show areas** (the planes
  above, plus outlines over the 3D view: each heatmap's measured box in orange, each level's floor labelled with name and
  height, each split labelled with the levels either side; they stay on with the panel closed; the outlines and labels
  trail one frame behind a moving camera, like every ImGui overlay (Known problems in CLAUDE.md), the planes don't) and
  each heatmap's centre, size and height range; the levels (show, name, floor height, worst level now,
  add / remove, Detect levels), the three Fruin tables (editable, Reset to Fruin), the kinds of area legend, colours,
  gradient maximum, mode (with Reset for cumulative), smoothing, cell size. Not undoable (layout-wide, like the floorplan
  settings). A selected Density Area's panel has its kind.

## FDensityProbe

`DensityProbe.h`: plain C++, no world or actor, so density can be measured from any positions — live agents or
recorded ones.
- `Configure(AreaTransform, Extent, CellSize)`, or `FDensityProbe::FromHeatmap(Heatmap)` (its whole box and cells, all
  levels added up and every cell a walkway: matches the heatmap only without levels or area boxes; tests use it).
- `Measure(Positions)` → `FDensityProbeResult { PeakDensity, PeakLevelValue, PeakAreaType, PeakLocation }`: people/m²
  of the peak cell (the densest), and its centre across the floor at the height of the people in it (their Z weighted by what each put into that cell, its
  2×2 bilinear footprint; the box's bottom if nobody, `ZeroVector` when the peak is 0). `GetDensities()` per cell,
  `GetDensityAt(Location)`, `GetCellIndex(Location)` (the nearest cell, `Y * GridX + X`; `INDEX_NONE` outside the box).
- `SetAreaTypes(Boxes)` gives each cell its kind (`GetAreaType(Cell)`); `Measure(Positions, &Scales)` then picks as the
  peak the cell at the worst level by its own kind's table (`FDensityProbeResult::PeakLevelValue`, `PeakAreaType`),
  which may not be the densest; without tables, the densest.
- `FromHeatmapLevels(Heatmap)`: one `FDensityLevelProbe` (probe and band) per level, over the area cut down to the
  band, with the heatmap's area boxes. `SetIncludesTop(false)` for every band but the highest.

## Breaches

`FDensityBreachScanner::Scan(Samples, Threshold, MinSeconds, MergeGapSeconds)` turns a time series of peaks
(`FDensitySample { Time, Peak, Density, AreaType, Location }`; for congestion `Peak` is the worst cell's level value,
`Density` and `AreaType` that cell's) into breaches (`FDensityBreach { Start, End, Peak, PeakDensity, PeakAreaType,
PeakLocation, PeakTime }`): runs at or above the threshold, joined across gaps shorter than `MergeGapSeconds`, dropped
if shorter than `MinSeconds`.

Settings: Project Settings → Game → **Crowd Heatmap** (`UCrowdHeatmapSettings`): `CongestionLevel` (Off / D / E / F,
default E), `MinCongestionSeconds` (2 s), `CongestionMergeGap` (1 s). `GetCongestionThreshold(Level)` is the level's
index as `GetLevelValue` counts (D 3, E 4, F 5; Off never reached),
`GetCongestionLetter(Level)` ('D'/'E'/'F', 0 for Off) and `GetCongestionLevelName(Level)` ("Off", "D", "E", "F") for
UI, metrics and labels.

## Congestion markers on the replay timeline

`UCongestionMarkerSubsystem` (LayoutEditor, the glue) measures every recorded agent sample with the probes of every
heatmap in the world (one per level, `FromHeatmapLevels`, each cell judged by its kind's table from the heatmap's
`Scales`), keeps the worst cell's level value per sample, and gives the breaches at each level D, E, F (each scanned
with that level's threshold, so an F stretch also lies inside an E and a D one) to the replay as timeline markers in the
level's LOS colour (`FruinLOS::GetColor`), mildest level first so the timeline draws worse over milder
(`UCrowdReplaySubsystem::SetMarkers("Congestion", …)`; CrowdReplay's markers are generic and know nothing of density).
It measures new samples in chunks within a 4 ms budget per frame: 64 samples, fewer when the heatmaps have many cells
(about 500,000 cells of every level of every heatmap per chunk), so fine cells don't stall a frame. Trims and cuts (the oldest part dropped at
the cap, Run from Here after an edit) keep what was measured: it drops only the samples that are gone, found by
comparing sample indices and times with the agent track. Everything is measured again only when the recording is
replaced (`GetRecordingRevision`: a new recording, a file loaded) or a heatmap's area, cell size or set-up
(`GetSetupRevision`: levels, area boxes, tables) changes, and the old markers
stay until that catches up. A filter change only re-scans. The **Congestion** filter next to the timeline ticks which
levels get bands (`SetLevelTicked`; none ticked = all, **Clear filter** = `ClearLevelFilter`; session only; its menu shows
the density each level starts at in each kind of area); a marker's label gives its level and the peak's density, level
and kind; clicking a band shows the moment
clicked, the ◀ ▶ buttons 3 s before a breach starts, and both move the camera above its worst spot. The layout agent's metrics
list them as `congestion` (with each one's `level`) and the shown levels as `congestion_levels`. See [CrowdReplay.md](CrowdReplay.md#timeline-markers).
