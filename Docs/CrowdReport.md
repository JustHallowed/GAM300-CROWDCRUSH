# Crowd report (Pedestrian Flow Analysis Report)

A summary of a simulation run, laid out like the Figma mockup (17 sections plus a problem-areas gallery, then journey times (18) and throughput gates (19)): KPIs, an
overall Fruin LOS grade, density over time, peaks, bottlenecks, LOS thresholds per kind of area, areas requiring
improvement, and the user's own written sections. Shown in an ImGui popup and exported as one HTML page (print it to
PDF from the browser).

- [Where the numbers come from](#where-the-numbers-come-from)
- [Code](#code)
- [What each section shows](#what-each-section-shows)
- [Areas by type](#areas-by-type)
- [Settings](#settings)
- [Tests](#tests)

## Where the numbers come from

**Only from density probes over the replay recording.** `FCrowdReportBuilder` walks every recorded sample
(`FReplayAgentTrack::ForEachSamplePositions`, 10 Hz) and measures it with one `FDensityProbe` per heatmap region (`FCrowdReportHeatmapRegion`, `FCrowdReportInput::HeatmapRegions`).
A region is one level of an `ADensityHeatmap`, set up exactly as the heatmap measures (`FDensityProbe::FromHeatmapLevels`:
the level's height band, each cell's kind of area from the heatmap's area boxes) and judged by the heatmap's Fruin tables
(`Scales`), as `UCongestionMarkerSubsystem` does. Only the set-up is taken from the heatmap: the heatmap keeps no history
(one live, smoothed grid, or a running total), so the report re-measures every recorded moment with the same code.
Nothing reads a live actor's numbers: no heatmap `GetPeakDensity`, no throughput counts. This means:
- a live run and a loaded `.ccreplay` give the same report;
- the problem areas are the timeline's congestion bands at the report's congestion level (same probes, same tables, same `FDensityBreachScanner`,
  same Crowd Heatmap settings), and the grid pictures' colours are the heatmap's;
- the report can be tested without a world.

Each station sample's `Peak` is the worst cell's level of service as a number (`FFruinScale::GetLevelValue` by its kind of
area: D 3, E 4, F 5), with that cell's density and kind of area beside it. The grade, the time at each level and the
problem areas compare that number with a level's index, so a stairway or queuing cell is graded by its own table. The
worst-spot KPI (`WorstCell*`, shown as "Density at worst spot" with its kind of area) is that cell's density, which on mixed
floors isn't always the densest; the density chart's peak line (`StationSeries.PeakDensity`) is the densest cell's.
Both charts (window and HTML) draw their level bands and congestion line from `FCrowdReport::GetChartReferenceTable`
(the first heatmap's walkway table), only as a reference. Problem-area labels name the kind of area, as the markers do.
The moment-over-several-probes rule is `FDensitySample::KeepWorse` (CrowdHeatmap), shared with the markers.

The pictures:
- **Problem areas and peak period:** replay preview thumbnails (`UReplaySnapshotSubsystem::FindOrRender`, the pictures
  shown when hovering a congestion band) of each problem area's worst moment
  (`FCrowdReportProblemArea::ToTimelineMarker`).
- **Bottleneck picture:** each heatmap region's cumulative grid (every cell's highest density over the run), in Fruin colours,
  top = the box's +X, right = +Y (as the floorplan import).

The export asks `UReplaySnapshotSubsystem::FindOrRender(Marker, &Pixels)` for the pixels of each picture it embeds; the timeline's hover pictures keep none. A report built from an earlier recording (Restart, load, cut) is shown but makes no new pictures, can't jump and can't be exported until rebuilt; a build only starts once the recording holds still (paused), and closing the window cancels it.

## Code

| Where | What |
|---|---|
| `CrowdReport` plugin (→ CrowdHeatmap, CrowdReplay; no world, no UI) | `CrowdReportTypes.h`: input, params, report structs, `FCrowdLOSTable` (Fruin walkway / queuing / stairway). `CrowdReportBuilder`: the build, which can be spread over frames (`Begin`, `Step(MaxSeconds)`). `CrowdReportHtml`: the HTML page. `UCrowdReportSettings` (Project Settings → Game → Crowd Report). |
| LayoutEditor `UCrowdReportSubsystem` | Makes the probes from the heatmaps, steps the builder in its tick, rebuilds after the recording changes (`GetRecordingRevision`), keeps the user text (per user, see [Written sections](#written-sections)), makes the thumbnails and the bottleneck textures, and exports the HTML (UTF-8, `Saved/Reports` in the editor, `%LOCALAPPDATA%/CrowdCrush/Reports` in the game, opened in the browser). The build restarts if the recording changes under it, so while the simulation runs it finishes only once paused. |
| LayoutEditor `ImGuiReport.cpp` | The popup (`UImGuiSystem::DrawReportWindow`), opened from File → Analysis Report... and the Simulation bar's **Report** button (disabled with an empty recording, with a tooltip saying why). Opening it and **Rebuild** pause a running simulation (and say so), since a build needs the recording to hold still; if the simulation is set running with the window open, a **Pause and build** button stands in for the wait. **Go to section** scrolls the body to a section; Rebuild is highlighted while the report is out of date. Charts are ImPlot; clicking a problem area's thumbnail or **Show** calls `JumpToMarker` (3 s before it, camera on its peak) and folds the window to its title bar so the view isn't hidden (its arrow or the Report button opens it again). |

## What each section shows

| § | Section | Data |
|---|---|---|
| — | Header | `StationName`, `SimulationDate`, `FCrowdReport::Version` |
| 1, 3, 10, 13, 14, 16, 17 | Written sections | `FCrowdReportUserText`: user-written, never generated |
| 2, 7 | KPIs | `PeakAgents` (+time), `PeakSurgePercent` (largest rise within `SurgeWindowSeconds`, % of the count at its start), `WorstCellDensity` (+time, place, kind of area, LOS), `GetElapsed()` |
| 3, 17 | Overall grade | `OverallGrade`: the worst LOS level the station's worst spot held for at least `MinCongestionSeconds` (each spot by its kind of area in its heatmap's tables); `SecondsAtOrAbove` per level |
| 4, 5, 9 | Per area | `Areas` (each Density Area and escalator per heatmap level, by kind of area, see below; `HasAreas()` false when the layout has none) |
| 6 | Bottlenecks | `Grids` (cumulative max/mean per cell) and `ProblemAreas` |
| 8 | Time | `StartTime`, `EndTime`, elapsed (the replay's simulation clock) |
| 9 | Density over time | `StationSeries` per `BucketSeconds`: peak, mean of occupied cells, agent counts (`AgentCounts`) |
| 10 | Peak period | `ProblemAreas[PeakPeriodIndex]` (the highest peak), its thumbnail, sustained or temporary |
| 11 | LOS legend | ratings and meanings (the window adds the heatmap's walkway ranges) |
| 12 | LOS thresholds | `GetHeatmapScales()`: the first heatmap's walkway / stairway / queuing tables, which grade the station and the areas |
| 15 + gallery | Areas requiring improvement | `ProblemAreas`, worst first: band, peak, place, LOS, sustained (≥ `SustainedSeconds`) or temporary, thumbnail; clicking one in the popup seeks there like a congestion band |
| 18 | Journey times | `Journeys`: each recorded agent from its first to its last sample. Completed (despawned within the recording) are timed; still inside at the end and partial (already there at the first kept sample) are only counted. Mean / median / p95 / min / max, time waiting (moving slower than `WaitingSpeed`, 20 cm/s, between two samples), a histogram, and routes (spawner → last waypoint it headed for) |
| 19 | Throughput gates | `Gates`: crossings **recounted from the recorded paths** (local X of the gate's plane going from behind to in front, within its width and height ± `GateHeightTolerance`, at most once per agent per `RecrossSeconds`), count, mean flow / min, busiest minute, flow per metre per minute with a Fruin walkway-flow LOS (`GateFlowTable`: B 23, C 33, D 49, E 66, F 82), flow over time |

## Throughput gates: recounted, with one limit

The gate section doesn't read the gates' live counters: each `AThroughputTrigger` only gives its plane (transform and
size, `FCrowdReportGate`), and the builder counts recorded agent paths crossing it. So a loaded replay gets gate numbers,
and CrowdReport doesn't depend on CrowdAnalytics. At 10 Hz the count can differ from the live counter by an agent or
two. **Gates are counted where they are when the report is built**: one moved during the run isn't followed back
through the layout replay history.

## Areas

An area is measured and graded **as the heatmap measures and grades it**, so §4 agrees with the grade, the problem
areas and the heatmap's colours. Areas are told apart by the heatmap's **kind of area** (`EFruinAreaType`: walkway,
stairway, queuing); the report has no area types of its own, so a new kind added there (a lift lobby, say) reaches the
report with its table. `UCrowdReportSubsystem::MakeInput` fills `FCrowdReportInput::Areas` with
`CrowdReportSources::MakeAreas` (public for the tests), from the very boxes the heatmaps take their kinds of area from
(`UHeatmapLayoutSubsystem::CollectAreaBoxSources`, which `CollectAreaBoxes` is made from), where they are when the report is built:
- each **escalator**'s walkway box (run × width × rise in front of its foot): a stairway;
- each **Density Area** (`ADensityArea`): its own kind.

For each heatmap whose box holds the area's centre, the area gives one entry per **level** whose height band it reaches
into (`HeatmapLevels::GetBands`, the same rule as `FDensityProbe::SetAreaTypes`): its footprint, taken as level, over that
whole band, so whoever stands on that floor under it counts, also a little below the floor (recorded heights are rounded
to 2 cm), and a lower band's top belongs to the band above. An escalator rising from the concourse to the platform is two
areas, split where the heatmap splits it. Each is graded by that heatmap's table for its kind (`FCrowdReportArea::Scale`,
edited per layout in the Heatmap panel) and **named after its level**, as the heatmap regions are:
`<layout name> · <level name>` (`Escalator (2 lanes)_1 · Concourse`; an unnamed level is `Level <n>`; no suffix without
levels). Boxes outside every heatmap give no area, as no heatmap marks them. Listed in the heatmap's order (escalators,
then Density Areas in layout order); §4 shows a card per kind of area, §12 that kind's table.

Moving, resizing, changing the kind of, renaming or adding one makes the report stale (`FBuildSource::AreasHash`; level
and table changes through `HeatmapsHash`). With no areas the per-area sections say how to add some
(`CrowdReportStyle::GetNoAreasNote`).

## Settings

Project Settings → Game → **Crowd Report** (`UCrowdReportSettings`, `DefaultGame.ini`, ships in the `.exe`):
- No density tables: the station and its areas are graded by the heatmap's tables (Heatmap panel). The five per-type
  tables (circulation, waiting, staircase, escalator, lift) were removed on 2026-11-24 with the report's own area types.
- `SustainedSeconds` (30 s), `SurgeWindowSeconds` (60 s), `BucketSeconds` (5 s).
- Journeys: `WaitingSpeed` (20 cm/s). Gates: `GateHeightTolerance` (100 cm), `RecrossSeconds` (2 s), `GateFlowTable`
  (Fruin walkway flow, people per metre per minute: B 23, C 33, D 49, E 66, F 82).

The minimum duration and merge gap are the Crowd Heatmap ones. The congestion **level** (`FCrowdReportParams::CongestionLevel`)
is the Crowd Heatmap setting (not the timeline's filter, which shows every level D–F; Off counts as E), compared as a level value
like the markers' (`GetCongestionLevelValue`). The density charts' level bands and congestion line are the first heatmap's
walkway table (`GetChartReferenceTable`), only as a reference.

Colours, ratings, descriptions, section titles and time formatting are in `CrowdReportStyle` (one source for the window
and the HTML; colours = `FruinLOS::GetColor`, the heatmap's). Times are on the replay's clock, as on the timeline.

## Written sections

User-written only, saved per user (never committed or packaged): `<station>_Report.ccreport` in `Saved/Reports` in the
editor, `%LOCALAPPDATA%/CrowdCrush/Reports` in the `.exe`, loaded when the window opens, saved 2 s after typing stops and on
close. `StationLayouts/*.ccreport` is git-ignored.

## Tests

`CrowdCrush.Report.*`: the builder on hand-built recordings (KPIs, grade, surge, sustained/temporary, buckets, problem
areas, grids, chunked build = one-shot build, journeys and routes, gate crossings, re-crossing, busiest minute and flow LOS), the walkway table (= `FruinLOS`), problem areas = the congestion scanner's bands, grading by each cell's kind of area (a stairway cell by the stairway table, in the grade, problem areas and grid picture), areas graded by their own table and measured over their level band (edges included), the HTML (every section, the no-areas note, the table each area is graded by, images, escaping), and the subsystem (grid picture, written-text round trip, areas from a layout: per level, named after it, the heatmap's tables, outside a heatmap none).
