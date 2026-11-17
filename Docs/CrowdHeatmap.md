# Crowd heatmap and density probe (CrowdHeatmap plugin)

The density heatmap and the probe that measures density, in a plugin of their own that depends on none of ours
(moved out of CrowdAnalytics on 2026-11-17; CrowdAnalytics keeps the throughput gate). Anything that wants density
numbers uses the probe; nothing in this plugin knows about the replay or the layout editor.

## ADensityHeatmap

`DensityHeatmap.h`: the `Area` box sets the measured region; agents (`AgentClass` pawns and every Mass entity with an
`FTransformFragment`) are bilinearly splatted onto a `CellSize` grid every `UpdateInterval`, turned into people/m²,
written to a transient texture and projected by a downward decal (`/Game/Heatmap/M_DensityHeatmap`).
- Live (smoothed over `SmoothingTime`) or Cumulative (`ResetCumulative`) mode; Fruin walkway LOS A–F colours (default)
  or a gradient up to `MaxDensity`. Query: `GetDensityAt(Location)`, `GetPeakDensity()`.
- The grid maths is an `FDensityProbe` the actor holds, so the heatmap and any probe on the same area give the same
  numbers.
- `AddRecordedSample` / `RefreshDisplay` show recorded positions (the replay timeline's heatmap track in LayoutEditor).
- A heatmap moved, turned or resized any way (`SetActorLocation` as well as `SetArea`) re-measures its area: `Sample`
  and `AddRecordedSample` set the probe up again when the `Area`'s transform, extent or `CellSize` no longer match it
  (the grid and texture are made again only if the number of cells changes).
- Ticks in `TG_PostUpdateWork` and skips the Mass query while `IsProcessing()`.
- Levels without one get it from `URuntimeHeatmapSubsystem` (LayoutEditor), sized to the layout.

## FDensityProbe

`DensityProbe.h`: plain C++, no world or actor, so density can be measured from any positions — live agents or
recorded ones.
- `Configure(AreaTransform, Extent, CellSize)` or `FDensityProbe::FromHeatmap(Heatmap)` (same box and cells).
- `Measure(Positions)` → `FDensityProbeResult { PeakDensity, PeakLocation }`: people/m², and the densest cell's
  centre across the floor at the height of the people in it (their Z weighted by what each put into that cell, its
  2×2 bilinear footprint; the box's bottom if nobody, `ZeroVector` when the peak is 0). `GetDensities()` per cell,
  `GetDensityAt(Location)`, `GetCellIndex(Location)` (the nearest cell, `Y * GridX + X`; `INDEX_NONE` outside the box).
- `FruinLOS::GetLevel(Density)` ('A'–'F') and `FruinLOS::GetMinDensity(Level)` (A 0, B 0.31, C 0.43, D 0.72, E 1.08,
  F 2.17 people/m²), both from one table in `DensityProbe.cpp`.

## Breaches

`FDensityBreachScanner::Scan(Samples, Threshold, MinSeconds, MergeGapSeconds)` turns a time series of peaks
(`FDensitySample { Time, Peak, Location }`) into breaches (`FDensityBreach { Start, End, PeakDensity, PeakLocation,
PeakTime }`): runs at or above the threshold, joined across gaps shorter than `MergeGapSeconds`, dropped if shorter
than `MinSeconds`.

Settings: Project Settings → Game → **Crowd Heatmap** (`UCrowdHeatmapSettings`): `CongestionLevel` (Off / D / E / F,
default E), `MinCongestionSeconds` (2 s), `CongestionMergeGap` (1 s). `GetCongestionThreshold(Level)`,
`GetCongestionLetter(Level)` ('D'/'E'/'F', 0 for Off) and `GetCongestionLevelName(Level)` ("Off", "D", "E", "F") for
UI, metrics and labels.

## Congestion markers on the replay timeline

`UCongestionMarkerSubsystem` (LayoutEditor, the glue) measures every recorded agent sample with one probe per heatmap
in the world, keeps the peak series, and gives the breaches to the replay as timeline markers
(`UCrowdReplaySubsystem::SetMarkers("Congestion", …)`; CrowdReplay's markers are generic and know nothing of density).
It measures new samples in chunks of 64 within a 4 ms budget per frame. Trims and cuts (the oldest part dropped at
the cap, Run from Here after an edit) keep what was measured: it drops only the samples that are gone, found by
comparing sample indices and times with the agent track. Everything is measured again only when the recording is
replaced (`GetRecordingRevision`: a new recording, a file loaded) or a heatmap's area changes, and the old markers
stay until that catches up. A level change only re-scans. It keeps measuring while the level is Off (no markers then), so turning it back on
shows the markers at once. The level is picked next to the timeline (session only); clicking a red band shows the moment
clicked, the ◀ ▶ buttons 3 s before a breach starts, and both move the camera above its densest spot. The layout agent's metrics
list them as `congestion`. See [CrowdReplay.md](CrowdReplay.md#timeline-markers).
