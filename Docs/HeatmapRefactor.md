# Heatmap refactor: measuring density on the navmesh

A plan for reworking the density heatmap (CrowdHeatmap plugin and its users) so it measures on the walkable surface
(the navmesh) instead of on flat grids split into height bands. Written 2026-11-27 for a separate session to carry out;
nothing here is done yet. Read [CrowdHeatmap.md](CrowdHeatmap.md) for the system as it is and CLAUDE.md for the rules.

## Why

The heatmap today is one flat 2D grid per level (`FHeatmapLevel`), each over a height band from halfway down to the
level below to halfway up to the next (`HeatmapLevels::GetBands`). A person counts in the band their height falls in;
within a band, height is ignored. That gives:

- **Stacked surfaces in one band are added together.** A rider on the lower half of an escalator and someone walking on
  the floor beneath it are in the same band and over the same square, so they're counted in the same cell. The same
  for a stair over a floor, or a mezzanine less than 2.5 m above a floor.
- **Escalators are split between two grids** at the halfway height, and can't be drawn as one thing.
- **Density is per full cell area**, not per walkable area: a 1 m cell half covered by a wall, pillar or gantry cabinet
  counts as 1 m², so density beside obstacles reads too low.
- **Stairs and ramps aren't recognised** unless they're Escalator objects or covered by a Stairway Density Area.
- **Drawing is one floor decal per band**, so one spot across the floor can show only one value per band, and the
  floor decal also paints whatever else is in the band (an escalator's ramp, the stair over a floor).

Workarounds were considered (moving stair riders to the upper grid, a rotated grid per escalator, tilted capture boxes)
and dropped: each needs special cases and still can't draw two values over one spot. Agents are already kept on the
navmesh (`UCrowdGroundProcessor`: Z = the navmesh under them), so "which surface is this person on" has an exact answer.

## Goal

Measure and draw density **per walkable surface**:
- Every person counts on the surface they stand on: floor, ramp, escalator, stair, platform, each separately.
- Density is people per **walkable m²** of each cell.
- Sloped surfaces are recognised as stairways without help.
- Levels become labels that group surfaces for the panel, congestion markers, report and agent metrics, not a counting rule.
- The probe stays world-free, so recorded positions (replay, congestion markers, analysis report) are measured exactly
  as live ones.

Keep as they are: Fruin tables per kind of area (`FFruinScale`, `FFruinScales`, `GetLevelValue`), kinds of area and
Density Areas (`ADensityArea`) as overrides, the congestion threshold meaning (D 3, E 4, F 5), `FDensityBreachScanner`,
Live / Cumulative modes, `FDensityHeatmapSettings` (saved with the layout, version 13), the Heatmap panel's shape.

## Design

### 1. Surface map (data, in CrowdHeatmap)

A plain struct, e.g. `FWalkableSurfaceMap`, no world or navmesh types in it:
- A grid of squares across the floor (the heatmap's `CellSize`, over the heatmap's `Area` footprint).
- In each square, zero or more **surface cells**, one per walkable surface there (a square under an escalator can have
  the floor and the ramp; a square under a platform the concourse and the platform). Per cell: its height (Z at the
  square's centre on that surface), its **walkable area** in m² (the navmesh's area inside the square), its slope, its
  kind of area, and its level index.
- Cells are keyed by (square X, square Y, height bucket, e.g. 25 cm), so a navmesh rebuild that barely moves a surface
  keeps the same cells and the maps' densities survive it.
- A lookup from a world position to the cell it belongs to: its square, then the cell there whose height is nearest the
  position's Z, within a tolerance (e.g. 1 m; agents stand on the navmesh, so the gap is small). None within tolerance:
  not counted.

### 2. Building the surface map (LayoutEditor glue)

CrowdHeatmap must not read the navmesh itself if the probe is to stay world-free (and CLAUDE.md keeps base plugins
independent). Build the map in `UHeatmapLayoutSubsystem`, which already walks the navmesh polygons for level detection
(`CollectWalkablePatches`) and already rebuilds after `OnNavigationGenerationFinishedDelegate`:
- For each navmesh polygon inside the heatmap's area (`ARecastNavMesh::GetAllNavMeshTiles`, `GetPolysInTile`,
  `GetPolyVerts`), clip it to the squares it covers and add the clipped area to the cell at that square and the
  polygon's height there (group polygons in a square by height within the bucket).
- The cell's height and slope come from the polygon(s) (a plane through the verts).
- Hand the map to every heatmap (like `SetAreaBoxes` today) and bump the heatmap's setup revision, so the congestion
  markers measure again.
- Building is only on navmesh builds; time-slice it if a big station takes more than a few ms.
- Keep level detection on the same data (flat surfaces grouped by height, as `HeatmapLevels::Detect` does now).

Optionally split the polygon walking out of `UHeatmapLayoutSubsystem` into a small helper if it grows.

### 3. Counting

- Each position adds to the cell of the surface it's on (section 1's lookup).
- Smoothing across cell borders (today a bilinear 2×2 splat): splat to the 4 nearest squares, each weight into that
  square's cell nearest the position's height; drop weights that find no cell there and renormalise the rest, so a person
  always counts as one.
- Density = count ÷ the cell's walkable m². Cells with very little walkable area (a sliver by a wall) need a floor on the
  area (e.g. 0.25 m²) or merging into a neighbour, or they spike.
- Live smoothing, cumulative sums, `AddRecordedSample`, `RefreshDisplay`, `ResetDensity` keep working per cell.

### 4. Kinds of area

Per cell, in this order, later wins (same precedence as now):
1. Walkway by default.
2. **Sloped cells** (over ~10°, a setting) are Stairway: stairs, ramps and escalators, however they're built.
3. Escalator walkway boxes: Stairway (may become redundant with 2; keep them for flat escalator landings if wanted).
4. Density Areas in layout order, matched in 3D now (the cell's height inside the box's height range), so a Density Area
   on the concourse no longer affects the ramp above it.

### 5. Levels

- A flat cell's level: the level whose floor height is nearest.
- A sloped cell's level: **decision needed** (see Open decisions), recommended the level at its top (the floor the stair
  or escalator leads up to), as the user asked earlier.
- No levels set: one level, everything in it.
- Levels stay in `FDensityHeatmapSettings` (name, floor height, shown), detected automatically and editable as now.
  Their floor heights only label and group surfaces; nothing is split at halfway heights any more.

### 6. Probe API

`FDensityProbe` measures over a surface map instead of a box:
- `Measure(Positions, &Scales)` → `FDensityProbeResult` as today (peak density, level value, kind, location: the peak
  cell's centre at its height).
- Per-level results for the consumers that group by level: either one probe per level (a filtered view of the same map,
  closest to today's `FDensityLevelProbe` so the congestion markers and the report change least) or one probe returning
  per-level peaks. Prefer the first: `FDensityProbe::FromHeatmapLevels(Heatmap)` keeps its name and shape, with
  `FDensityLevelProbe { Probe, LevelIndex }` (no `Band`).
- `GetDensityAt(Location)`, `GetAreaTypeAt`, `GetLevelOfServiceAt` on the heatmap: the cell under the location at its
  height (so a point on the ramp reads the ramp, a point on the floor beneath reads the floor).
- `FromHeatmap` (whole area, tests only) goes, or becomes the all-levels probe.

### 7. Drawing: a skin over the walkable surface

Replace the floor decals with a translucent mesh lying on the surface map, coloured per cell:
- One `UProceduralMeshComponent` per heatmap, one mesh section per level (so a level's Show toggle hides its section).
- Per cell: a quad at the cell's height, tilted with its slope, lifted a few cm (Recast's height is approximate; tune
  the lift so it neither floats nor sinks into the floor). Alternative, exact: the clipped navmesh polygons themselves,
  triangulated (stops at the navmesh edge, 40 cm short of walls). **Decision needed.**
- Vertex colours from the existing A–F colours (`FruinLOS::GetLosColor`) or the gradient; updated every `UpdateInterval`
  by updating colours only (`UpdateMeshSection`), no new geometry per frame, nothing allocated per frame.
- Geometry rebuilt only when the surface map changes.
- Material: translucent, unlit, vertex colour, two-sided. A new asset (e.g. `/Game/Heatmap/M_DensitySurface`) made in
  the editor; referenced by a `UPROPERTY` (no new hard-coded `/Game` path in C++, CLAUDE.md), set the way
  `URuntimeHeatmapSubsystem` sets `HeatmapMaterial`, and kept cooked (a hard reference, or `/Game/Heatmap` in
  `DirectoriesToAlwaysCook`).
- CrowdHeatmap gains the engine plugin `ProceduralMeshComponent` (its `Build.cs` and `.uplugin`; LayoutEditor already
  uses it for `AFloorplanUnderlay`).

### 8. What goes

Height bands (`HeatmapLevels::GetBands`, `FBand`, `SetIncludesTop`), per-level decals and their textures
(`FDensityHeatmapLayer`'s decal/texture), the halfway split planes and labels in Show areas, the box-grid probe
(`Configure(AreaTransform, Extent, CellSize)` as the measuring set-up), `M_DensityHeatmap` once nothing uses it (check
`Prototype1`, which places a heatmap, and `MapsToCook`). The `Area` box stays as the region the heatmap covers (only
navmesh inside it is measured); its height range only limits which surfaces are included.

## Users to update

| Where | What uses the heatmap |
|---|---|
| `Plugins/CrowdHeatmap/` | `DensityHeatmap`, `DensityProbe`, `DensityHeatmapTypes` (levels, bands, area boxes, settings), `DensityArea`, `FruinScale` |
| `LayoutEditor/.../HeatmapLayoutSubsystem` | settings, area boxes, level detection, Show areas planes; builds the surface map (new) |
| `LayoutEditor/.../RuntimeHeatmapSubsystem` | creates and sizes the runtime heatmap, sets its material |
| `LayoutEditor/.../CongestionMarkerSubsystem` | `FromHeatmapLevels` probes per heatmap, `Measure(..., &Scales)` per sample; remeasures on `GetSetupRevision` |
| `LayoutEditor/.../CrowdReportSubsystem::MakeInput` and `Plugins/CrowdReport/` (`FCrowdReportHeatmapRegion`, `CrowdReportBuilder`) | one region per level from `FromHeatmapLevels`, named by level |
| `LayoutEditor/.../HeatmapReplayTrack` | `AddRecordedSample`, `RefreshDisplay`, `ResetCumulative` |
| `LayoutEditor/.../ReplaySnapshotSubsystem`, `LayoutSimulation` | iterate heatmaps, `ResetDensity` |
| `LayoutEditor/.../ImGuiHeatmap.cpp` | the panel; Show areas outlines/labels (`GetLevelBands`) |
| `LayoutEditor/.../ImGuiReplay.cpp` | congestion level label (tables) |
| `LayoutAgent/.../SimulationTools.cpp` | `get_metrics`: peaks, per-level peaks, density grid (reads `GetLevelBands` + `GetDensityAt`) |
| `LayoutAgent/.../CaptureTool.cpp` | `SetHeatmapVisible` for the top-down capture |
| `LayoutEditor/.../LayoutSaveLoad` | `FLayoutSaveHeatmap` (settings); no format change expected, so no version bump unless fields change |
| Tests | `HeatmapProbeTests`, `HeatmapLevelTests`, `CongestionTests`, `ReplayMarkerTests`, `CrowdReportBuilderTests`, heatmap cases in `CrowdCrushTests` |

## Phases

1. **Surface map and counting** (no drawing change). Add the surface map and its build from the navmesh; move the
   probe and the heatmap's counting onto it; per-level probes keep their shape so the congestion markers, report and
   agent metrics follow with small changes. Drawing stays on the current decals for now (the stacking shows on screen
   but every number is right).
   - Done when: a rider over a walker beneath counts in two cells (test); density uses walkable area (test: a cell half
     covered by a box reads double); sloped cells are Stairway (test); congestion markers, report and `get_metrics` give
     per-surface numbers; all tests pass.
2. **Surface skin drawing.** Replace the decals with the procedural mesh and the new material; per-level visibility;
   Show areas without split planes.
   - Done when: seen in PIE on a two-level station with an escalator (floor, ramp and platform each coloured by its own
     people); replay scrubbing redraws it; the top-down capture shows it.
3. **Clean-up.** Remove bands and decals and dead code; update [CrowdHeatmap.md](CrowdHeatmap.md), CLAUDE.md (Density
   heatmap section, MVP table, test count), [CrowdReport.md](CrowdReport.md), [LayoutAgent.md](LayoutAgent.md),
   [CrowdReplay.md](CrowdReplay.md) where they mention bands, decals or splits.

Each phase ends with the build, the tests and the two-reviewer feature review (CLAUDE.md).

## Check first

- Whether agents can walk under the Escalator objects (`ACrowdEscalator`: slab, nav deck, nav edges): if not, the
  double counting today only affects hand-built stairs and mezzanines, which changes the priority of phase 1 vs 2.
- How far an agent's Z is from the navmesh (`UCrowdGroundProcessor`) and the navmesh from the real floor (Recast cell
  height): sets the lookup tolerance and the skin's lift.
- The cost of building the surface map on a full station navmesh (polygon count, clipping time).

## Open decisions

1. A ramp's, stair's or escalator's level: the floor at its **top** (recommended; the user asked for escalators to be
   part of the floor above) or its bottom.
2. Drawing: the surface skin (recommended) or keep the decals (numbers right, picture still stacks).
3. Skin shape: quads per cell (simple, blocky) or the clipped navmesh polygons (exact, ends 40 cm from walls).
4. Small walkable areas: an area floor or merging into a neighbour.
5. The slope that makes a surface a stairway (start at 10°, a setting in Project Settings → Game → Crowd Heatmap).

## Risks

- The skin may look less crisp than a decal on the real floor, and stops at the navmesh's edge (40 cm from walls).
- Replays and reports are measured against today's navmesh, not the one at recording time (already true of area boxes).
- A level with no navmesh shows no heatmap (every layout gets the runtime navmesh; check `Prototype1` and the level
  heatmaps).
- Navmesh rebuilds while the simulation runs (walls placed) must not reset the maps: stable cell keys, and only rebuild
  the surface map after the navmesh build finishes.
- Mass query timing stays as now (sample in `TG_PostUpdateWork`, skip while `IsProcessing()`).
