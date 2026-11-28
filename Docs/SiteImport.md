# Site import: floorplans to walls

Users build a station from a floorplan instead of placing every wall by hand. A station is a layout (Wall, Waypoint,
Spawner... objects on the empty level), so the importer only **places ordinary Wall objects**. Editing, undo,
copy/paste, saving as a station and the runtime navmesh then work as for hand-placed walls.

## How to use the importer

File → **Import floorplan...** opens the Import Floorplan panel. Its **How to use** section (at the top, open until a
floorplan is opened) says the same as this, and every button and setting has a tooltip.

### Simple (the default view)

1. **Open** a station drawing (DXF) or a floorplan picture (PNG, JPG, BMP). The Open dialog starts in `Floorplans/`, the
   team's drawings (`PunggolCoast.dxf` is there). A PDF: export the page as PNG first. A DWG: convert it to DXF first
   (Save As DXF in AutoCAD, or the free ODA File Converter).
2. **A drawing sets itself up**: each plan becomes a floor, a section gives the floors their heights, and plans drawn side
   by side are put over each other by their grid labels. **A picture** asks how big it is: click both ends of something
   whose length you know (a platform, a wall) and type that length.
3. **Read What I found**: ✓ found, ⚠ a guess to check, ✕ missing (the layout comes out wrong without it). **Fix** switches
   to All settings at the setting to change and says what to do. Hover over an icon for what it means.
4. **Look at the drawing** at the bottom: what will be made is outlined on it (walls red, other objects in their colours),
   each floor where it will be. *It will make* counts it all, floor by floor.
5. **Make the layout**. Everything comes in as ordinary layout objects (Wall, Floor, Barrier, Box, Pillar, Gantry, Escalator,
   Spawner, Waypoint) you can move, edit and delete. Ctrl+Z undoes the whole import; making it again replaces what it made
   before and keeps each spawner's steps and settings.
6. **Next steps**: give each spawner its steps (*Show me* selects one; its Spawner panel has them), *Run the simulation*,
   then *Save as a station...*. Throughput gates are placed by hand.

*Start again from the drawing* sets everything up afresh (what you changed in All settings is replaced; layer roles and
filters stay).

### All settings (every setting, in four steps)

1. **Choose areas**: drag a box round each plan (*Top view*: a floor) and each section (*Side view*: heights only, never
   walls), or press *Suggest areas*, or *Set up for me* for all of it. In the Areas table give each floor its **Height**
   (a level picked on a section: select the section, *Pick levels*, click its floor lines; or typed) and its **Shift** if
   it's drawn beside the others (*Line up floors*, *Align floors*: click a point on one plan and the same point on the
   other; or typed). The **Main** floor is placed at the middle of the world. *Whole floorplan* removes every area.
2. **Units and layers** (a picture: **Scale**): check the drawing's units, then give each layer what it holds: Walls,
   Floors, Barriers, Boxes, Pillars, Gantries, Escalators, Stairs, Labels, or Ignore. Hover over a layer to see where its
   lines are. Barrier, box and pillar heights are set here too.
3. **Filters**: leave out blocks that aren't walls (doors and furniture are ticked already), or keep only an area clicked
   on the floor. Pictures: ignore thin lines, small marks, close gaps.
4. **Preview and generate**: what will be made is outlined on the drawing and on the floor; **Generate** places it (one undo
   step). *Clear* deletes what was generated.

### Drawing a DXF so it comes in by itself

- One layer per kind of object, named for it (the roles are guessed from the names): walls `A-WALL`, floor outlines
  `A-FLOR`, barriers `...-BARRIER` / `RAILING` / `HANDRAIL`, columns `A-COLS`, equipment `A-EQPM`, gantries `A-GANTRY`,
  escalators `A-ESCL`, stairs `A-STAIR`, labels `A-ANNO` or `LABEL`. Other names: set the layer's role in step 2.
- Floors as closed outlines on the Floors layer; walls as lines (a wall drawn as its two faces becomes one wall that thick).
- A section titled `SECTION ...` with each floor drawn as a slab (two lines): the floors' heights come from it.
- Structural grid bubbles (`A`, `B`, `1`, `2` in circles, or texts on a `...GRID` layer) at the same places on every
  plan, so plans drawn side by side are lined up.
- `SPAWN <name>` beside a rectangle (its spawn area) for a spawner; a short name beside a cross or small circle for a
  waypoint; `UP` or `DN` beside each escalator.
- Each plan and section titled (`... LEVEL PLAN`, `SECTION ...`) and drawn apart from the others.

`Floorplans/PunggolCoast.dxf` is drawn this way: opened in the Simple view, it gives back the team's PunggolCoast station
(all but its throughput gates and the spawners' steps).

Built in phases, each pushed on its own:

| Phase | What | Status |
|---|---|---|
| 1 | PNG/JPG/BMP floorplan → walls, typed scale | **Done** (2026-11-16) |
| 2 | The picture shown under the walls, scale measured by clicking two points, wall angle (straight walls from a turned plan), picture and settings saved with the layout | **Done** (2026-11-16) |
| 3 | DXF (CAD) floorplans: exact wall lines from the layers the user picks. DWG: the user converts it to DXF (free ODA File Converter, or Save As DXF in AutoCAD) | **Done** (2026-11-20) |
| 3b | Filters so only walls come in: a keep area drawn on the plan (both), *Ignore lines thinner than* (pictures), leaving out blocks such as doors (DXF) | **Done** (2026-11-20) |
| 4 | Hands-on test of every source (picture, DXF) in the packaged `.exe` | Planned |
| 6a | **Choose areas** when a floorplan is opened: the whole drawing as a picture in the panel, boxes dragged round the plan to import (Top view) and sections (Side view); a **preview** of the walls before Generate; the panel in four steps | **Done** (2026-11-24), tried in PIE 2026-11-25 (Punggol platform: 6 walls, edit and one-step Ctrl+Z) |
| 3c | Fixes after the replay, report and station-object features: generated walls stay generated through replay seeks and replay files, Generate/Clear off while viewing the past, the floor picture left out of replay and report pictures, `from_floorplan` for the layout agent | **Done** (2026-11-25) |
| 5a | **Floors**: every Top area a floor at a typed height and shift (plans drawn side by side stacked), slabs (Floor objects) from floor-layer shapes; each layer gets a role (Walls / Floors / Ignore, more in 6c) | **Done** (2026-11-25), tried in PIE 2026-11-25 (Punggol: 28 walls and 3 slabs on 2 floors) |
| 6b-1 | **Levels**: floor lines picked in side views (a click on a section's line; a slab's bottom gives its top) fill 5a's heights; a datum level at a typed height | **Done** (2026-11-26), tried in PIE 2026-11-26 |
| 6b-2 | **A height per Floors shape** (landings at other heights inside a plan), matched to the section's levels with the section's direction found by itself (a combo to choose it); floors with no height given their largest shape's level | **Done** (2026-11-26), checked headless on PunggolCoast.dxf; not yet tried in PIE |
| 6c-1 | **Barriers, boxes and pillars from the drawing**: layer roles Barriers / Boxes / Pillars (guessed from layer names, columns also from block names), block inserts and circles read, object heights from settings and the floor above | **Done** (2026-11-26), checked headless on PunggolCoast.dxf (7 barriers, 13 pillars, 14 boxes, each within 0.03 cm of the station's); not yet tried in PIE |
| 6c-2 | **Gantries and escalators from the drawing**: layer roles Gantries / Escalators, gantry blocks (way through from the block), escalator outlines settled against every floor's slabs (foot, rise, copies on two plans), UP / DN labels | **Done** (2026-11-26), checked headless on PunggolCoast.dxf (12 gantries, 8 escalators as the station's); not yet tried in PIE |
| 6d | **Labels**: `SPAWN <name>` texts → Spawners (the rectangle beside it their spawn area), other labels → Waypoints named by them (on the cross or circle beside them), standing on the slab under them; a re-Generate keeps each one's steps and settings by name | **Done** (2026-11-26), checked headless on PunggolCoast.dxf (7 spawners, 28 waypoints at the station's places, 0.00 cm); tried in the game 2026-11-27 (`-game`, driven by the layout agent): Generate, steps given, crowd run, Generate again (35 kept), Ctrl+Z / Ctrl+Y (names kept), saved and reopened, Generate after reopening (kept); not yet clicked through in the panel |
| UI-2 | **Layer highlight**: hovering a layer in step 2 (or a block in step 3's *Leave out blocks*) shows where its lines and texts are, in a tooltip with the whole drawing and in step 1's picker | **Done** (2026-11-27), tried in the game 2026-11-27 on PunggolCoast.dxf (A-WALL, A-ANNO's texts, A-COLS's blocks, the role combo open, a gantry block in step 3) |
| 5b | **Linking floors** (what 6c leaves): escalator wells cut out of every slab over an escalator's run (box slabs and drawn ones), escalators whose landing just misses a floor (a shift a little off) settled by it and reported | **Done** (2026-11-27), checked headless on PunggolCoast.dxf (as drawn: unchanged, no wells; concourse moved 0.6 m: settled, "0.35 m off"); tried in the game 2026-11-27 (`-game`, driven by the layout agent): a box slab over an escalator cut round its well, agents up through it; Punggol with the concourse 0.6 m off, agents up the two "m off" escalators; panel not clicked through |
| 5c | **Floors aligned by clicks**: a point clicked on one plan and the same point on another set the first's shift (snapped to line ends, crossings and columns), with the plan's ghost drawn where it lands | **Done** (2026-11-27), checked headless on PunggolCoast.dxf with a structural grid added (Concourse −40, 0 from clicks 5 cm off); tried in the game 2026-11-27 (real mouse: toolbar and row button, the ghost, a same-floor click refused, Esc) |
| UI-3a | **Simple import**: the panel opens in a Simple view: open a drawing, it's set up by itself (views as areas, each section's floor levels found without clicks, heights, the main floor, the origin), *What I found* with a Fix per doubt, one *Make the layout*, then Next steps (spawners without steps, run, save); the four steps stay as All settings | **Done** (2026-11-27), checked headless on PunggolCoast.dxf (areas, levels 0 / 3 / 6 / 11 / 16 m, heights, origin, the same build as by hand); panel not yet clicked through |
| 6c-3 | **Stairs**: layer role Stairs, each flight's outline a sloping slab (a tipped Box, as the team builds them) from the floor or landing at one end up to the one it arrives at; PunggolCoast.dxf's three stairs on `A-STAIR` | **Done** (2026-11-27), checked headless on PunggolCoast.dxf (0 → 3 m twice, 3 → 6 m); seen in the game (the slopes there) |
| UI-3b | **Floors lined up by themselves**: structural-grid labels found on both plans (bubbles, also blocks with the letter as an attribute), else escalators drawn on both, give each floor's shift, in the set-up and from *Line up floors*; `PunggolCoast.dxf` gets an `S-GRID` layer. (The rough guess from escalators landing on the floor above is left for later.) | **Done** (2026-11-28), checked headless on PunggolCoast.dxf (concourse at −40, 0 by 5 grid labels, every finding ✓); tried in the game 2026-11-28 (Simple view ✓, layout made, objects within 1 mm of the team's; Line up floors from a wrong shift) |

Why 6a–6d: real station drawings put several plans and sections side by side in one file, often with no stair or
lift layer or block names (block names are lost when a drawing is converted; 3D exports put everything on one layer),
and the importer made walls of all of it. Since the layout editor has escalators, gantries, pillars, barriers, floors,
spawners and named waypoints, the drawing's contents become those objects rather than walls and markers.

Order (one commit each; Phase 4 whenever wanted, suggested after 6c): **3c → 5a → 6b-1 → 6b-2 → 6c-1 → 6c-2 → 6d → UI-2 → 5b → 5c → UI-3a → UI-3b** (all done; next: Phase 4, the `.exe` test).

**Floorplans folder:** the team's floorplans and drawings go in `Floorplans/` at the project root (in git; staged with the
`.exe` as loose files by `LayoutEditor.Build.cs`). File → Import floorplan's Open dialog starts there
(`USiteImportSubsystem::GetFloorplanDirectory`; Windows may reopen the folder last picked instead). It's only a starting
place: a floorplan saved with a layout is still copied to the layout's `<name>_Reference/`. Keep each file well under
GitHub's 50 MB warning size; drawings downloaded from the web need their licence checked before they go in.

**Test drawing:** `Floorplans/PunggolCoast.dxf` (mm, made from `StationLayouts/PunggolCoast.json`). One
layer per kind of object, so importing it should give back that station (minus its 4 Throughput Gates and the
spawners' steps, which drawings don't have):

| Drawing | Count | Becomes |
|---|---|---|
| `A-WALL` thin closed rectangles | 13 | Wall |
| `A-WALL-BARRIER` thin rectangles | 7 | Barrier (1.2 m) |
| `A-COLS` blocks `COLUMN_900` / `COLUMN_1600` (24-sided polylines) | 2 + 11 | Pillar Ø0.9 × 5.8 m / Ø1.6 × 4.5 m |
| `A-GANTRY` blocks `GANTRY_1500x1000` / `GANTRY_1500x1500` (two cabinets and two lines; turned ±90°) | 8 + 4 | Gantry / Gantry (accessible) |
| `A-ESCL` closed rectangles (run + 1 m landing each end: 10.5 m for 8.5 m) + `ESC UP` / `ESC DN` texts | 8 | Escalator (2 lanes), down for DN |
| `A-FLOR` closed rectangles | 7 | Floor (platform, concourse, escalator landings, exit landings at 11 / 16 m) |
| `A-EQPM` closed rectangles | 11 | Box |
| `A-STAIR` closed rectangles (5.59 m) | 3 | Stairs: Boxes tipped up from the platform to the 3 m landing (2) and from it to the concourse (6c-3) |
| `A-ANNO` `SPAWN <name>` + the rectangle beside it | 7 | Spawner named `<name>`, that spawn area (6d) |
| `A-ANNO` other texts (`DoorA_5`, `ExitDD`, ...), each beside a 0.6 m cross | 28 | Waypoint named by the text, on its cross (6d) |
| `A-SECT` SECTION A-A | 74 | floor lines at 0 / 6 / 11 / 16 m (6b) |

PLATFORM LEVEL PLAN is at 0 m; CONCOURSE LEVEL PLAN at 6 m, drawn 40 m right of its true place (shift right −40).

Phone LiDAR scans and survey point clouds (the old Phases 4–5) were dropped on 2026-11-20: not needed for the MVP, and a
phone scan (about 5 m range) can't capture a whole station. PDF floorplans: export the page as PNG. Built-in PDF and
IFC (BIM) reading aren't planned.

## Remaining phases

Each gets the two-reviewer feature review (CLAUDE.md) if it changes code, and its doc update, and can be pushed on its own.

Phase 5a (floors) is done: see [Floors (Phase 5a)](#floors-phase-5a). Phase 6b-1 (levels picked in side views) is done:
see [Heights from side views (Phase 6b-1)](#heights-from-side-views-phase-6b-1). Phase 6b-2 (a height per Floors shape) is
done: see [Heights per Floors shape (Phase 6b-2)](#heights-per-floors-shape-phase-6b-2). Phase 6c-1 (barriers, boxes,
pillars) is done: see [Objects (Phase 6c-1)](#objects-phase-6c-1). Phase 6c-2 (gantries, escalators) is done: see
[Gantries and escalators (Phase 6c-2)](#gantries-and-escalators-phase-6c-2). Phase 6d (labels) is done: see
[Labels (Phase 6d)](#labels-phase-6d). UI-2 (layer highlight) is done: see
[Layer highlight (UI-2)](#layer-highlight-ui-2). Later: gantries and escalators drawn as plain symbols with no layer or
block (treads, a box with an X, a sample the user marks); waypoint sets from the drawing (`Name [Set]`, not in 6d).

Phase 5b (linking floors) is done: see [Linking floors (Phase 5b)](#linking-floors-phase-5b).

Phase 5c (floors aligned by clicks) is done: see [Floors aligned by clicks (Phase 5c)](#floors-aligned-by-clicks-phase-5c).

Phase 3 (DXF) is done: see [How a DXF drawing becomes walls](#how-a-dxf-drawing-becomes-walls-buildwallsfromdxf).

### Phase 4: Packaged `.exe` test and polish
- Every source in a packaged build (picture, DXF): generate, edit, add start and end points, run the simulation, save as a
  station, reopen it from the menu.
- Check the underlay's engine material (`Widget3DPassThrough_Translucent`) is cooked into the `.exe` (CLAUDE.md open item 4).
- Floorplan files (`.png`, `.jpg`, `.bmp`, `.dxf`) dragged onto the game window open the Import Floorplan panel (like models today).
- PunggolCoast.dxf imported in the `.exe` and compared with the team station (table above); the simulation run and the
  analysis report built on it.
- Seeking and recording with 2000+ generated walls: each seek copies the whole layout snapshot (see Known limits).
- Fix what the test finds; final pass over this doc and CLAUDE.md (open items, MVP table).

## Code

- **`SiteImport` plugin** (`Plugins/SiteImport`): the conversion only, no UI, no dependency on our other plugins. LayoutEditor depends on it.
  - `OccupancyGrid.h`: `FOccupancyGrid` (top-down solid/free cells, image order: X right, Y down), plus `SiteImport::RemoveSmallMarks`,
    `CloseGaps`, `Grow`, `TrimEdgeLayers`, `Downsample` and `ExtractRects` (solid cells → rectangles that don't overlap).
    Pictures go through this grid; DXF drawings don't (their lines become walls directly).
  - `ImportArea.h`: `FImportArea` (name, box in the floorplan's own coordinates, `EImportAreaKind` Top / Side, a floor's
    height and shift, a side view's levels (`FSectionLevel`) and datum, a floor's link to a level; a `USTRUCT`),
    `SanitizeImportAreas` (the one rule tying areas to the keep area, and keeping links to levels right), `HasAreasButNoTop`,
    `RemoveImportArea` / `AddSectionLevel` / `RemoveSectionLevel` / `GetSectionHeightAtY` / `GetSectionLevelHeight` / `ApplySectionLevelHeights`,
    `GetPillarHeight` (a floor's pillars up to the floor above: 6c-1).
  - `Escalators.h`: `ResolveEscalators` (which end of each escalator is its top, by every floor's slabs; copies on two
    plans and outlines inside others left out; `FEscalatorResolveCounts`), `GetEscalatorPlacement` (where its actor stands),
    the escalator constants (6c-2); `CutEscalatorWells` (the wells out of the slabs over them, `FEscalatorWellCut`) and the
    second, along-the-escalator look for a floor its landing just misses (5b).
  - `Stairs.h`: `ResolveStairs` (each stair's foot and top by every floor's slabs, treads inside an outline and copies on two
    plans left out, `FStairResolveCounts`), `GetStairPlacement` (`FStairPlacement`: the tipped Box's middle, size and pitch),
    the stair constants (6c-3). `Escalators.h` also has `GetFootprintArea` / `GetFootprintOverlapArea`, which both use.
  - `Matching.h`: `MatchByLeastCost` (rows paired with columns, the most pairs at the least cost: each escalator its own
    UP / DN label; 6c-2), `MatchByLeastCostInGroups` (the same on each group of rows and columns linked by candidates:
    each label its own mark or rectangle; 6d).
  - `Labels.h`: `FDxfLabelPoint` (a spawner or waypoint a label marks: name, place, spawn area; not the preview's text
    captions), `ParseLabelText` (`SPAWN <name>` or a waypoint's name), `BuildLabelPointsFromDxf` (the Labels layers' texts on
    their marks and rectangles), `FindDuplicateLabelNames`, `GetStandingHeight` (the slab a point stands on), `MaxSpawnAreaMetres` (6d).
  - `DxfSource.h` also has the role filters other files share: `GetRoleShapeIndices`, `GetRoleSegmentIndices`, `IsInKeepArea`
    (6d; one rule for what counts on a role's layers).
  - `SectionLines.h`: `FindSectionLines` (a side view's horizontal lines), `SnapToSectionLine` (the level a click picks).
  - `FloorAlignment.h`: `FFloorAlignmentGeometry` (a floor's lines and snap points), `FindAlignmentGeometry`,
    `SnapToAlignmentPoint`, `GetDrawingMetresPerSourceUnit` / `GetPictureMetresPerSourceUnit`, `GetAlignedShift` (the shift
    from two clicked points), `GetShiftOffsetInSourceUnits` (where a plan's points land on another's) (5c).
  - `SectionFit.h`: `FSectionFit` (how a side view lies against the plans), `FitSectionDirection`, `MatchShapesToLevels`
    (`FShapeLevelMatches`: the levels each Floors shape meets), `PickShapeLevel`, `FindLargestShapeLevel` (6b-2);
    `FindSectionFloorLevels` (`FSectionFloorLevels`: a section's floor levels without clicks, UI-3a).
  - `DxfViews.h`: `FindDxfViews` (the drawing's separate views with their titles, as suggestions), `GuessAreaKind`.
  - `DxfSource.h`: `LoadDxf`/`ParseDxf` → `FDxfDrawing` (`FDxfLayer`s, lines with block transforms applied, closed shapes, model-space
    inserts (`FDxfInsert`) and texts (with their layer and way), units), `BuildObjectsFromDxf` → `FDxfObjectsResult` (barriers, boxes,
    pillars: 6c-1; gantries, escalators: 6c-2), `FDxfSettings`
    (wall layers, units, origin, pair gap, single-line thickness, ...; a `USTRUCT` saved with the layout), `GuessWallLayers`,
    `BuildWallsFromDxf` → `FWallBox`es, `RasterizeDxf` (the drawing as a picture for the floor), `GetDxfPlanBounds`/`GetDxfOrigin`/
    `GetDxfPlanSizeMetres`, `GetSupportedUnits`/`GetMetresPerUnit`/`GetUnitsName`, `GetDxfOverviewBounds`/`RasterizeDxfOverview`
    (the whole drawing, every layer, to choose areas on), `FDxfHighlight` / `FDxfHighlightParts` / `FindHighlightParts`
    (what a layer or block holds and where, for the panel's highlight: UI-2).
  - `FloorplanImage.h`: `CheckFloorplanFile` (which files can be read, and what to tell the user about the rest: every later reader is decided here),
    `FGrayImage`, `LoadGrayImage`/`DecodeGrayImage` (ImageWrapper; transparent pixels count as white paper; at most 100 megapixels, checked from the header before decoding),
    `FindThreshold` (Otsu), `FindWallAngle`, `BuildWallsFromImage` → `FWallBox`es (in metres, with a yaw; the subsystem converts to cm),
    `ShrinkImage` (for display), `SaveGrayImageAsPng`.
- **`USiteImportSubsystem`** (LayoutEditor): keeps the loaded floorplan, a picture or a drawing (`IsDrawing`; `LoadFloorplan` picks by extension), and the settings
  (`GetSettings` / `SetSettings`, which resizes the picture to a new scale; `GetDrawingSettings` / `SetDrawingSettings`, which redraws the drawing when its wall
  layers or units change), shows it on the floor, and hands both to `FLayoutSaveLoad` to save with the layout. `Generate` builds the walls from either and
  places one `Wall` (`ULayoutEditorSystem::GetWallType`) per box, the slabs as `Floor`s and the objects as `Barrier` / `Box` / `Pillar`
  (`GetObjectTypeName`) with `ULayoutEditorSystem::SpawnObject` (`PlaceGenerated`, one undo step). `ClearGenerated` deletes everything
  generated. See Undo below. `AutoSetUp`, `LineUpFloors` and `GetSetUpFindings` (the Simple view's set-up, the floors
  lined up, what it found) are in `SiteImportAutoSetUp.cpp`: see [Simple import](#simple-import-ui-3a) and
  [UI-3b](#floors-lined-up-by-themselves-ui-3b).
- **`AFloorplanUnderlay`** (LayoutEditor): the picture on the floor (see below).
- **Panel**: File → **Import floorplan...** (`UImGuiSystem::DrawSiteImportWindow` in `ImGuiSiteImport.cpp`): the **Simple** view
  (`DrawSimpleSiteImport`, see [Simple import](#simple-import-ui-3a)) or **All settings** (`DrawSiteImportSteps`), in four steps, each
  header with a ✓ / ⚠ / ⌛ state: **1 Choose areas** (`DrawAreaStep`, `DrawAreaPicker`), **2 Units and wall layers** (`DrawDrawingLayers`)
  or **2 Scale** (`DrawPictureScale`, with the measuring), **3 Filters** (`DrawDrawingFilters` / `DrawPictureFilters`, closed at first),
  **4 Preview and generate** (`DrawGenerateStep`). Hovering a layer or block row highlights it (`PaintHighlight`, `DrawHighlightTooltip`:
  see [Layer highlight (UI-2)](#layer-highlight-ui-2)).

## How a picture becomes walls (`BuildWallsFromImage`)

1. **Threshold:** pixels at or below the grey level are walls (above it with *Light walls on dark background*). Automatic: Otsu's method,
   taking the middle of the best range so a black-and-white drawing splits at mid-grey.
   **Keep area** (see [Filters](#filters-only-walls-come-in)): pixels outside it are cleared (`KeepOnly`).
2. **Ignore marks:** groups of touching dark pixels whose bounding box is smaller than *Ignore marks smaller than* on both sides
   are dropped (text, door numbers, symbols). This runs at full resolution. Long thin marks such as dimension lines stay, unless
   *Ignore lines thinner than* is set: a morphological opening (`RemoveThin`, shrink then grow by a square) drops every line thinner
   than that (rounded down to an odd number of pixels, so a line at least that thick always stays: `FFloorplanResult::ThinLineWidth`),
   also where it touches a wall (door swings,
   table rules, dimension lines, frames), and keeps thicker shapes exactly. Off (0) by default: a plan drawn with thin
   single-line walls would lose them. The square judges a line at an angle a as (|cos a| + |sin a|) times thinner (1.41 at 45°);
   on a turned plan (*Wall angle*) the square is made that much smaller, so walls along the plan are judged by their real
   thickness. Diagonal lines on a straight plan still count as thinner.
3. **Grid cell:** each block of pixels becomes one cell, solid if any pixel in it is (thin walls aren't lost). The cell is a whole number of
   pixels, rounded up from *Grid cell* (at least `ULayoutEditorSystem::MinBlockSize`, 5 cm, so no wall is thinner than a block can be).
   - With a **wall angle**, the walls are first grown by half a cell (`Grow`), then seen on a grid turned by the angle about the plan's
     centre (`TurnGrid`), where a cell is solid when more than half of it is wall. A wall drawn at an angle has a one-pixel staircase
     along its edges, which "any pixel" turned into bumps
     that split every long wall (a turned room: 69 walls instead of 4); the grow keeps lines thinner than half a cell, which "more than
     half" alone lost. Then `TrimEdgeLayers` clears the partial one-cell layers a turned edge leaves (an edge that falls part-way
     into a row of cells makes that row solid in some places only, and each piece split the wall: 134 walls for that room). Result:
     one straight wall per side, a few small pieces where walls meet at corners, walls about the drawn thickness.
4. **Close gaps:** grow then shrink (morphological closing) fills gaps up to *Close gaps up to* (`MaxGapWidth`) wide, rounded down to an
   even number of cells (the message says what was used: `GapWidthFilled`), e.g. walls drawn as two lines. Walls
   don't get thicker and doorways wider than the setting stay open. Walls at the picture's edge don't shrink.
5. **Rectangles:** greedy. From each cell not yet covered, the larger of grow-right-then-down and grow-down-then-right. A straight wall is
   one Wall; an L or T is two or three. It stops at `MaxWalls` + 1, so a noisy picture is refused without building millions first.
   On a turned grid the boxes are turned back by the angle (`FWallBox::Yaw`).

**Placement:** centred on the world origin, the top of the picture towards +X and its right towards +Y. That is the picture as seen from
above, not mirrored (UE's top view has X up and Y right). Walls stand on Z = 0 and are *Wall height* tall (default 3 m). The level's own
floor is used; no Floor object is made.

**Wall angle** (`FindWallAngle`; measured automatically when a picture is opened in the panel, which says so when it isn't 0, and again with *Detect*): projection profiles, as for straightening a scanned page. The solid cells (picture
coarsened to at most 512 px) are counted in one-cell strips along and across each direction from −45° to 45° (every 0.5°, then every
0.05° around the best); where the walls run that way they fall into few strips, so the sum of squared counts peaks. Walls at right
angles count the same; a tie keeps the angle nearest 0, so a straight plan stays at 0.

**Limits in `Generate`** (all checked before anything is removed, so the walls already there stay): a plan over `MaxPlanSizeMetres`
(2 km) on a side is refused, since the runtime navmesh only ever grows and one wrong scale would slow it for the session; over the
300 m floor gives a warning. More than `MaxWalls` (10000) is refused, since the scale or threshold is probably wrong.
More than `WarnWalls` (2000) is placed with a warning. No walls found is also refused, keeping the previous walls.

**Undo:** a Generate is one step, also when it replaces walls: removing and placing are grouped (`ULayoutUndoRedoSystem::BeginStepGroup`/
`EndStepGroup`). Clear is one step. A generated wall carries the actor tag `FLayoutObjectState::FromFloorplanTag` (set by
Generate before `RecordPlaced`, and by loading a layout as each wall is spawned), and `bFromFloorplan` is part of
`FLayoutObjectState`: undo, redo and replay seeks (Live, Run from Here, a congestion or report marker, a loaded `.ccreplay`)
re-make walls as new actors from that photo, so they still count and the next Generate replaces them instead of stacking a
second set. A paste is hand-placed (`ULayoutClipboard` copies with the flag off). Hand-placed walls are never touched. The
picture, its opacity and the settings aren't undone. Generate and Clear are disabled while the timeline shows a past moment:
Live would put back the walls they removed and keep the ones they placed (the recording doesn't know them).

## How a DXF drawing becomes walls (`BuildWallsFromDxf`)

DXF doesn't go through the occupancy grid: its lines become walls directly, at their exact positions and angles.

**Reading** (`ParseDxf`, ASCII DXF only; binary DXF is refused, saying to save as ASCII). Model space only (`67 = 1` and
`*Paper_Space` blocks skipped). Files over 300 MB, or over 2 million lines once blocks are drawn, are refused.
- `LINE`; `LWPOLYLINE` and old-style `POLYLINE`/`VERTEX`/`SEQEND` (closed flag; a curved part, a bulge, becomes chords of at most 15°;
  meshes and polyface meshes skipped). Each line remembers its whole shape's length (`FDxfSegment::ShapeLength`).
- `INSERT`s of blocks: position, X/Y scale, rotation, the block's base point, column/row arrays, nested up to 8 deep (a block that
  inserts itself is drawn once); lines on layer `0` in a block take the `INSERT`'s layer, as in CAD; extrusion `(0, 0, -1)`
  (a mirrored object coordinate system) flips X.
- `CIRCLE` (since 6c-1, for round columns): a closed polyline of 24 corners (`SiteImport::CircleCorners`), lines and a shape.
- Text, dimensions, hatching, `ARC` (door swings), splines, ... are skipped and counted (shown in the panel), as are
  lines with unreadable numbers (`nan`, `1e999`).
- Units from the header's `$INSUNITS` (mm, cm, dm, m, km, inch, foot, yard: one table in `DxfSource.cpp`, `GetSupportedUnits`); none
  given or a code not in the table: millimetres, as building plans are, and the panel says "read as mm". The panel's
  **Drawing units** overrides it.
- DWG: the user converts it to DXF (free ODA File Converter, or Save As DXF in AutoCAD); opening a `.dwg` says so (`CheckFloorplanFile`).
  Reading DWG directly needs the paid ODA SDK, or LibreDWG, whose GPL licence would cover the `.exe`.

**Wall layers.** Only lines on the layers with the **Walls** role become walls (roles since 5a: see
[Floors (Phase 5a)](#floors-phase-5a)). A new drawing gives the layers with `WALL` in their name (`A-WALL`, `WALLS`, ...) the
Walls role, or all of them but the floor layers if none has (`GuessWallLayers`, `GuessLayerRoles`). The panel lists every layer
with lines, its line and closed-shape counts and its role.

**Blocks left out.** Lines drawn by a block inserted in model space (`FDxfSegment::Block`; blocks nested in it count as it: a door
made of a frame block and a leaf block is one door) are never walls (nor, since 6c-1, objects) when that block is ticked under *Leave out blocks*
(`FDxfSettings::ExcludedBlocks`), even on a wall layer. A new drawing (or one whose saved settings an older build dropped) ticks
names with DOOR, FURN, CHAIR, DESK, TABLE, TITLE, NORTH or LOGO in them (`GuessExcludedBlocks`). **Not windows:** a wall's face
lines stop at a window's jambs and the window block draws the sill across the opening, so leaving it out would make a gap agents
walk through; doors are openings anyway. Blocks that draw no line aren't listed. A line is a wall line when its layer has the
Walls role and its block isn't ticked (`IsWallSegment`, `FLayerFilter` in `DxfSource.cpp`: the one place the rule is, also for
the Floors layers' shapes); only those count for the
plan's box, the walls and the black lines on the floor. Known gap: a whole plan inserted as one block (a bound xref) is one
block, so the doors nested in it can't be left out on their own.

**Placement:** like a picture: the drawing's up (+Y) towards world +X, its right (+X) towards +Y. The drawing point at the world
origin (`FDxfSettings::Origin`) is fixed when the drawing is opened: the centre of the box round the **wall layers'** lines
(`GetDxfPlanBounds`), so stray lines on other layers far away don't move the plan. Ticking layers later doesn't move it either, so
walls generated again stay under the objects placed by hand; **Centre on the wall layers** in the panel moves it on purpose (with
areas, to the middle of the import area's wall lines; choosing an area centres on its box instead). Saved with the layout.
Walls are rotated Wall objects at the drawing's exact positions and angles, no grid.

**Use the drawing's own (0, 0)** (step 2, *World centre*; `FDxfSettings::bUseDrawingOrigin`, `SetUseDrawingOrigin`): the
drawing's (0, 0) is the world origin, and choosing areas never moves it. For a drawing whose (0, 0) means something: one
exported from a layout (the sample `PunggolCoast.dxf`, made from `StationLayouts/PunggolCoast.json`, has the layout's
origin at its (0, 0)), or a CAD plan with its (0, 0) on the station; its walls then land where that layout's objects are.
Off by default; when the drawing's (0, 0) is well inside its wall layers' box (`IsDrawingOriginInsideWallLayers`: more than a
tenth of the plan's smaller side in from every edge, so a plan drawn from its corner at (0, 0) doesn't count) the panel says
it may be meant (`IsDrawingOriginInsideWallLayers`, kept by the subsystem; the box, so a (0, 0) between two views
counts too). Not for a (0, 0) kilometres away (a national grid's): Generate refuses walls further than 2 km from the world
centre (`GetDxfReachMetres`, checked for every drawing) and warns past the floor's edge, and the panel shows the reach next
to the box while it's ticked. Turning it off (or *Centre on the wall layers*) centres on the wall layers again. The area picker
marks the world centre with a green cross; step 2 gives it in drawing units. Saved with the layout (an older build drops
the flag and keeps the origin, (0, 0), as a fixed one).

**Walls** (in metres, after the units), each stage a function in `DxfSource.cpp`:
1. `GatherWallLines`: the wall lines about the origin, cut to the keep area (`ClipToBox`; lines wholly outside it left out).
2. `JoinCollinear`: collinear pieces that touch or overlap (within 2 mm, 0.5°) are joined, as polylines split walls at every
   vertex and some lines are drawn twice. Touching two by two isn't enough, since a curve drawn in fine pieces does that too:
   each group is checked against its longest member's line (`JoinStraightRuns`), and only the pieces on that line join, one
   line per gap-free stretch; the rest go round again. So a fine curve stays a curve. (A group of over 2000 pieces is left as it is.)
3. `DropShortLines`: lines shorter than *Ignore lines shorter than* (5 cm) go, after joining (a wall drawn in tiny pieces is
   kept), unless their shape is longer (a small round column's 4 cm chords are kept).
4. **Pairs** (`FindPairCandidates`, `ClaimPairs`): two lines within 2° of parallel and side by side for at least 5 cm are one wall
   drawn as its two faces if they're 2 cm to *Two lines closer than* (`MaxPairGap`, 0.6 m) apart **at both ends of where they run
   side by side**, on the same side (`GetPairGap`; lines a few degrees apart are only a pair where they're really that close).
   One Wall from the middle between them at one end to the middle at the other, as thick as their mean gap. Closest pairs first;
   each line keeps the parts no wall has taken (`FLineCoverage`), so a long face pairs with several shorter ones (a wall broken by
   doorways on one side). Lines are found through a spatial hash (`FLineHash`); more than 5 million nearby pairs (wrong units,
   dense hatching on a wall layer) is refused (`bTooDense`) rather than freezing.
5. `AbsorbShortLeftovers`: short parts left over (at most `MaxPairGap`) go into the wall beside them when they lie between two walls
   on the same line (a T-junction: the outer face runs on where the side wall meets the inner one) or run from a wall to another
   line (a corner: the outer face is longer than the inner one by the other wall's thickness). So corners and junctions are closed.
6. `EmitWalls`: lines across the end of a paired wall (its end cap) are dropped. Every other line becomes a wall *Single-line
   thickness* (15 cm) thick, centred on it and half that longer at each end, so corners of single-line walls close; slivers left
   between walls shorter than 5 cm go. No wall thinner than `ULayoutEditorSystem::MinBlockSize`; at most `MaxWalls` + 1.

**On the floor** (`RasterizeDxf`): the wall layers' box made symmetric about the origin, plus 5 % (at least 0.5 m) each side, at most
4096 px and at least 1 cm per pixel; what becomes walls black (2 px), everything else light grey (other layers, left-out blocks, lines outside the keep area: for reference), lines off
the picture clipped. It goes in the same `AFloorplanUnderlay`, its centre at the world origin like the walls'. Measuring the scale
and the wall angle are for pictures only. The wall layers' size is measured when the drawing or its layers or units change
(`GetDrawingPlanSizeMetres`), not every frame.

**Limits in `Generate`** (`BuildDrawingWalls`; pictures: `BuildPictureWalls`): the same as for pictures (2 km, 10000 walls, warnings
over 2000 walls and the 300 m floor), with the wall layers' box as the plan size; also refused under 2 m (`MinDrawingSizeMetres`: a
drawing in metres read as mm is 1000 times too small, and the panel shows the size in red), and when too dense. The messages say
to check the units, a stray line on the wall layers, or which layers have the Walls role.

## Filters: only walls come in

What isn't a wall (title block, tables, legend, doors, furniture, dimension lines) is kept out in these ways:

| | Picture | DXF drawing |
|---|---|---|
| Always | | Text, dimensions, hatching, arcs (door swings), splines and paper space (most title blocks and tables) skipped |
| Small things | *Ignore marks smaller than* (text, numbers, symbols) | *Ignore lines shorter than* |
| Thin things | *Ignore lines thinner than* (door swings, table rules, dimension lines, frames; off by default) | |
| By kind | | Layer roles (Walls / Floors / Barriers / Boxes / Pillars / Ignore); blocks such as doors and furniture left out (not windows: their sills close the wall) |
| By place | **Areas** (Choose areas: each top view a floor) or the **keep area** | **Areas** (Choose areas: each top view a floor; side views never) or the **keep area** |

**Keep area:** *Or on the floor: Draw the area* in step 1, then two clicks on the floorplan (on its plane, `GetFloorPointUnderMouse`)
set the opposite corners of a rectangle; only walls inside it are made, so a title block, tables or a legend beside the plan are
cut away. With areas marked (below) the two clicks move the import area instead (or add a top view). *Whole floorplan* (step 1's
toolbar) clears it, and the areas. It's outlined on the floor while the panel is open (`DrawFloorplanOverlay`) and needs the floorplan shown.
Stored in the floorplan's own coordinates (`USiteImportSubsystem::SetKeepAreaFromWorld`, `WorldToSource`/`SourceToWorld`):
`FFloorplanSettings::KeepArea` in fractions of the picture (X right, Y down), so it stays on the same part of the picture when the
scale changes; `FDxfSettings::KeepArea` in drawing units, cutting lines that cross it. The walls keep their places (the plan is
still centred as before); the drawing on the floor still shows everything, grey except what becomes walls (the wall lines' parts
inside the area), which is black. Saved with the layout with the other settings; not undone. Opening another picture or drawing
starts without one. Two clicks closer than 10 cm or in a line, or an area wholly off the floorplan, change nothing (the area
there was stays). With no wall inside it, Generate says so ("No walls inside the keep area"), and so does the drawing's size line
in the panel. *Detect* (the wall angle) only looks inside it, so a title block's straight text doesn't pull a turned plan's angle
to 0.

## Areas: top views and side views (Phase 6a)

A station drawing usually holds several views side by side in model space: plans of each level and sections. Plans
become walls (since 5a every plan is a floor, at its height: see [Floors (Phase 5a)](#floors-phase-5a)); sections never do.
The user marks them straight after opening the file.

**Choose areas** (step 1, open after a file is opened): the whole floorplan as a picture inside the panel
(`USiteImportSubsystem::GetOverviewTexture`: for a drawing `RasterizeDxfOverview`, every layer, dark lines on white, at
most 2048 px, covering `GetDxfOverviewBounds`, which leaves out a few stray lines far from the rest (the middle 99.6 % of
the lines' midpoints, grown by a tenth); for a picture, the picture). Mouse wheel zooms on the cursor, right or middle
drag pans, *Fit* shows it all.
- Drag a box: an area of the kind chosen above the picture, **Top view** or **Side view**, named "Plan 1",
  "Section 1", ... (renamed in the list). Drag a corner to resize; click to select; ✕ in the list to remove.
- The first top view is the **import area**, the *Main* floor since 5a (the radio button in the list picks another top
  view). A side view is never imported. Areas but no top view: Generate refuses, saying to mark one.
- *Suggest areas* (drawings): `FindDxfViews` groups the lines (every layer) that are closer than 3 m to each other on a grid
  of half that (at most 1024 cells a side), merges overlapping groups, drops groups with under 2 % of the largest's lines
  or under 20, and gives each a title: from the texts under it (within a quarter of its height or 5 m below it, whichever is
  more, and a tenth of its width to either side; texts inside another view belong to that one) and the texts inside it
  with a view word, preferring a view word, then a text under the view, then the taller. The title's whole words give the kind: SECTION,
  ELEVATION, SIDE, CROSS, SEC → side; LEGEND, KEY, NOTE(S), TITLE → not suggested; else top. ELEV alone (a lift) isn't
  an elevation. Shown as orange boxes: a click (or *Add*, *Add all*) adds one. On the sample metro drawing it finds its
  three sections with their titles; its two plans touch and come out as one box (drag them by hand). Suggest uses metres
  when *Read as metres* is offered (in its file's units the 3 m gap would swallow the whole drawing).
- Accepting a suggestion past the 64-area limit leaves it on the list. New areas take the first free number ("Plan 1" again
  after Plan 1 was removed).
- *Or on the floor: Draw the area*: the old two clicks on the floor; with areas they move the import area (or add a top
  view). *Whole floorplan* (or removing the last area) goes back to the whole floorplan.
- A corner grabbed keeps its offset from the mouse, and a press that doesn't move (4 px) only selects: clicking a corner
  doesn't resize the area. The picker owns the mouse wheel while hovered (it zooms; the panel doesn't scroll).
- **Continue** closes the step and opens the next ones. The panel's picker state (zoom, suggestions, step 1 open) starts
  afresh whenever the floorplan is replaced, also by loading a layout (`USiteImportSubsystem::GetFloorplanRevision`).

**How areas work** (`ImportArea.h`): `FDxfSettings` and `FFloorplanSettings` both have `Areas` (`FImportArea`: name, box in
the floorplan's own coordinates (drawing units, picture fractions), kind) and `ImportArea`. `SanitizeImportAreas` (called by
both `Sanitize()`s) drops boxes that aren't areas (clips a picture's to it), at most 64, makes `ImportArea` a top view (the
first one if it wasn't) and sets **`KeepArea` to the import area's box**. So every existing keep-area rule (walls only
inside it, the plan's size, the messages, saving) applies to the import area unchanged. Without areas `KeepArea` is left as
it is: a keep area from before 6a still works.
- A drawing with areas shows **only the import area** in the main picture on the floor (`RasterizeDxf`; since 5a the
  other floors get pictures of their own). The rules of changing areas are all in
  `USiteImportSubsystem::EditAreas`: an import area that doesn't contain the drawing's origin moves the origin to the middle
  of its **box** (walls move when generated again); one still round the origin (resized a little, say) keeps it, so the walls
  don't shift against what was placed by hand; changing layer roles never moves it (the box, not its wall lines). Removing the
  last area clears the keep area and centres the drawing on its wall layers again, as when it was opened. A picture keeps
  its centre (as with a keep area). `SetArea` and `AddArea` check on a sanitised copy first (`KeepsEveryArea`), so a box
  wholly off a picture changes nothing.
- Saved with the layout in the settings, with no version bump: an older build drops the areas when it re-saves (its
  keep area, the import area's box, stays).
- Model-space `TEXT`/`MTEXT` are now kept (`FDxfDrawing::Texts`, at most 20000) for the titles, decoded by `DecodeDxfText`:
  `%%u` `%%o` `%%k` (underline etc.: titles are often underlined) dropped, `%%c` `%%d` `%%p`, `%%nnn` and `\U+XXXX` (also in
  TEXT: files before AutoCAD 2007 write non-ASCII so) as characters, and for MTEXT only its formatting codes and braces. They're still counted as skipped for walls.
- **Read as metres**: a drawing under 2 m in its units that would be 2 m – 2 km in metres (`SiteImport::ShouldReadAsMetres`,
  `ShouldSuggestMetres`: drawn in metres, header saying mm, like the sample metro drawing) gets a button in step 1's toolbar
  and next to its size in step 2.
- A drawing with nearly every line on one or two layers (an export from a 3D program, like the sample railway drawing:
  181k lines on `Edges`) gets a warning that layers can't tell walls apart.

## Preview, then Generate (Phase 6a)

Step 4 shows what Generate would do before anything is placed: the walls in red, in the area picker and as outlines on
the floor (*Show the preview*), and the count and summary, or the refusal (too many, too dense, too small, no top view).
- `USiteImportSubsystem::UpdatePreview` (called every frame while the panel is open and step 1 has been continued from, so a
  large drawing's every wall isn't built while its areas are being chosen) builds the walls with the same code as Generate
  (`BuildFloors`: `BuildDrawingWalls` / `BuildPictureWalls`) once the floorplan or its settings stop changing for
  `PreviewDelaySeconds` (0.3 s), so dragging a setting doesn't rebuild every frame. `SetSettings` / `SetDrawingSettings`
  only mark it out of date when what the walls depend on changed (`GetBuildKey`: renaming an area or changing a side view
  doesn't count).
- **Generate** places the previewed walls when the preview is up to date (otherwise it builds them as before): what's shown
  is what's placed. Still one undo step, still replacing the generated walls, still refusing before anything is removed.
- The outlines on the floor are projected with the view's matrices worked out once a frame (`FFloorProjector` in
  `ImGuiSiteImport.cpp`: each corner once, walls wholly off screen skipped; at 10000 walls 40000 projections, not 80000
  `ProjectToImGui` calls each building the view). Like everything ImGui draws over the 3D view they trail a frame while
  the camera moves (a known problem in CLAUDE.md).
- Building is synchronous, as Generate was: a huge picture or drawing makes the panel stutter for a moment after a change (the
  time is logged at Verbose).

## Floors (Phase 5a)

A drawing holds one plan per storey, usually side by side (Punggol: PLATFORM LEVEL PLAN at 0 m, CONCOURSE LEVEL PLAN at
6 m drawn 40 m to the right of its place). **Every Top area is a floor**; the import area is the **main floor** (the
*Main* radio button in the areas table), which still drives everything 6a did with it: the origin rules (`EditAreas`),
the keep area, the main picture on the floor, the clicks on the floor and step 2's sizes. No areas: the whole floorplan is
one floor at 0 m, as before.
- Each Top row of the areas table has **Height** (m, the floor's walking surface above the level's floor) and **Shift
  right, up** (m, in the plan's own directions: a plan drawn 40 m right of the one below gets −40, 0). On `FImportArea`
  (`FloorHeight`, `Shift`), clamped by `SanitizeImportAreas` (not a number → 0, ±500 m, ±2000 m); set with
  `USiteImportSubsystem::SetFloorHeight` / `SetFloorShift` (through `SetArea`, so `EditAreas`' rules hold). The picker
  labels a raised floor with its height.
- **Building** (`USiteImportSubsystem::BuildFloors`, one floor at a time in `BuildFloor`): for each floor
  (`SiteImport::GetFloorAreaIndices`, in area order) a copy of the settings with that floor as the import area, built by the
  6a code (`BuildDrawingWalls` / `BuildPictureWalls`, same checks), then moved to the floor (`SiteImport::FloorToWorld`,
  `GetFloorOffsetMetres`: drawing right → world +Y, up → +X, + height, the same swap as `ToWall`). Every floor shares the main floor's origin, so plans keep their places relative to each other
  before their shifts. One failing floor refuses the whole Generate before anything changes, its name first ("Mezzanine:
  No wall lines inside the import area ..."); so do more than `MaxWalls` walls in all, and a shift that puts a floor's
  walls over 2 km out (a shifted floor's reach is where the shift puts it). Per floor: `FSiteImportFloor` (name and area
  index, height, wall and slab counts, slabs from the drawing or not), one line each in step 4 and the message
  (`USiteImportSubsystem::DescribeFloor`: "Concourse 6 m: 14 walls, 3 slabs (Floors layers)"; step 4 takes the area's name
  now, as a rename doesn't rebuild the preview).
- **Slabs** (Floor objects, 20 cm, top at the floor's height) under every floor, a 0 m one too (since 2026-11-26: the
  empty station level's own floor carries no navmesh, so a platform drawn at 0 m needs its Floor, as PunggolCoast's
  hand-built one has): from the closed shapes on **Floors** layers whose centre is in that floor's box, not drawn by an
  excluded block (`SiteImport::BuildSlabsFromDxf`): a rectangle (4 corners, extra corners on a straight edge ignored,
  right angles within 1°) → one Floor turned with it; any other shape → filled on a grid of 10 cm cells along its longest
  side, row by row (each row crosses the outline's edges once: rows × corners, not cells × corners) and covered with
  rectangles (`ExtractRects`). More than 500 slabs for one floor is refused (the wrong layer has the
  Floors role). No Floors-layer shape in that floor (or a picture): one slab over the box of its walls, turned with its
  longest wall (`SiteImport::MakeSlabUnderWalls`). Placed with `FindObjectType("Floor")` at the box's bottom
  (`SpawnObject` stands it there), flagged generated like the walls: Clear, replace, undo, replay and saving treat them
  the same. A layout without a Floor type gets the walls and a note. Slab helpers (`MakeSlabUnderWalls`,
  `SlabThicknessMetres`, `MinSlabFloorHeightMetres`) are beside `FWallBox` and `FImportArea`, used by pictures too.
- **The navmesh under upper floors.** Wall and Floor objects fill collision underneath for the navmesh
  (`bFillCollisionUnderneathForNavmesh`, from their type's `bSolidUnderneath`): everything under them is solid, so under
  an upper floor's wall or slab the floor below had no navmesh (checked in the game 2026-11-25 on PunggolCoast: none under
  a Floor at 6 m, and a Wall at 6 m across the platform cut it in two). `FLayoutObjectState::SetFromFloorplan` (called
  wherever a generated object is made: Generate, undo/redo and replay seeks through `ApplyTo`, loading) turns the fill
  off for a generated block whose bottom is more than 35 cm (`MaxStepUpCm`) above Z = 0, and on again near it, updating
  the navigation data of a registered component. Hand-placed objects keep their type's setting (see Known limits).
- **Closed shapes** (`FDxfDrawing::Shapes`, `FDxfShape`): closed `LWPOLYLINE`/`POLYLINE`s (flagged closed, or ending where
  they start), their corners with block transforms applied and curves as chords, the repeated first corner dropped; at
  most 100000 (more give no slab; their lines stay). `FDxfLayer::NumShapes` counts them for step 2.
- **Layer roles** (step 2's **Layers** list, replacing the wall-layer ticks): each layer is **Walls**, **Floors** or
  **Ignore** (a combo per layer, `DrawLayerRoleList`, its lines and closed shapes beside it, *All walls* / *All ignored*).
  `FDxfSettings::LayerRoles` with `bHasLayerRoles`; `SiteImport::GetLayerRole` / `SetLayerRole` / `GuessLayerRoles` /
  `InitLayerRoles`; every role in `SiteImport::AllLayerRoles` (the combo's list; `Sanitize` turns any other value into Ignore).
  - Guesses for a new drawing: floor outline layers → Floors (FLOOR or SLAB in the name, or FLOR as its last part or before
    OTLN: `A-FLOR`, `A-FLOR-OTLN`; not the US National CAD Standard's other `A-FLOR-...` layers, casework, fixtures, toilet
    partitions, stairs, whose outlines on a raised floor would all become slabs); otherwise `GuessWallLayers` as before
    (WALL → Walls; no WALL layer → every other layer); the rest Ignore. Since 6c-1 object layers come first (see
    [Objects](#objects-phase-6c-1)). Punggol: `A-WALL` Walls, `A-WALL-BARRIER` Barriers, `A-FLOR` Floors.
  - `WallLayers` stays, made from the Walls roles (`SetLayerRole` keeps it in step at once, `Sanitize` too), so everything
    that reads it is unchanged and an older build still finds the walls. Code that sets `WallLayers` straight (older code,
    the tests from before roles) still works: `Sanitize` gives those layers the Walls role and the other Walls layers Ignore.
  - A layout saved before roles (`bHasLayerRoles` false) gets them when it's opened (`SetDrawing` → `InitLayerRoles`): its
    wall layers stay the Walls (not guessed again), Floors guessed from names for the others.
  - New roles go at the end of `EDxfLayerRole` and in `AllLayerRoles` (saved by name): 6c-1 added Barriers, Boxes, Pillars.
- **Pictures on the floor**: the main floor's (`GetUnderlay`) at its shift and height; each other floor gets its own
  (`GetFloorUnderlays`): a drawing's area drawn about its own box (`SiteImport::RasterizeDxfArea`, not doubled about a far
  origin), a picture's area cut out (`CropGrayImage`), placed at the floor's height and shift. Drawn again when the floors'
  boxes or their area indices, the main floor or a picture's scale change (`FFloorUnderlaysKey`), moved when heights and
  shifts change. Floor clicks (*Draw the area*, *Measure*) land on the main floor's plane (`GetMainPictureZ`).
- **Preview**: walls red and slabs blue (outlines), on the floor just above each floor and in the picker on the plan each
  floor is drawn on (`FSiteImportBuild::WallAreaIndices` / `SlabAreaIndices`, the floor's shift taken off before mapping back).
  `GetBuildKey` keeps every Top area's box, height and shift and the main floor (not names, not Side views): a height,
  shift or role change rebuilds the preview, a rename doesn't.
- The heatmap isn't touched: it finds the levels in the navmesh after every rebuild (0 / 6 m on Punggol).
- Saved with the layout in the settings, no version bump: an older build drops roles, heights and shifts when it
  re-saves (it keeps `WallLayers`, so the walls still come from the same layers; this build then guesses the Floors again).
- Punggol: Platform (0 m) and Concourse (6 m, shift right −40, its box wide enough to take in the escalator landings drawn
  left of the concourse rectangle, drawing x 38.7–51.6 m): `A-FLOR` gives the concourse and the landings, which leave the
  escalator wells open. With SECTION A-A's levels picked (6b-2), the 3 m landing inside the platform plan and the exit
  landings at 11 / 16 m drawn on the concourse plan get their own heights.

## Heights from side views (Phase 6b-1)

A station drawing's section shows how high each floor is, so the floors' heights needn't be typed. The user picks the
section's floor lines as **levels**, and gives each floor (Top view) one of them as its height.

- **Picking** (step 1): select a Side view (click it in the picker), press **Pick levels**, and click a floor's line in it.
  While pointing, the line a click would pick is drawn orange across the side view with the height it would get. Each
  click adds a **level** (`USiteImportSubsystem::AddSectionLevel` → `SiteImport::AddSectionLevel`, `FImportArea::SectionLevels`; one within 1 cm of another is refused; at most 32 per
  side view). Clicking another side view selects it; anywhere else, Esc or *Stop picking* stops. Picked levels are drawn as
  dashed teal lines across their side view, labelled with their heights and the datum.
- **Snapping** (`SiteImport::FindSectionLines`, `SnapToSectionLine`): the side view's horizontal lines (within 1°, at a
  height inside its box and reaching into it, cut to it: a box round part of a long section keeps its floors' lines; every
  layer and block: a section's lines are rarely on wall layers), cached per box (`GetSectionLines`). A click picks the nearest one within 8 px. Sections draw floors as slabs, so **a slab's bottom line
  gives its top** (where people walk): a line at most 0.6 m above it with at least 80 % of both lines overlapping. A
  wall's top (metres up) or a short line (a gantry) over a long slab isn't one.
- **Heights** (`SiteImport::GetSectionLevelHeight`, `GetSectionHeightAtY`): each side view has a **datum** level
  (`DatumLevelIndex`: its first, until another is chosen; the first picked after all were removed is again, at 0 m) at a
  typed height (`DatumHeight`, 0 m by default); the other levels are as far from it as they're drawn (the drawing's
  units: changing the units or *Read as metres* changes them). Under the areas table, **Levels of <side view>** lists them
  highest first: the radio button makes one the datum (at the height it has, so nothing moves), the datum's height is
  dragged there, ✕ removes one. The table's Side rows say how many levels they have.
- **Floors**: a Top row's **Height** gets a button listing every side view's levels ("Section A-A: 6 m"); choosing one
  links the floor to it (`SetFloorHeightFromLevel`; `FImportArea::HeightFrom`, an `FSectionLevelLink`), and the cell then shows the level, with
  *Typed* to undo the link. Typing a height also undoes it. The floor's `FloorHeight` is worked out again whenever the
  drawing settings change (`SiteImport::ApplySectionLevelHeights` in `SetDrawingSettings` and `SetDrawing`; not while the drawing isn't there, e.g. a layout's unreadable `.dxf`, whose saved heights are kept), so everything that
  reads it (the build, its key, the preview, the pictures on the floor) is unchanged: a linked floor builds exactly like the
  same height typed.
- **Removing** a level or a side view: the floors given it keep their heights, typed (`RemoveSectionLevel`,
  `RemoveImportArea`); the links to other levels and areas follow their indices. Removing the datum makes the first level
  left the datum at the height it had. `SanitizeImportAreas` does the same when it drops an area or a level that isn't a
  number, and undoes links to anything that isn't a side view's level.
- Adding a level rebuilds the preview even if no floor uses it: since 6b-2 a Floors shape may meet it.
- Saved with the layout in the settings, no version bump: an older build drops levels and links but keeps each floor's
  height as it was last worked out, so its walls come out the same.
- Pictures have no lines to pick: a picture's floors keep typed heights.
- Punggol: a Side view round SECTION A-A, levels 0 / 3 / 6 / 11 / 16 m (its floors are 0.2 m slab rectangles: clicking
  either edge gives the top), the Concourse given 6 m.

## Heights per Floors shape (Phase 6b-2)

A plan holds landings at other heights than its floor (Punggol: a 3 m landing inside the platform plan, exit landings at
11 and 16 m drawn on the concourse plan). The section shows each one as a slab whose span along the section is the
landing's span in the plan, so each Floors shape takes the height of the picked level whose line meets it at both ends.

- **Fitting a side view** (`SiteImport::FitSectionDirection`, `SectionFit.h`): which way of the plans the section runs
  along, left to right (`ESectionDirection`: right = the drawing's +X, left, up = +Y, down), and its offset (section X =
  position along it + offset, drawing units).
  - The shapes are the Floors shapes (`SiteImport::GetFloorsShapeIndices`, the same as `BuildSlabsFromDxf` takes) whose
    centre is in a top view, each moved by that floor's Shift onto its true place.
  - The lines are the side view's horizontal lines (`FindSectionLines`) at its picked levels (within 1 cm). Runs of them
    meeting end to end are joined (a slab's top drawn in pieces), and the pieces stay too (two slabs side by side).
  - Voting: for every shape and line whose lengths agree within 0.6 m, line start − shape start goes into a 5 cm
    histogram. The 8 best bins (with their neighbours) give offsets. Under each, the shapes whose two ends are both within
    0.3 m (`SectionMatchToleranceMetres`) of one line's ends are counted. Most matched wins, then the smaller offset, then
    right, left, up, down (`SiteImport::AllSectionDirections`, beside the enum in `ImportArea.h`). More than a million
    shape × line pairs (`MaxSectionFitPairs`, a wrong Floors layer): not fitted (`bTooManyPairs`, said in the panel).
  - **Uncertain** (`bAmbiguous`, Auto only): another direction fits as many shapes (a station symmetric along the
    section, or only the 0 m level picked yet), or only one shape of several meets a level (a coincidence would too). The
    fit is still used; the panel says to pick more levels or choose the direction.
  - Which floor a shape belongs to is one rule, `SiteImport::FindShapeFloor` (the first top view its outline's centre is
    in), for the fit (its shift), the auto-filled levels and the slabs (a shape in two overlapping top views is made once).
- **Choosing it**: under **Levels of <side view>**, **Runs along**: *Auto (up)* (what was found) or one of the four
  (`FImportArea::SectionDirection`, `USiteImportSubsystem::SetSectionDirection`; with a direction chosen only its offset
  is found). A line under it says "7 of 7 Floors shapes meet a level", or that none does (pick more levels, check the
  Floors layers or the direction), or that the fit is uncertain. `GetSectionFit` is kept until what the fit reads
  changes (`GetSectionFitKey`: not floors' heights, links or the datum, so dragging them doesn't refit every frame).
- **Slab heights** (`SiteImport::MatchShapesToLevels` once per build, in `BuildFloors`; `BuildFloor`): every side view with
  levels is fitted, and each shape gets the levels it meets. A slab's top is its shape's level nearest the floor's height
  (`PickShapeLevel`: the floor's own first), or the floor's height when its shape meets none. **Never another floor's
  level** (a level within 1 cm, `SameHeightMetres`, of another top view's height, unless it's this floor's too): stacked
  floors often span the same walls, so a floor's outline may meet the line of the floor above or below (its own line
  broken by a void, say); it then stays at its floor's height. A landing drawn on one plan at another floor's height is
  therefore made at its own floor's (draw it on that floor's plan). Slabs are now made on
  **every** floor, a 0 m floor too (at first not those at 0 m, as the level's floor was taken to carry agents there;
  since 2026-11-26 those too). `BuildSlabsFromDxf`'s `IsShapeWanted` leaves out other floors' shapes before they count
  towards `MaxSlabsPerFloor`, and `OutShapeIndices` tells which shape each slab came from (a shape covered with
  several rectangles gives each its height). A raised floor with no slab at its own height still gets one under its walls
  (`FSiteImportFloor::bSlabUnderWalls`; the summary then says "Floors layers and under its walls"). `BuildFloor` fills
  the floor's summary and a per-slab flag (`FSiteImportBuild::SlabAtOtherHeightFlags`) the picker's labels read.
- **Floors with no height** (`LinkFloorsToShapeLevels`, after a level is picked or a direction chosen): a top view not
  linked to a level and on the level's floor (within 5 cm of 0 m, `MinSlabFloorHeightMetres`, as for slabs) is linked, as
  if chosen in its Height, to the level its **largest** Floors shape meets (`FindLargestShapeLevel`), **never one another
  floor has** (linked, or at its height; floors linked earlier in the same pass count). Nothing is linked if that shape
  meets none or several of the rest. A typed height other than 0 m, or a floor already linked, is never changed. The
  message says which floors got levels ("floors given levels from their Floors shapes: Platform 0 m"). Punggol: picking
  0 m gives the Platform 0 m, picking 6 m gives the Concourse 6 m.
- **What it says**: step 4 and the message count each floor's slabs at other heights ("CONCOURSE LEVEL PLAN 6 m: 22
  walls, 5 slabs (Floors layers, 2 at 11 m / 16 m)"). The picker labels those slabs with their heights
  (`GetPreviewSlabLabels`), and their outlines on the floor are at their own heights.
- The preview's build key keeps the side views that have levels (box, levels, datum, direction): adding a level, moving
  the datum or choosing a direction rebuilds it. A side view without levels still doesn't.
- Saved with the layout in the settings (`SectionDirection` by name), no version bump. An older build drops the direction
  (this build then finds it again) and makes the slabs at their floors' heights, as before.
- Walls are not moved: a wall standing on a landing stays at its floor's height (see Known limits).
- Checked headless on PunggolCoast.dxf (2026-11-26):
  - Setup: suggested areas, the Concourse shifted −40, levels 0 / 3 / 6 / 11 / 16 m.
  - Fit: up, offset 0, 7 of 7 shapes. The Platform and Concourse filled in by themselves.
  - Result: 28 walls and 6 slabs. Escalator landings and concourse at 6 m; exit landings at 11 m (world x −71.8..−63.8)
    and 16 m (x 72.4..76.4); the 3 m landing at x −3.5..3.5. These match `StationLayouts/PunggolCoast.json`'s Floors.

## Objects (Phase 6c-1)

A drawing's barriers, equipment and columns become the layout editor's own **Barrier**, **Box** and **Pillar** objects
instead of walls (or nothing), placed with the walls and slabs by Generate.

- **Inserts** (`FDxfDrawing::Inserts`, `FDxfInsert`): every model-space `INSERT` (each array cell its own) that drew a line
  is kept with its block, its own layer, the layer most of its lines are on (`LineLayer`: a column block drawn on `S-COLS`
  but inserted on layer 0), and the box round the lines it drew (nested blocks too) along the block's turned X axis
  (`Centre`, `Size`, `RotationDegrees`; mirroring included). Recorded by the block expander (`FExpander::AddInsert`).
  `FDxfShape::Insert` says which insert drew a shape. `FDxfLayer::NumInserts` counts them for step 2 ("12 lines, 1
  closed shape, 13 blocks"). At most 100000.
- **Circles** (`CIRCLE`, for round columns): a closed polyline of 24 corners (`SiteImport::CircleCorners`, chords
  `MaxChordDegrees` apart as curves are), lines and a shape. Under 5 cm across (`MinObjectSizeMetres`, in the file's
  units) skipped: tactile dots and symbols would only use up the drawing's lines and shapes.
- **Roles** (appended to `EDxfLayerRole`): **Barriers**, **Boxes**, **Pillars**. Guesses (`GuessLayerRoles`), the first that fits:
  - by name: BARRIER, HANDRAIL, RAILING, FENCE or a PSD part → Barriers (so `A-WALL-BARRIER` is a barrier layer, not a wall
    layer); COLUMN, PILLAR or a COLS / COL part → Pillars (not COL inside a word, COLOUR); EQPM or EQUIP → Boxes. Not RAIL
    alone (a track's rails).
  - floors' outline layers → Floors (as in 5a);
  - a layer four in five of whose lines are drawn by blocks named COLUMN or PILLAR → Pillars (`FindBlockLayerFlags`, which also guesses Gantries and Escalators from block names since 6c-2);
  - then walls as before.
  An older layout's wall layers stay walls (`InitLayerRoles`), `A-WALL-BARRIER` too; the other layers get the new guesses.
- **Building** (`SiteImport::BuildObjectsFromDxf`, per floor with the floor's settings copy; `FObjectBuilder`):
  - **Barriers** (`AppendBarriers`): the Barriers layers' lines through the wall builder (`BuildWallsFromDxf` with
    `EDxfLayerRole::Barriers`), cut to the floor's box as walls are, so a thin rectangle is one barrier as thick as it's
    drawn and a single line `SingleLineThickness`; `BarrierHeight` high.
  - **Inserts** (`AppendInsertObjects`): an insert whose own layer, or else its `LineLayer`, has the Boxes or Pillars role
    is one box or pillar, its box round its lines; unless it's a **group** (`IsGroupOfShapes`: some of its closed shapes
    lie apart from its largest, as two columns in one block or a column grid do): then nothing comes from the insert itself.
  - **Shapes** (`AppendShapeObjects`): each closed shape on a Boxes or Pillars layer that no object-making insert drew (a
    group's shapes, an insert's on no object layer, a whole plan inserted as one block): a Boxes shape made as slabs are
    (a rectangle one turned box, any other shape covered with rectangles: `AppendShapeBoxes`, shared with
    `BuildSlabsFromDxf`), a Pillars shape its box.
  - A pillar is round when it has at least 8 corners each within 10 % of their mean distance from its middle (an insert:
    its largest shape; an octagonal column counts): a **Pillar** of that circle's diameter (2 × the mean distance);
    otherwise (a square column) a **Box** of its footprint. Height `GetPillarHeight`: up to the underside of the next
    floor above (its height − 20 cm slab), on the top floor (or with no areas) `TopFloorPillarHeight`.
  - Boxes and pillars are on the floor `SiteImport::FindFloorAt` gives for their centre (the first top area whose box holds
    it, as Floors shapes' `FindShapeFloor`), so overlapping areas don't both make one; with no areas, those centred in the
    keep area. Nothing under `ULayoutEditorSystem::MinBlockSize` a side (it would be snapped at its first edit), nothing
    drawn by an excluded block. More than 5000 on a floor (`MaxObjectsPerFloor`) or 10000 in all (`MaxObjects`) refuses
    the Generate.
- **A floor of objects only**: a floor with barriers, boxes or pillars but no wall lines builds (a mezzanine or a platform
  edge marked on its own; "inside the import area (no walls)"); one with neither is refused, saying there are no walls.
  Its slab, if it's raised and has no Floors shape, goes under its objects.
- **Heights** (`FDxfSettings::BarrierHeight` 1.2 m, `BoxHeight` 1 m, `TopFloorPillarHeight` 4.5 m): a drawing has none, so
  step 2 shows a field for each role some layer has. Objects stand on their floor's height.
- **Placing** (`USiteImportSubsystem::PlaceGenerated`): the objects after the walls and slabs, in the same undo step,
  each `SpawnObject` of its kind's type (`GetObjectKind` → `ESiteImportObjectKind` → `GetObjectTypeName`: "Barrier",
  "Pillar", "Box") sized by its default size, flagged generated before `RecordPlaced` (so Clear, replace, redo, replay
  seeks and save/load treat them as the walls). A layout without one of those types places the rest and says how many
  couldn't be placed. Generate's message counts what was placed (`FPlacedCounts`), the preview what was built.
- **Preview** and messages: objects outlined in the picker and on the floor in their colours (barriers orange, pillars
  green, boxes grey; `GetPreviewObjects`, `GetPreviewObjectCorners`, `GetPreviewObjectOverviewCorners`), counted by kind
  ("17 walls, 7 barriers, 13 pillars, 14 boxes and 5 slabs", `GetPreviewCountsText`; per floor in `DescribeFloor`,
  `FSiteImportObjectCounts`).
- **Saved** in the settings (roles and heights), and the layout version goes up to **14**: the layout file is read with
  `FJsonObjectConverter`, which refuses a whole file with an enum name it doesn't know, so a build from before 6c-1 would
  call a layout with these roles "not a valid layout file". With version 14 it says the file was saved by a newer version.
- Checked headless on PunggolCoast.dxf (2026-11-26, drawing's own (0, 0), Concourse 6 m, shift −40): 7 barriers, 13
  pillars (2 × Ø0.9 × 5.8 m on the platform, 11 × Ø1.6 × 4.5 m on the concourse), 14 boxes, each within 0.03 cm of
  `StationLayouts/PunggolCoast.json`'s and at its size, except three ramps drawn as boxes (their footprint, 5.59 m for
  6.4 m tilted) and heights (boxes at 1 m, the 2.2 m platform screen doors at 1.2 m). 17 walls from `A-WALL`.

## Gantries and escalators (Phase 6c-2)

A drawing's fare gantries and escalators become the layout editor's **Gantry** / **Gantry (accessible)** and **Escalator
(2 lanes)** / **Escalator (1 lane)** objects (their actors: `ACrowdGantry`, `ACrowdEscalator`, ...), placed with the rest by
Generate.

- **Roles** (appended to `EDxfLayerRole`): **Gantries**, **Escalators**. Guessed by name: GANTRY, FAREGATE, FARE-GATE,
  TURNSTILE, or FARE as a name part (`A-FARE`, `FARE_GATE`; not WELFARE) → Gantries; ESCALATOR, or an ESCL / ESC name part
  (`A-ESCL`, `A-ESC`; not ESCAPE, DESC) → Escalators; equipment (EQPM / EQUIP) is tested first, so `A-EQPM-FARE` (ticket
  machines) is Boxes. Also a layer four in five of whose lines are drawn by blocks so named (`FindBlockLayerFlags`, which
  6c-1's column guess now shares).
- **Gantries** (`FObjectBuilder::AddGantries`): each insert whose own layer, or else `LineLayer`, has the Gantries role.
  Its cabinets are its closed shapes at least a third the size of its largest (not paddles or slots), not lying inside
  another (a panel drawn in a cabinet); they lie along the
  block's axis their middles spread along most, and there is a gantry in each passage between two cabinets beside each
  other: one for a single gantry, one per passage for a bank drawn as one block (the 6c-1 group test isn't used for
  gantries). A passage is as wide as between the two cabinets' facing sides and as long as they are along it. Its way
  through is the block's other axis, its positive way (`GetInsertAxes`: `FDxfInsert::bMirrored`, new, flips the block's
  Y). PunggolCoast.dxf's blocks have the cabinets at ±X and the way through along +Y, as the station's gantries face.
  Without two cabinets, or no passage between them: the insert's box, through along its Y, less two 0.45 m cabinets
  (`GantryCabinetWidthMetres`) across its X. A passage under 0.5 m (`MinGantryPassageMetres`: a card reader, a ticket machine) isn't a gantry;
  1.2 m or wider (`MinAccessibleGantryWidthMetres`) is an accessible one. Placed at the passage's centre, its scale
  (length, width, the class's own height), with the type's own flow (one-way; the accessible one alternating).
- **Escalators** (`AddEscalator`): each rectangle on an Escalators layer no object-making insert drew, and each insert on
  such a layer that isn't a group of things (its box along its longer side), is an escalator's outline with a 1 m landing
  at each end (`EscalatorLandingMetres`, the actor's `LandingLength`); one shorter than 2.5 m isn't one. **Lanes**: one
  while two lanes don't fit (`GetObjectKind`: narrower than `UCrowdZoneSubsystem::MinWidthFor(2)`, 1.71 m by default),
  else two: a two-lane escalator is widened to fit its lanes (`KeepMinWidth`), past what's drawn.
  - **Which way it runs** (`AssignEscalatorDirections`, the builder's last step): texts (any layer) whose words include
    UP, DN or DOWN (not both) within 2 m of an outline (`EscalatorTextReachMetres`), one per escalator and each for one
    escalator only, paired as near as can be in all (`SiteImport::MatchByLeastCost`, `Matching.h`: the Hungarian method,
    as many pairs as can be, then the least distance; over 300 of either, each escalator its nearest).
    PunggolCoast.dxf labels each escalator 0.4 m to its right, which is 4 – 9 cm from the next one's edge:
    nearest-text-wins gave 3 of 8 the other's way. DN / DOWN: `bRunsDown` (and `bRunsDownFromText`); none: up.
  - The parser now keeps each text's layer (`FDxfText::Layer`, a name) and way (`RotationDegrees`: TEXT's 50, MTEXT's 50
    or its 11 / 21 direction), for 6d's labels.
- **Which end is the top** (`SiteImport::ResolveEscalators`, `Escalators.h`): only once every floor is built
  (`BuildFloors`), as an escalator drawn on one floor's plan often ends at another floor's slab (Punggol's platform
  escalators at the concourse's 6 m landings, drawn on the concourse plan). The surfaces at a point are every slab (any
  floor's, world, its footprint grown 25 cm) holding it, and the level's floor at 0 m (not for a floor below 0 m). They're
  looked at in the middle of each end's landing, and on the run 0.5 m past it (`EscalatorRunSampleMetres`). F is the
  escalator's floor's height. `SettleByEnds`:
  - Up: one end's landing meets a surface more than 0.5 m above F (`MinEscalatorRiseMetres`); or both do, and only one is
    that floor's edge (the run beside it doesn't meet it: the opening; the upper floor often runs over the foot too). That
    end is its top, rise up to the lowest such surface.
  - Down, drawn on the upper plan: on a raised floor, no end higher, one end meets its own floor's slab (at F) and the
    other doesn't (the well): it goes down to the highest surface below F at the other end (its foot there).
  - Left out (`LeaveOutDuplicates`): of two escalators on different floors whose outlines overlap by more than half the
    smaller's (`EscalatorCopyOverlap`; far-apart pairs skipped before clipping), the higher floor's when it's the same
    flight (`IsSameFlight`: its ends told nothing, or it has the same foot and top): a flight going on up from that floor
    (0 → 6 m under 6 → 12 m) stays. Of two on the same floor, the smaller (a step band drawn inside the outline). The
    escalator kept takes a copy's UP / DN label if it had none. Counted in `FEscalatorResolveCounts` (`CopiesLeftOut`,
    `InnerOutlinesLeftOut`).
  - The rest: `bDirectionUnknown` (`DirectionGuesses`), up from its first end (both ends higher: to the lower), to the
    next floor above F, or by `FDxfSettings::TopFloorEscalatorRise` (4.5 m, step 2, shown when a layer has the role) on the
    top floor or with no floors marked. Labelled "direction?" in the picker and said in the preview and Generate's message.
  - The outline becomes the escalator's: its X from foot to top, `BottomCentre.Z` the foot's height, `Size.Z` the rise.
    Placed (`GetEscalatorPlacement`) at the end of its foot landing inside the outline, scale (run = length − 2 m, width,
    rise).
- **Placing** (`PlaceGenerated`): actors take their own scale (`ULayoutEditorSystem::SpawnObjectScaled`, new: `SpawnObject`
  ignores the size for actor classes; both share `MakeStandingActorTransform`; a Z of 0 keeps the class's own height). Before
  BeginPlay an escalator is set running down and every one flagged generated, so its lanes are built once at its size and
  `RecordPlaced`'s photo (redo, replay, Clear) has it.
- **Preview**: gantries cyan, escalators yellow, as outlines with an arrow for the way (through, up) in the picker and on
  the floor (corners from `FWallBox::GetFootprintCorners`: 0 and 3 the back edge); counted ("12 gantries, 8 escalators").
  An escalator's outline is drawn at its foot's height.
- **Layout version 15** (new role names, as 6c-1's 14). `TopFloorEscalatorRise` is saved in the settings.
- `CrowdCrush.SiteImport.Contracts` checks SiteImport's copies of CrowdSim's sizes (landing length, cabinet width) agree.
- Reviewed (two reviewers, 2026-11-26; all agreed findings fixed). Checked headless on PunggolCoast.dxf (2026-11-26,
  before and after the review's fixes; drawing's own (0, 0), Concourse 6 m shift −40, SECTION A-A's levels
  0 / 3 / 6 / 11 / 16 m): all 12 gantries (8 + 4 accessible) at the station's places and yaws (within 1 cm), sizes 1.5 ×
  1.0 / 1.5 m; all 8 escalators at their feet (within 1 cm), yaws, runs (8.5, 8.8, 17.84 m), widths and up / down as
  `StationLayouts/PunggolCoast.json`'s; rises 6 / 5 / 10 m (the station's hand-placed 5.98 / 4.99 / 9.78); no copies, no
  guesses.

## Labels (Phase 6d)

A drawing's labels become the layout editor's **Spawner** and **Waypoint** objects, placed with the rest by Generate.

- **Role** **Labels** (appended to `EDxfLayerRole`; **layout version 16**, as 6c-1's 14). Guessed (`FindLabelLayerFlags`)
  for a layer with LABEL, WAYPOINT or SPAWN in its name, or with a `SPAWN <name>` text on it and at most 10 lines per
  text (`MaxLabelLayerLinesPerText`: a drawing with everything on layer 0 doesn't lose its walls to one label). Not ANNO or
  TEXT alone: a real drawing's notes and room names would all become waypoints. PunggolCoast.dxf's `A-ANNO` is guessed.
- **Text-only layers** are listed now: the parser adds each model-space text's layer to `FDxfDrawing::Layers` (after the
  layers with lines) and counts `FDxfLayer::NumTexts`, so a labels layer with no lines can get its role in step 2
  ("28 texts"). `GuessWallLayers` takes only layers with lines (a text-only `A-WALL-IDEN` of wall tags isn't the walls).
- **Which texts** (`SiteImport::BuildLabelPointsFromDxf`, per floor with the floor's settings copy, `Labels.cpp`): every text
  on a Labels layer on the floor (`FindFloorAt` of its insertion point; no areas: in the keep area), except the UP / DN
  texts that gave an escalator its way (`FDxfObjectsResult::DirectionTextIndices`, every floor's), and a view's title: a
  waypoint with no mark whose text is the name of an area whose box holds it (`TitlesLeftOut`, said in the preview and
  Generate: "1 text left out as views' titles"; such texts only get the marks the other labels leave, so a title doesn't
  take a label's cross, and a waypoint so named on its own cross stays). Since that depends on the areas'
  names, renaming an area rebuilds the preview when a layer has the Labels role (`DependsOnAreaNames` in `GetBuildKey`).
  `SiteImport::ParseLabelText`: words joined by single spaces (line breaks too); `SPAWN` (or `SPAWN:`) as the first word,
  case ignored, is a spawner named by the rest, `SPAWN` alone one with the first free automatic name; any other text a
  waypoint named by it. More than `MaxLabelPointsPerFloor` (2000) on a floor, or `USiteImportSubsystem::MaxLabelPoints`
  (5000) in all, refuses the Generate, saying which.
- **Where each stands**: on the Labels layers, rectangles bigger than `MaxLabelMarkMetres` (1 m) are spawn areas
  (`SiteImport::GetRectangleBox`, as a slab's rectangle); crosses (two lines at most 1 m long, at least 60° apart, crossing
  in the middle half of both: `FindCrosses`) and closed shapes at most 1 m across (a circle) are marks. Distances are from
  the text's box (its height high, 0.6 of it a letter, up and along its way from its insertion point, as a TEXT's
  lower-left corner: an MTEXT's insertion point follows its attachment and a justified TEXT's its alignment, neither read,
  so their boxes are a little off) and at most `LabelReachMetres` (2 m). Spawners take rectangles first, then every label
  still without a place a mark; each rectangle and mark is one label's, paired at the least distance in all
  (`MatchByLeastCostInGroups`: on each group of labels and places within reach of each other, so the tables stay small; a
  label is often nearer its neighbour's mark). A spawner on a rectangle stands at its middle, its yaw and spawn area
  (length along the longer side, width) from it, each at most `MaxSpawnAreaMetres` (50 m, `ASpawnerWaypoint::MaxSpawnAreaSize`;
  `Contracts` checks; a longer one is cut, `bSpawnAreaCut`, and the preview and Generate say so); without one, on its
  mark, else at its text's insertion point (the spawner type's own area).
- **Height** (`USiteImportSubsystem::BuildDrawingLabelPoints`, after every floor's slabs and objects): moved to its floor
  (shift), standing on the top of that floor's slab under it (`SiteImport::GetStandingHeight`: 5 cm round its edge counts)
  nearest the floor's height, else the floor's height: PunggolCoast's `ExitDD` on the 11 m exit landing drawn on the 6 m
  concourse plan.
- **Names** two or more labels of one kind share are said in the preview (`FindDuplicateLabelNames`, case ignored as the
  waypoint subsystem finds names); all but the first placed get the first free `<Class>_<n>`. A name a hand-placed object of that kind has
  already: the generated one gets another, and Generate's message names it ("Taken (now waypointbp_C_1)").
- **Placing** (`PlaceLabelPoints`, from `PlaceGenerated` after the objects, same undo step): `ULayoutEditorSystem::SpawnObject` (now with a
  BeforeBeginPlay, as `SpawnObjectAt`'s) of the Spawner / Waypoint type, the name set before BeginPlay (as loading does),
  a spawner's spawn length and width from its rectangle, flagged generated. Spawners come with no steps: the message says
  how many have no step walking to a waypoint.
- **Generate again keeps what users gave them** (user's choice 2026-11-26): before the old generated objects go, each
  generated spawner's and waypoint's `FLayoutObjectState` is read (`Refresh`), by kind and registered name; the new one of
  that kind and name gets it back before BeginPlay (`ApplyBeforeBeginPlay`: steps, personality, batch, delay, sets, arrival
  area), then the drawing's place and spawn area. The message counts them ("2 spawners and waypoints kept the steps and
  settings ..."). Saved layouts keep them as ordinary objects (flagged generated), so this works after reopening too.
  Matched by the registered name, so an unnamed `SPAWN` spawner, the second of two of one name, one renamed for a taken
  name and one whose label is gone get nothing back: Generate says how many with steps or sets lost theirs
  (`SettingsLost`; Ctrl+Z brings them back).
- **Undo** of a Generate that replaced spawners and waypoints re-makes the old ones while the new ones of those names are
  still there: `ULayoutUndoRedoSystem::ApplyStep` now applies a step's deletes before the rest (as a replay seek does), so
  each takes back its own name (found in the review; before 6d generated objects had no names).
- **Preview**: spawners' spawn areas magenta, waypoints a 0.5 m violet square (`PreviewLabelPointSquareMetres`), in the
  picker (named once zoomed in) and on the floor (`GetPreviewLabelPoints`, `GetPreviewLabelPointCorners`,
  `GetPreviewLabelPointOverviewCorners`); counted ("7 spawners, 28 waypoints").
- Reviewed (two reviewers, 2026-11-26; all agreed findings fixed).
- Tried in the game 2026-11-27 (`-game -LayoutAgent` on the empty level, PunggolCoast.dxf set up as in the headless check, driven
  through the layout agent with a throwaway import tool): 113 objects placed, all 35 spawners and waypoints named and placed
  as the team's; steps, batches and a set given; the crowd walked from the generated spawners up the generated escalators
  (agents on the 6 and 11 m levels); Generate again kept all 35 (the 4 spawners left without steps said so); Ctrl+Z gave
  the old ones back under their own names, Ctrl+Y the same; saved as a station (version 16, the `.dxf` in `_Reference`,
  steps and sets in the file), reopened intact, Generate after reopening kept them, the crowd walked again. The panel
  itself (step 2's Labels role, the picker's outlines) not yet clicked through by hand.
- No sets from the drawing (user's choice 2026-11-26: added in the layout editor, kept on a re-Generate).
- Checked headless on PunggolCoast.dxf (2026-11-26, drawing's own (0, 0), Concourse 6 m shift −40, SECTION A-A's levels):
  all 7 spawners and 28 waypoints at `StationLayouts/PunggolCoast.json`'s places (0.00 cm), names, spawn areas (39 × 1,
  40 × 1, 3 × 2 m) and heights (0, 11, 16 m); the ESC texts, titles, note and gate lines on `A-ANNO` made nothing.

## Layer highlight (UI-2)

Layer names rarely say what's on them (`0`, `A-EQPM-FARE`, `DEFPOINTS`), so step 2 shows where a layer is: hovering its
row (or keeping its role combo open) highlights it, and step 3's *Leave out blocks* does the same for a block (where the
doors or furniture it would leave out are).

- **Tooltip**: the whole overview picture (`GetOverviewTexture`, fitted), every other line faded, the layer's lines in
  magenta, its inserts' boxes, a small square at each of its texts (a Labels layer may have only texts), the box round
  them all with a ring when it is too small to see, and the layer's counts under it (a block's: also the list's help on
  dynamic and nested blocks). Shown the same frame the row is hovered; not while the role combo is open (the picker
  still highlights).
- **Step 1's picker**, when it's open too: the same, at its own zoom, over the preview and under the areas. Steps 2 and 3
  are drawn after step 1, so the picker shows the row hovered last frame (`FDrawingHighlightState`: each frame starts
  with `ShowHovered`, which also clears it when no row was hovered). A row is hovered across the list's width and down
  to the next row, so moving between rows never drops it, and also while its checkbox is held.
- What matches: `FDxfHighlight` (`DxfSource.h`), a layer or a block: a line on the layer it ended up on (a block's
  layer-0 lines are on its insert's layer) or drawn by the block (`FDxfSegment::Block`, nested blocks too), and an
  insert placed on the layer or of the block, **whatever layers its lines are on** (the inserts the object roles use:
  a gantry block placed on `A-EQPM-FARE` and drawn on `A-EQPM-CAB` shows under `A-EQPM-FARE`, as its box). A layer's
  texts are matched by name, case ignored. `SiteImport::FindHighlightParts` gives them all and the box
  (`FDxfHighlightParts`), worked out once when the highlighted row changes.
- A layer with more than 100 000 lines (or inserts, or texts) has them left out of the picker, and with more than 5 000
  out of the tooltip: the box round them still shows where it is (a whole plan on one layer). Lines wholly off the
  canvas are skipped.
- Painted by `PaintHighlight` (`ImGuiSiteImport.cpp`), the tooltip by `DrawHighlightTooltip`. Pictures (PNG/JPG) have no
  layers. Nothing is saved. Test: `CrowdCrush.SiteImport.Dxf.Highlight`.
- Tried in the game (`-game`, real mouse) 2026-11-27 on PunggolCoast.dxf: A-WALL's walls on both plans, A-ANNO's 47 texts and
  crosses, A-COLS's 13 column blocks, no blink between rows, the role combo open (no tooltip, the picker still highlighted),
  GANTRY_1500x1000's 8 gantries with the blocks help under them; nothing in the log.

## Linking floors (Phase 5b)

What 6c-2 left between floors, both done in `BuildFloors` once every floor is built and its escalators settled
(`ResolveEscalators`), before spawners and waypoints are stood on the slabs.

**Escalator wells** (`SiteImport::CutEscalatorWells`, `Escalators.h`). A floor's slab used to roof the escalators rising
into it: the one box slab under a floor with no Floors-layer shape always did, and so does a drawn floor outline that
leaves out its opening. The ramp then ran up under a 20 cm slab and lost its navmesh. Now each escalator's **well** is cut
out of every slab over it, box slabs and drawn ones alike:
- The well is its run: its outline less both 1 m landings and `EscalatorSlabReachMetres` (0.25 m) more at each end (a
  landing's slab drawn a few cm over the run, as PunggolCoast's 16 m landing is, isn't cut). It is 0.1 m wider each side
  (`EscalatorWellSideMetres`: its side walls). So it's the same whichever end is the top (right for "direction?" guesses
  too), and the top landing stays laid over the floor's edge, where the navmesh joins.
- It cuts each slab whose top is more than 0.5 m above the escalator's foot and at most 2.5 m above its top
  (`EscalatorHeadroomMetres`): the floor it rises to and anything just over it, not the floor at its foot or the floors
  far above.
- A slab is cut in its own frame. A well turned so little from it that its bounds there are at most 0.15 m wider each
  side (`MaxWellOvercutMetres`: up to about 2° for an 8 m run; drawings' escalators are often a degree off) is cut as
  those bounds, leaving up to four bands round them, so the slab's edges stay as drawn. One turned further is cut as the
  0.2 m cells round it that aren't in it (`TurnedWellCellMetres`; its edge comes out stepped); one whose bounds only
  touch a slab's corner, no cell in it, doesn't cut it. Pieces under 0.15 m across are dropped (`MinWellPieceMetres`:
  slivers between wells side by side, or where a well ends).
- The pieces are ordinary generated Floor objects (their floor's, at its height): placed, undone, saved and replaced by
  the next Generate like any slab. The preview shows them (a landing's height label once, not on every piece), the
  floor's line counts them, and the message says how many escalators' wells were cut. More than 500 slabs per floor in
  all is refused.

**Landings that just miss** (`ResolveEscalators`). An escalator's top is the end whose landing meets a higher floor's
slab, within 0.25 m. A floor whose typed shift is a little off is missed, and the escalator becomes a "direction?" guess.
When the first look settles nothing, and the escalator isn't left out as a copy (copies are told by the first look, as
drawn), each end's landing is looked at again along the escalator outwards, up to 1.5 m past the landing's middle
(`EscalatorLandingProbeMetres`; with the 0.25 m reach a floor up to 1.75 m from the middle, 1.25 m past the escalator's
end, is found). Only along it, so a floor beside the run (round its well) doesn't count. The same rules then settle it,
and if the floor that settled it is more than 0.25 m from the landing's middle, that distance is
`FDxfObject::SettledGapMetres`: how far the floor's edge is from the landing's middle, not how far the shift is off (on
PunggolCoast a concourse moved 0.6 m gives 0.35 m). The picker labels the escalator "0.35 m off", and the message names
the floor (when every such escalator misses the same one) and the largest gap, and says to check their direction (both
ends are looked at, so a floor near the foot could be taken for the top) and the floors' shifts. The escalator is **not
moved**: the floor's walls are off by as much, and the shift is what to fix (by clicks since 5c).

Checked headless on PunggolCoast.dxf (2026-11-27): as drawn, the same 7 slabs and 8 escalators as before, no wells cut.
With the concourse moved 0.6 m along its escalators, the two platform escalators whose landings miss it are settled (not
guessed) and reported 0.35 / 0.34 m off. Moved 0.6 m the other way, the concourse landing slab lies over the other two's
runs and is cut back to them. With A-FLOR ignored (a box slab under the concourse's walls), the four concourse escalators'
wells are cut out of it. Tried in the game 2026-11-27 (`-game`, driven by the layout agent with a throwaway import tool): a 30 x 10 m platform with an
escalator under a concourse with no floor drawn (box slab, 6 m): the slab in four bands round the well, the layout
validates, agents spawned on the platform ride up through the well to a waypoint on the concourse. PunggolCoast with the
concourse 0.6 m off: the two escalators labelled 0.35 / 0.34 m off, agents sent from the platform to the 16 m exit go up
them (a queue on one at 2.6 m), across the concourse and up the next escalator. The panel itself not clicked through.
Tests: `CrowdCrush.SiteImport.EscalatorWells`, `CrowdCrush.SiteImport.EscalatorWellsPlaced`,
`CrowdCrush.SiteImport.Escalators` (gaps, a copy left out before the second look).

## Floors aligned by clicks (Phase 5c)

Plans drawn side by side need each floor's **Shift right, up** (5a). Typing it means knowing or measuring how far apart
they're drawn, and a shift a little off shows later as escalator landings that "just miss" (5b). Now the user clicks a
point on one plan and the same point on another (a column, a wall corner, a structural grid line's crossing), and the
first floor's shift is set so the two land on each other.
- **Starting**: step 1's toolbar **Align floors** (the first click's floor is the one moved), or the crosshair button in a
  Top row's Shift cell (that floor; the first click must be on it). Both need two Top views; starting stops level picking,
  and *Pick levels* stops aligning (`EAreaPickerMode`: Areas / Levels / Alignment, one at a time). The button, Esc, the
  floor removed or made a side view, Continue or closing the panel stops it.
- **Clicks** (`HandleAlignClicks`; the wheel zooms and a right or middle drag pans as ever, a left drag is no click): the
  first on a floor's box gives the point to move; the
  second, on another floor's box, the same point there, and `USiteImportSubsystem::AlignFloor` sets the shift: **shift =
  the other floor's shift + (its point − this point)** in plan metres (`SiteImport::GetAlignedShift`; a drawing's units,
  or a picture's fractions with its Y down: `USiteImportSubsystem::GetPlanMetresPerSourceUnit`). Refused, changing nothing and saying why: both
  on one floor, a side view, a point outside its floor's box, a shift past ±2000 m. The message says the new shift and the
  old one. Set once, like typing it: nothing new is saved and no layout version bump (changing the units afterwards leaves
  it, as a typed shift).
- **Snapping** (drawings): within 8 px of the mouse, the nearest of the floor's line ends, the middles of closed shapes at
  most 2 m across (columns, `MaxSnapShapeMetres`) and the crossings of the lines passing near the mouse (grid lines, at
  the 64 nearest, `MaxSnapCrossingSegments`) (`SiteImport::SnapToAlignmentPoint`; an orange ring shows it). Every layer
  counts, as on the overview picture. The points are found once per floor box (`GetAlignmentGeometry`, kept per area in a
  fixed array of `MaxImportAreas`, cleared with the floorplan: the mouse goes between two plans). No point that near, or a picture: the click is used as it is (the tooltip says so).
  Zoom in first: zoomed out, 8 px can be a metre or more, and the nearest point may be another (in the game, a box edge
  0.9 m from a grid crossing gave −40.90 instead of −40).
- **The ghost**: after the first click the moved floor's lines are drawn faintly (cyan, "<floor> lands here") offset so
  its point sits on the point under the mouse: the plan slides over the other one, and a wrong match shows at once.
  Afterwards, while a floor is selected, its ghost is drawn where it lands on the floor it was last aligned to (else the
  main floor), unless it's drawn there already (`GetFloorOffsetOntoPlan`, `SiteImport::GetShiftOffsetInSourceUnits`). A
  drawing's ghost is its lines (only its box past 20 000 lines, `MaxGhostLines`: the selected floor's is drawn every frame);
  a picture's is its part of the picture, lightly tinted (its paper is white too).
- Only a shift: plans drawn at another scale or turned aren't matched by it (the ghost shows it).

Checked headless on PunggolCoast.dxf with a structural grid added on both plans (`S-GRID` lines at the same true places,
the concourse's 40 m right; the drawing itself has nothing drawn on both plans, made from a layout as it is): clicks 5 cm
off the grid crossing at (8, 40) m snap to it on each plan, and the concourse's shift is −40.00, 0.00; the build is the
same as with −40 typed (17 walls, 7 slabs, 54 objects, 35 spawners and waypoints; walls within 1 cm). Tried in the game 2026-11-27 (`-game`, real
mouse): Align floors and the row button, the snap ring, the ghost sliding over the platform and landing on its grid
lines, the Shift cell −40.00, 0.00 after zoomed-in clicks, a second click on the same floor refused with its message, Esc.
Reviewed (two reviewers, agreed in one round, all agreed findings fixed: renames, the nearest 64 lines for crossings, the
ghost's own cap and picture tint, picking stopped on Continue and closing, the cache never reallocated).
Tests: `CrowdCrush.SiteImport.FloorAlignment.ShiftMaths`, `.Snap`, `.AlignFloor`, `.Picture`.

## Simple import (UI-3a)

A first-time user doesn't know the four steps. The panel now opens in a **Simple** view (*Simple | All settings* at its
top, for the session: `UImGuiSystem::bSimpleSiteImport`): **open a drawing, check what was found, Make the layout**. The
four steps are unchanged as **All settings**. Agreed with the user 2026-11-27: not one click (a silent wrong guess, a
floor in the wrong place, is worse than a second click); spawners aren't given made-up steps; the four steps stay.
- **Set up by itself** (`USiteImportSubsystem::AutoSetUp`, `SiteImportAutoSetUp.cpp`): run when a drawing is opened in the
  Simple view, by *Start again from the drawing* there, by its *Set up for me* (a drawing opened in All settings, or a
  layout's with no areas: no preview until then, `IsWaitingForSiteImportSetUp`), and by step 1's **Set up for me** in All
  settings (step 1 stays open there). Each asks first when areas are already marked (`RequestSiteImportAutoSetUp`). It
  only calls the setters the panel uses, in order:
  1. *Read as metres* if the units can only be wrong (`ShouldSuggestMetres`)
  2. the drawing re-centred, the areas cleared, and every view `SuggestAreas` finds added (titles as names, most lines
     first)
  3. the floors lined up over the first plan (`LineUpFloors`, [UI-3b](#floors-lined-up-by-themselves-ui-3b)), before the
     levels: the sections are fitted to the floors' shapes where they are
  4. each side view's floor levels found by themselves (`SiteImport::FindSectionFloorLevels`, below) and added at once;
     then every floor is given its level (`LinkFloorsToShapeLevels`), pass after pass until one links nothing: a floor
     whose largest shape meets two free levels waits until another floor takes one of them
  5. the lowest floor is the main floor (of equal ones a floor with a level, then the largest plan: a floor no level was
     found for is at 0 m only for want of one): the floors lined up with it are moved so it has no shift
     (`RebaseFloorShifts`), and its level is the datum at 0 m; every other section is put on the same zero by a Floors
     shape that meets a level of both (`AlignSectionDatums`)
  6. the drawing's own (0, 0) is used when it lies on the main floor (a drawing exported from a layout, as Punggol's);
     otherwise the main floor's walls are centred

  Layer roles and filters stay as guessed or set. Floors drawn beside each other are lined up between the areas and the
  levels ([UI-3b](#floors-lined-up-by-themselves-ui-3b)); one nothing lines up is flagged. `HasAutoSetUpRun` says whether it ran on this floorplan.
- **Floor levels by themselves** (`FindSectionFloorLevels` in `SectionFit.h`): every slab drawn as two lines is tried as a
  level (its top: `SiteImport::FindSlabTopLine`, the rule a click uses through `GetSlabTopY`, followed up through a slab
  drawn on a wall's top, at most `MaxStackedSlabs`), the section is fitted to the plans (`MatchShapesToLevels`, 6b-2),
  and only the levels a Floors shape meets at both ends are kept. So a wall's top or a ceiling line, which meets no
  floor's outline, isn't a level (the reason levels used to be picked by hand). Near candidates (within 1 cm, an
  escalator's foot under a slab's top) merge to the longest line's height. No slab meeting a floor: single lines are
  tried (the longest 32), and the result is flagged to check (`FSectionFloorLevels::bFromSlabs`; a wall's top spanning
  a floor can't be told from it then).
- **What I found** (`GetSetUpFindings`, worked out from the settings every frame, so a reopened layout or a hand change
  shows too): one row per thing, ✓ / ⚠ / ✕, each doubt with a **Fix** button (`ESiteImportFix`: what it's about). The
  rows:
  - the units (a tiny drawing, walls under `MinDrawingSizeMetres`) and the wall layers
  - the floors and heights ("2 floors: PLATFORM LEVEL PLAN 0 m, CONCOURSE LEVEL PLAN 6 m"); one plan alone in a drawing
    is ⚠ (plans and sections drawn touching, or in a sheet's border, come out as one view); a picture with no areas is
    "the whole picture", ✓
  - each section's heights: ⚠ when no shape ties them to the other sections' heights (`FindUnalignedSections`), when the
    fit is uncertain or not found, or when they're still the single-line levels AutoSetUp guessed
    (`SingleLineLevelGuesses`: the side view's box and level Ys, so a level changed by hand, or an area removed before
    it, ends or keeps the doubt rightly; not saved, so a reopened layout's levels count as checked)
  - a floor with no height found (the main floor too, when the other floors' heights are from levels)
  - how each floor was lined up ([UI-3b](#floors-lined-up-by-themselves-ui-3b)), or one drawn beside the main one with no
    shift ("…is drawn beside…: set where it sits over it"; ✓ once shifted)

  **Fix** (`ApplySiteImportFix`) switches to All settings, opens that step once (`FAreaPickerState::PendingOpenStep`,
  by `SiteImportStepIds`), selects the area, and says what to do. For a floor's position it starts *Align floors* on it.
- The Simple view puts first what was found, what it will make and the **Make the layout** button with its message and the
  Next steps under it, and last the drawing with the preview outlines, view-only (`FAreaPickerState::bViewOnly`: zoom and
  pan, no boxes; shorter than step 1's picker), the colour key (`DrawPreviewLegend`, shared with step 4), what it will make (counts, per floor:
  `DrawPreviewFloorList`, shared too), and a big **Make the layout** (`GenerateSiteImportFromPanel`, shared with step 4's
  Generate; off while the timeline shows the past, `IsTimelineShowingPast`). A picture gets one question first, *How big
  is it?* (`DrawPictureScale`).
- **Next steps** (`DrawSiteImportNextSteps`, both views, after a Generate that placed something; reset with another
  floorplan): the generated spawners (`GetGeneratedSpawners`) with no walking step (`HasWalkStep`), with *Show me*, which
  selects the first so its Spawner panel is open, or ⚠ when none were made; *Run the simulation* (off while the
  timeline shows the past: the Simulation bar's Run from Here does that); *Save as a station…*; a note that throughput
  gates are placed by hand.
- Nothing new is saved and there's no layout version bump: the Simple view only fills in the settings All settings has. The panel opens at 85 % of
  the window's height (fitted to the empty panel it stayed too small once a floorplan filled it: found in the game).
  A set-up redraws the drawing on the floor a few times (each setter); fine so far.
- **The panel closes when the level is left** (Back to Menu, opening a project, Load, Back to Map; 2026-11-28): the
  frame a level change is asked for stays on screen while the next level loads (`SImGuiOverlay` paints its last draw
  data), and the panel's pictures (the overview, the floors' ghosts) are `USiteImportSubsystem`'s, freed with the old
  world, so painting them gave an ensure (`CanRenderResourceObject`) and sometimes a crash in `SImGuiOverlay::OnPaint`
  (found 2026-11-28, already at `d00d8e1`). `DrawSiteImportWindow` closes the panel once `UImGuiSystem::IsLevelOpening`
  (the world's `TravelURL` is set), and is drawn **after** the confirm and project popups, so a leave from *Don't save*
  or *Create* is seen the same frame. Keep it after them. Other ImGui pictures owned by a world (report, replay
  snapshots) could do the same; the general fix would be weak texture pointers in the ImGui plugin's draw data.

Checked headless on PunggolCoast.dxf (`CrowdCrush.SiteImport.AutoSetUp.PunggolCoast`): its three views by their titles,
SECTION A-A's five levels 0 / 3 / 6 / 11 / 16 m, PLATFORM LEVEL PLAN the main floor at 0 m, CONCOURSE LEVEL PLAN at 6 m,
the drawing's (0, 0). With the concourse's −40 typed, the same build as set up by hand: 17 walls, 7 slabs, 7 barriers,
13 pillars, 14 boxes, 12 gantries, 8 escalators, 7 spawners, 28 waypoints. Reviewed (two reviewers, agreed in one round;
the agreed findings fixed). Tried in the game 2026-11-28 hands-off (`-game`, synthetic mouse and keys, the layout agent):
File → Import floorplan → Open → PunggolCoast.dxf set itself up (✓ walls, 2 floors 0 / 6 m, heights 0 / 3 / 6 / 11 / 16 m, ⚠
the concourse beside), Fix opened All settings aligning the concourse, the shift −40, 0, the layout made (113 objects, the
same counts), Next steps (6 spawners without steps after one was given steps; Show me selected ExitDD_In). Found and fixed
there: the panel's height and the Simple view's order (both above). Not tried: Start again from the drawing, a picture.

## Floors lined up by themselves (UI-3b)

A plan drawn beside the main one (PunggolCoast.dxf's concourse, 40 m right of true) is put over it by what both plans
show at the same true place. `USiteImportSubsystem::LineUpFloors` (in `SiteImportAutoSetUp.cpp`) does it in AutoSetUp
(after the areas, before the levels: sections are fitted to the floors' shapes where they are) and from step 1's
**Line up floors** button:
- **Structural-grid labels** (`FindGridLabels`, `FindShiftFromGridLabels` in `FloorAlignment.h`): a text or an
  insert's attribute of 1–4 letters or digits (`IsGridLabelText`: A, 12, A1, B') in a **bubble** (the nearest round shape,
  `IsRoundShape`, at most `MaxGridBubbleMetres` (3 m) across, within 1.5 × its radius plus the text's height of the text's
  position: a centred text's position isn't its middle) marks the bubble's middle; a text on a layer named *GRID* with
  no bubble marks its own position (the same offset on every plan cancels). At most `MaxGridLabelsPerPlan` per plan.
  Every same-text pair of the two plans votes an offset.
- **Escalators drawn on both plans** (`FindShiftFromOutlineCopies`), when the labels don't settle it: the floors' escalator
  outlines (`BuildObjectsFromDxf`, before the floors are moved) of the same size (±5 cm) and way (±1°, either end first)
  vote their centres' difference, turned into a shift by `SiteImport::GetShiftForWorldOffset` (`GetFloorOffsetMetres`
  the other way).
- **The vote** (`VoteFloorShift`): each offset scores how many of the floor's items have a vote within 5 cm of it (each
  item once: a grid line labelled at both ends also pairs each end with the other's, and those votes score less). The
  best wins, as the mean of its votes, with how many labels (escalators) agree; another cluster as strong: not settled.
- A floor is lined up only if its plan, so moved, **overlaps** the other's (`DoShiftedPlansOverlap`): stacked floors do,
  so a coincidence (door tags in circles, standard-size escalators of other flights) that puts it beside it is refused.
- Each floor is lined up onto the import area (else the first plan), then onto any floor already lined up (plans sharing
  no label with it chain through another). **Grid labels line up all they can before escalators line up any** (passes:
  labels, and escalators only when a labels pass lines up nothing, one floor at a time), so a weak escalator match never takes a floor its
  labels would place. Floors nothing lines up keep their shift. AutoSetUp then moves the main floor and the floors lined
  up with it so the main one has no shift (`RebaseFloorShifts`; floors nothing lined up stay as drawn, still to be set;
  nothing moves if a shift would pass `MaxFloorShiftMetres`); the line-ups from the main floor back to the first plan
  turn round (each floor on the way then lined up onto the next towards the main one). The sections' fits find their own
  offset, so the levels hold.
- **What I found**: ✓ "CONCOURSE LEVEL PLAN lined up over PLATFORM LEVEL PLAN by 5 grid labels" (or "by 2 escalators drawn
  on both plans"); by one label or one escalator: ⚠ "…only: check where it sits"; Fix → Align floors. Said only while
  the floor's and the floor it was lined up onto's boxes and shifts are still what `LineUpFloors` set (`AutoFloorShifts`,
  not saved): a shift typed or aligned by hand is the user's ("…moved … onto…"). The wording is `DescribeLineUpEvidence`,
  shared with the button's message.
- **Attributes**: the DXF reader now keeps model-space inserts' visible ATTRIBs in `FDxfDrawing::Attributes` (grid
  bubbles are often a block whose letter is an attribute), apart from `Texts`, so titles, labels and layers' text counts
  don't change. A multi-line attribute's embedded MTEXT (after group 101) isn't read.
- `Floorplans/PunggolCoast.dxf` has an `S-GRID` layer (guessed Ignore): lines 1, 2 (x = 0, 8 m) and A, B, C
  (y = −40, 0, 40 m) at the same true places on both plans, 0.8 m bubbles, line 2's upper bubble a `GRID_BUBBLE` insert
  with its label an attribute. Its escalators alone only bounded the shift to −48 … −40 m.
- Not done (a later phase if wanted): a rough guess from where the lower floor's escalators land on the floor above, for
  drawings with neither a grid nor escalators drawn twice. Texts inside block definitions (a bubble block with a fixed
  letter, one block per letter) aren't read.

Checked headless (`CrowdCrush.SiteImport.AutoSetUp.PunggolCoast`): set up by itself, the concourse lined up at
(−40, 0) by its 5 grid labels, every finding ✓, the same build as by hand. Reviewed (two reviewers, agreed in one round:
the rebase moved floors nothing lined up, escalators could beat labels, no overlap check, a line-up kept after its
reference was moved; all fixed). Tried in the game 2026-11-28 hands-off (`-game`, real mouse, the layout agent): opened in the
Simple view, every finding ✓ with "…lined up over PLATFORM LEVEL PLAN by 5 grid labels", Make the layout placed every concourse
object within 1 mm of PunggolCoast.json; in All settings a shift typed wrong (−10) and *Line up floors* gave −40 again. Found
there: step 1's toolbar ran past the panel's edge, so the floor buttons (Align floors, Line up floors, Whole floorplan) are on a
row of their own (*Floors:*). The first row still runs past it at the default width (Pick levels: pre-existing).

## Stairs (6c-3)

The team builds stairs as **Boxes tipped up their run** (PunggolCoast's three: 10 cm thick, 6.4 m long, 30°, two from the
platform up to the 3 m landing, one from it up to the concourse at 6 m). A drawing gives only their outlines, so before
6c-3 they came in from a Boxes layer as flat 1 m boxes standing where the stairs should be: the landing they lead to
couldn't be reached (agents step up 35 cm at most). Found by the user on PunggolCoast.dxf (2026-11-27).
- **Layer role Stairs** (`EDxfLayerRole::Stairs`, at the end; **layout version 17**: an older build can't read the role's
  name). Guessed (`IsStairName`) for STAIR in a layer's name, or RAMP / RAMPS / STRS as a part of it (`A-STAIR`,
  `A-FLOR-STRS`, `RAMP`; not TRAMPOLINE), before equipment and escalators (`A-EQPM-STAIR`, `A-STAIR-ESC` an escape stair),
  never with WALL in it (`A-WALL-STAIR`, a stair core's walls, stays Walls); also a layer drawn by blocks so named.
- **Built** from its rectangles and its inserts (a flight's outline; `FObjectBuilder::AddStair`): at least
  `MinStairRunMetres` (1 m) along its longer side and `MinStairWidthMetres` (0.6 m) along its shorter, so a tread isn't
  one. Its X along its longer side, at its floor's height.
- **Settled once every floor is built** (`SiteImport::ResolveStairs`, `Stairs.h`, after `ResolveEscalators`):
  - Left out first: an outline mostly inside a larger stair's on its floor, or one at the same height (more than
    `StairCopyOverlap` of it: treads or a landing drawn inside a flight).
  - At each end of its run the surfaces are its floor's height and 0 m (not under a basement floor), which it stands on,
    and the slabs (any floor's) whose footprint grown by `StairSlabReachMetres` (0.25 m) holds the end.
  - Its **top** is an end where a slab meets it but not its run `StairRunSampleMetres` (0.5 m) in from that end: the
    landing or floor it arrives at (one it stands on, or one passing over it, meets its run too). Its **foot** is the
    highest surface at the other end at least `MinStairRiseMetres` below. Never steeper than `MaxStairPitchDegrees` (40°:
    the floor above's void edge over a flight to a landing isn't its top). The highest top of both ends wins.
  - Neither end settles it along its longer side: tried along its shorter (a flight wider than its run), turned a quarter.
  - A surface higher than its top covering its foot end and run (an upper floor drawn without the stair's opening): kept
    as settled but `bDirectionUnknown` ("direction?", counted `DirectionUncertain`): it may run the other way.
  - Nothing settles it: laid flat at its floor's height (`LeftFlat`, "direction?").
  - Then left out: the same flight drawn on two floors' plans (outlines overlapping so, the same foot and top, or the
    upper one laid flat): the upper plan's (`CopiesLeftOut`). A flight going on up from there stays.
  - All counted and said in the Generate message (`DescribeSettlingNotes`, which also has the escalators' notes).
- **Placed** as a Box (`ESiteImportObjectKind::Stair`, type name `Box`) at once where it goes (`SpawnObjectAt`, as loading
  does): `SiteImport::GetStairPlacement` gives its middle, its size (along its slope, its width, `StairSlabThicknessMetres`
  0.1 m) and its pitch, so its top face runs from the foot to the top; flagged generated before BeginPlay (one whose
  middle is over 35 cm up doesn't fill the navmesh under it, so the floor under a high flight keeps its navmesh). Undo,
  copy, replay and saving keep its transform like any Box's.
- Preview: brown, a settled stair outlined with its way up (an arrow, `ShowsWay`), counted ("3 stairs").
- Limits: stairs need the floors where they are (a flight up to a floor drawn beside the main one, no shift yet, finds
  nothing at its top and is laid flat). No wells are cut for stairs. A stair drawn only as tread lines (no outline, no
  closed tread wider than 0.6 m) isn't read: draw or keep its outline on the Stairs layer.

Checked headless on PunggolCoast.dxf (`CrowdCrush.SiteImport.AutoSetUp.PunggolCoast`; the three outlines moved from
`A-EQPM` to a new `A-STAIR` layer on 2026-11-27): 11 boxes and 3 stairs, 0 → 3 m twice and 3 → 6 m (the concourse's −40 m
shift typed), Generate placing each as a tipped Box where its slab goes. Seen in the game 2026-11-27 by the user: the
three slopes there after Make the layout. Tried 2026-11-28 hands-off (`-game`, layout agent): a platform spawner sent to a
waypoint on the 3 m landing and a landing spawner to one on the concourse above the stairs: validated, and in 120 s agents
walked up both flights (on the landing at 3.0–3.2 m, one part-way up a platform flight at 2.55 m, on the concourse past the
upper flight's top). Reviewed (two reviewers, agreed in one
round, then a short check round; all agreed findings fixed). A flight settled only across its outline isn't flagged (a
narrow flight's sides could meet a slab edge alongside it; the 40° cap rules out most).

## The picture on the floor (`AFloorplanUnderlay`)

- A quad (`UProceduralMeshComponent`) 2 cm above Z = 0, the size of the plan at the current scale, so it lines up with the walls. UV (0, 0),
  the picture's top-left, is at +X, −Y.
- Material: the engine's `/Engine/EngineMaterials/Widget3DPassThrough_Translucent` (unlit, translucent, two-sided; texture parameter
  `SlateUI`, opacity from `TintColorAndOpacity`.A), loaded with `ConstructorHelpers` like the layout editor's engine shapes. A dynamic
  instance shows a transient sRGB texture of the picture (grey in RGB), shrunk to at most 4096 px by averaging.
  **Not yet checked that it's cooked into the `.exe`.**
- No collision, doesn't affect the navmesh, not a layout object (not selectable, not in the Objects list or `GetLayoutBounds`).
- The panel: *Show on the floor*, *Opacity*, *Remove* (forgets the picture; the walls stay). The panel edits a copy of the settings and
  hands it back with `SetSettings` when it changed, which resizes the picture; *Measure* is off while the picture is hidden.

## Scale

*Metres per pixel* = a known length in metres / its length in pixels on the picture. **Measure on the picture**: click both ends of
something whose length you know (a platform, a gantry line) on the picture, type that length, **Set scale**.
- The clicks hit the picture's plane, not the walls (`GetFloorPointUnderMouse`); a line follows the mouse until the second click
  (`DrawScaleMeasurement`, ImGui's background draw list via `ProjectToImGui`). Esc or closing the panel stops.
- `GetPixelsBetween` turns the points into pixels at the scale they were clicked at; `SetScaleFromMeasurement` sets it (refused outside
  0.0005–10 m per pixel). The picture resizes at once; generate again for the walls.
- `BP_CCPawn` also handles left-clicks: a click on a wall while measuring may also move the gizmo to it (open item 3 in CLAUDE.md).

## Saved with the layout

- `FLayoutSaveFile::Floorplan` (`FLayoutSaveFloorplan`): the picture's file name, the `FFloorplanSettings` (a `USTRUCT`, stored as it is;
  `Sanitize()` clamps it on use), opacity and shown,
  and on each object `bFromFloorplan` for walls the importer made. No version bump: older builds ignore both.
- The file work is all in `FLayoutSaveLoad` (`WriteFloorplan`, `CleanReferenceDirectory`, `ReadFloorplan`); the subsystem
  only gives and takes the floorplan, its file, the settings and the generated walls.
- The picture goes in **`<name>_Reference/`** next to the `.json` (`FLayoutSaveLoad::GetReferenceDirectoryForFile`), like `_Models`:
  copied from the file it was opened from (colours, full resolution), kept as it is when it already is that layout's copy, or written as
  `Floorplan.png` when it was made in memory. Only once the layout file is written are other files there deleted (a layout saved
  without a picture deletes the folder), so a failed save leaves the old file and its picture together.
  Not copying the picture doesn't stop the save, but the message is red. A floorplan file over 20 MB gets a warning, and over 100 MB
  a stronger one: `StationLayouts` is in git (GitHub warns at 50 MB, refuses 100 MB, so a team station couldn't be pushed). The advice:
  a smaller PNG of the plan; for a drawing, purge unused layers and blocks, or save only the floor's plan.
- Loading replaces the picture and settings with the layout's (always the settings; a layout without a picture takes it away) and counts its
  `bFromFloorplan` walls as generated, so generating again after reopening a station replaces them. A missing picture is said in the
  load message; one that's there but can't be read (damaged, over 100 MP) is said too and kept: its file stays the source
  (`KeepUnreadableFloorplan`), so saving doesn't drop the station's only copy. *Remove* (`ClearFloorplan`) forgets it. The walls
  load anyway. Only files inside the layout's own `_Reference` folder are read.
- **A drawing** is saved as its `.dxf`, copied into `_Reference` the same way (never as the picture made of it), with its
  `FDxfSettings` (wall layers, units, origin, ...) in `Floorplan.Drawing`. A drawing whose file was moved or deleted since it was
  opened fails the save with a red message ("its file ... is gone"), rather than saving the station without it. Loading reads the
  `.dxf` again with the saved settings. A `.dxf` that can't be read is kept like an unreadable picture (the panel then shows no
  picture settings for it). No version bump: an older build can't read the `.dxf` and keeps it, but drops `Floorplan.Drawing` when it
  re-saves; this build then guesses the wall layers again and fixes a new origin (the walls may need generating again).
- Team stations ship `StationLayouts/<name>_Reference/` in the `.exe` (the existing `RuntimeDependencies` covers `StationLayouts/...`).
  **Revert to team layout** deletes the user copy's `_Reference` too.

## Known limits

- Floorplan pictures are approximate. Dimension lines, furniture, hatching and door swings can make stray walls or close a doorway.
  Fix them with the gizmo or delete them; or draw a keep area, set *Ignore lines thinner than*, raise *Ignore marks* / lower
  *Close gaps* and generate again. Furniture and hatching as thick as the walls can't be told from walls on a picture.
- One wall angle per plan: a plan with walls in two directions that aren't at right angles gets straight walls in one and staircases in the other.
- Levels are found by themselves only on drawings, and only where a Floors shape meets them (UI-3a: a section with
  no Floors layer on the plans gets none; single lines are flagged, as a wall's top spanning a floor is taken too);
  else picked by hand. A picture's floors' heights are typed. A line 0.6 m above a slab's top with the same span (a
  balustrade drawn as a line) would be
  taken for its top: pick the other line, or type the height.
- Landings get their own heights only from a section (6b-2): without a side view with levels, a floor's slabs are all at
  its height. **Walls** on a raised landing stay at their floor's height (none on Punggol's).
  The fit needs a landing's span in the plan to match its line in the section (±0.3 m at each end): a section at another
  scale than the plans, or not along a plan's axis, isn't matched (choose the levels' heights by hand). A station
  symmetric along the section may be fitted mirrored, which gives the same heights (the panel still calls the fit
  uncertain: the two directions tie). The fit is by where the shapes are, so a floor's shift off by more than 0.3 m
  along the section loses its shapes' levels, and can change the other floors' too: on PunggolCoast, moving the
  concourse 0.6 m along the section also puts the platform's 3 m landing at 0 m. Shifts are typed or set by clicks (5c). Suggested areas are only suggestions: plans drawn touching each other come out as one. Paper-space
  layouts (viewports) are still skipped.
- A picture with several top areas still shows the whole picture for the main floor (the other floors get their parts).
- Generating is synchronous: a very large picture freezes the app for a moment (the log has the time).
- Ctrl+Z after Generate brings the old walls back but not the panel's settings or preview.
- **Hand-placed** Floor, Wall, Box and Pillar objects above the floor still clear the navmesh under them (their type fills
  collision underneath): on PunggolCoast the 3 m Floor over the platform's middle blocks it there, and the escalator
  landings clear the platform under them. Only generated objects stop it (see Floors). A generated wall or slab moved up
  or down with the gizmo keeps its setting until it's re-made (undo, a seek, reloading). A rule for every object is for the
  team to decide (it would change existing layouts' navmesh).
- A floor drawn more than 2 km from the drawing's origin is refused before its shift is applied, even if the shift brings
  it back (choose the area's origin instead).
- Objects (6c-1) get default heights (a drawing has none): edit them after Generate (Punggol's boxes are 0.1 – 5.8 m, its
  platform screen doors 2.2 m). They stand on their floor's height, not on a landing at another height. A ramp drawn as
  a box comes in flat, its footprint long: give its layer the Stairs role (6c-3). A square column is a Box, not a Pillar. An insert on a Boxes or Pillars layer
  with one shape is one object round everything its block draws (a column block with a grid line or tag beside it, not a
  closed shape, comes in too large); a block of separate shapes is split into them, so a column grid's bubbles (circles)
  on a Pillars layer become pillars too. Partitions on layers not named as barriers (glass, `A-GLAZ`) still need the
  Barriers role by hand, or come in as full-height walls.
- Gantries and escalators (6c-2): a gantry's way through is its block's axis, not read from arrows or paddles (turn it
  after Generate if the block faces the other way); a layer named for paid areas (`A-FARE-PAID`) is still guessed
  Gantries (its blocks without a passage make none). An escalator's landings are taken as 1 m each; its rise is from
  slabs, so a floor without Floors-layer shapes (one box slab under its walls, all of it at the floor's height) can't
  tell its escalators' tops: those are copies or guesses (an escalator drawn only on such a floor's plan is guessed
  going up from it, not down into its well). Escalators are never moved to meet a floor (5b only reports a gap). A text
  saying UP or DN near an escalator it isn't for (a stair's) can take its place if nearer; texts inside blocks aren't
  read, so an escalator block's own label isn't used. A TEXT's place is its insertion point (one end of a long label).
- `CIRCLE`s are read since 6c-1 (those under 5 cm across in the file's units skipped; a block's scale isn't looked at): a
  circle on a Walls layer gives 24 short walls, as a round polyline always did; on a Floors layer a round slab, and it
  takes part in the section fit like any Floors shape.
- A replay saved before replay format 5 counts every wall as hand-placed once it's sought (live generated walls lose the
  flag too): the next Generate then stacks a second set. Clear them by hand, or reopen the station.
- Undo / redo while the timeline shows the past still works (for any edit, not only Generate): undoing a Clear there and
  then pressing Live leaves the walls twice. Go Live first.
- Replay seeks copy the whole layout snapshot: with thousands of generated walls, scrubbing and Play Replay may cost
  frames (to measure in Phase 4).
- Flat wall tops over 20 m² in all, 2.5 m+ up (thick walls from a picture) might be found as a heatmap level: not yet
  checked.
- DXF: walls drawn as `ARC`s or `SPLINE`s aren't made (only polyline bulges are curves); the layers' on/off and frozen state is
  ignored (give the layers roles instead); a wall drawn with its centre line on the wall layer too gets a half-thick wall plus a
  single-line one; two separate single-line walls closer than *Two lines closer than* are taken for one thick wall (lower it).
  Dynamic blocks are inserted under anonymous names (`*U123`), listed as such; a drawing with everything on one layer and no
  blocks can only be filtered by the keep area. Not yet tried on a real station drawing.

## Tests

`CrowdCrush.SiteImport.*`:
- `Stairs`: the Stairs role guessed (A-STAIR, A-FLOR-STRS, RAMP, an escape stair and equipment's stair; not TRAMPOLINE nor a
  stair core's walls); built from a rectangle and a block, not a tread; Punggol's three settled (platform to landing turned to
  point up, landing to concourse) and one on open floor laid flat; under the floor above's void edge (not 47°); both ends
  arriving (1 to 3 m); wider than its run (along its shorter side); a tread inside and the upper plan's copy left out; a
  floor over it with no opening (to check); the slab's slope, size and top face from foot to top
- `AutoSetUp.SectionLevels`: a section's floor levels found without clicks, from slabs (only the four floors: not a wall's
  top spanning the platform, nor the slab bottom over it) and from single lines (the floors among them, flagged);
  no Floors shape or a plan: none
- `AutoSetUp.Station`: a two-storey drawing set up by itself: its three views by their titles (an area marked before
  replaced), four levels, the platform the main floor at 0 m, the concourse at 6 m, the drawing's (0, 0); what was found
  (floors, heights, the section's fit, the concourse to be placed, ✓ once shifted); single lines: heights to check, fine once a
  level is changed by hand
- `AutoSetUp.PunggolCoast`: `Floorplans/PunggolCoast.dxf` set up by itself, the concourse lined up by its grid, every
  finding ✓, and its build (see [Simple import](#simple-import-ui-3a))
- `AutoSetUp.LineUp`: a two-storey drawing lined up by its grid (4 labels, ✓), onto the import area, the floor it was lined
  up onto moved by hand (no longer said lined up), a shift typed (said as moved), one label (⚠), by two escalators drawn on
  both plans, neither (⚠, Line up floors says why); three plans whose first isn't the main floor: the concourse moved
  instead, its line-up turned round (✓ over the platform), a mezzanine nothing lines up left as drawn (⚠)
- `FloorLineUp.GridLabels`: label texts; bubbles' middles (not the text's corner), an attribute's bubble, a label of one
  plan only and one drawn twice, a text out of a bubble; a grid layer's texts; one label; a tie; plans overlapping once
  moved, or not
- `FloorLineUp.OutlineCopies`: two escalators' copies (one drawn from its other end) among same-size, longer and turned
  ones; one each; a tie
- `Dxf.Attributes`: a model-space insert's shown attribute kept (its embedded MTEXT not read), a hidden one and one in a
  block definition not, texts as before
- `AutoSetUp.FloorOrder`: a larger concourse plan listed first whose floor meets both 0 m and 6 m: linked on a second pass,
  the platform (linked) the main floor, not the larger unlinked one
- `AutoSetUp.TwoSections`: a cross-section showing only two landings put on the main section's zero (3 m, 11 m); moved
  off it by hand: said to check
- `AutoSetUp.OnePlanAndPicture`: one plan alone: to check; a picture: not set up by itself, the whole picture fine
- `Grid.Rects`: exact cover, a straight wall is one rect, the MaxRects early-out
- `Grid.MarksGapsDownsample`: small marks, closing, edge-layer trimming, downsampling
- `Grid.ThinAndKeep`: thin lines removed (also touching a wall) and walls kept exactly; keeping only a rectangle
- `Floorplan.Filters`: a door swing and a table become walls unfiltered; the thin filter drops the swing, the keep area the table;
  keep areas sanitised
- `Dxf.Filters`: blocks listed (nested ones count as the outer one, text-only ones not listed), door blocks guessed and left out
  on a wall layer, keep area cutting lines and the plan size
- `KeepArea`: corners clicked on the floor stored in picture fractions and drawing units and back, kept through a scale change,
  generating with it, saved and loaded
- `Floorplan.BuildWalls`: a room with a doorway, a pillar and a letter; area, orientation, invert
- `Floorplan.Decode`: file checks (DXF accepted, DWG told to convert), PNG round trip, transparency, garbage
- `Dxf.Parse`: layers and units, polylines and bulge chords, old-style polylines, blocks (scale, rotation, layer 0, nesting, mirroring,
  self-insert, base point, arrays), mirrored polyline, unreadable numbers, paper space, garbage, binary DXF, no lines
- `Dxf.Walls`: single line (thickness, place, yaw), units, double line, wider gap, end caps, joined pieces, a room and the same room
  turned 30° (four walls, corners filled), a T-junction, layer filter, MaxWalls, a fixed origin, a fine-chord curve stays curved,
  lines 1° apart paired only where close, a small round column and a wall in 2.5 cm pieces kept
- `Dxf.Raster`: size, scale, wall and other layers, MaxSize
- `Dxf.Views`: TEXT and MTEXT kept (codes stripped; underline, %% and \U+ codes), Read as metres, kinds from titles (an
  underlined section title), the overview leaving out a stray line, sanitising areas (import area a top view, keep area
  following it, an older keep area kept without areas), suggested views with their titles (a legend left out), overview
  bounds; in the importer: walls only from the import area, a side view alone refused, the floor cropped and centred on
  the plan's box (ticking layers doesn't move it), the floor's two clicks moving the import area, saved and loaded,
  removing areas (centred on the wall layers again), first free names, a picture's areas (cut to it, refused wholly off it,
  not cropped), Whole floorplan, Read as metres
- `Dxf.DrawingOrigin`: two floors side by side, the drawing's (0, 0) suggested, used (walls round the world centre and 40 m
  along +Y), kept when an area is chosen, centring on the import area's walls turning it off, sanitised to (0, 0), a corner
  at (0, 0) not suggested
- `Preview`: built without placing anything, outlines, Generate places what was previewed, rebuilt after a change only after
  the delay (or when asked), the same settings again not a change, renaming an area or adding a side view not a change, a
  refused preview keeps the walls there are
- `Dxf.GenerateAndSave`: a drawing 1000 times too small refused, a `.dxf` file opened, wall layer ticked, turned Walls placed,
  one-step replace, ticking a far layer doesn't move the walls, refused without wall layers, saved and loaded with the layout, an
  unreadable `.dxf` kept, a moved-away `.dxf` fails the save
- `Floorplan.WallAngle`: angle found on rooms turned ±, 0 for straight and blank; built at the angle, one long wall per side (also
  for 1 and 2 px line drawings), turned, in place
- `Floorplan.ShrinkAndPng`: averaging, PNG written and read back
- `GenerateAndUndo`: placed as Walls, one-step replace and clear, tracking through undo/redo, hand-placed walls kept, plan-size and too-many limits
- `ReplayKeepsGenerated`: walls re-made by a replay seek still generated (Generate again replaces, Clear removes them), a paste
  isn't, the flag in replay files from format 5 (older: hand-placed), putting a photo back sets it
- `Dxf.GuessWallLayers`: every WALL layer guessed, partitions (A-WALL-BARRIER) too; no wall layer: all
- `Dxf.Shapes`: closed polylines kept (flagged, or ending at their start; not open ones), the repeated corner dropped, a
  block's moved with its insert and on its layer, counted per layer, their lines kept
- `Dxf.LayerRoles`: guesses (Punggol's names, A-WALL-BARRIER a barrier layer; A-FLOR-OTLN a floor, A-FLOR-CASE not; no WALL layer), roles off (WallLayers say), turned on from an older
  layout's wall layers (kept, not guessed), `SetLayerRole` keeping WallLayers in step, WallLayers set straight changing
  the roles, one role per layer, an unknown role (in memory ignored; by name in a file, the file unreadable: why new roles
  raise the layout version), JSON by name (6c-1's and 6c-2's roles), an older file, the importer guessing for a new drawing and
  keeping an older layout's walls
- `Dxf.Inserts`: model-space inserts kept (block, layer, box along their turned axes, a turned one's middle), a cell per
  array cell, a nested block one insert round both, counted per layer; shapes pointing to their insert; a circle a
  24-cornered shape with lines
- `Dxf.ObjectRoles`: guesses (A-WALL-BARRIER, A-HANDRAIL, A-PSD barriers; A-COLS, S-COL pillars; A-EQPM boxes; not a track's
  rails nor COLOUR; a layer drawn by COLUMN blocks pillars, one with a few not), no WALL layer, an older layout's wall
  layers kept
- `Dxf.Objects`: a thin rectangle one barrier (size, place, yaw, 1.2 m), a box and a turned block box, a round column
  block a Pillar, a square one a Box, a circle a 1.6 m Pillar, no object from the wall layer; a column block drawn on
  A-COLS inserted on layer 0, a block of two columns (a pillar each), a 2 cm dot not read, a box inside a plan inserted as
  one block; on the first of two overlapping floors only; heights set, an excluded block, the keep area, the most, no
  roles; `GetPillarHeight` (to the next floor's slab, top floor, no areas)
- `Objects`: in the importer: previewed (counts, outlines, the floor's line), placed as Barrier / Pillar / Box at their sizes,
  generated, one Ctrl+Z, redo, Clear; a floor with a column and no wall lines built and placed, one with neither refused
- `Dxf.GantriesAndEscalators` (6c-2): guesses (A-GANTRY, A-FARE, a layer drawn by FAREGATE blocks gantries; A-ESCL, A-ESC,
  ESCALATOR-1 escalators; not ESCAPE nor DESC); a TEXT's layer and way, an MTEXT's way from its direction; PunggolCoast.dxf's
  two gantry blocks (passage, place, yaw as the station's, accessible), a mirrored one through its own Y, a bank of three
  cabinets in one block (a gantry per passage), a card reader (none); A-EQPM-FARE boxes, WELFARE not gantries; an
  escalator outline (size, along its length, ESC DN beside it, two lanes), a 1.2 m one (a DN text too far), one too
  short, an escalator block; two side by side each with its own label, not the nearer one
- `Escalators` (6c-2, no world): up to another floor's landing at either end, the foot past the landing (Punggol's 41.25 m),
  drawn only on the upper plan going down into its well, a copy on the upper plan left out, nothing at the ends (to the
  floor above, a guess; the top floor: the rise given), other objects left alone; stacked flights (0 → 6 and 6 → 12 m)
  both kept, a step band inside the outline left out and a copy's DN kept, the upper floor over the foot (the top at the
  opening's edge), from a basement up to 0 m; one lane at 1.3 and 1.7 m, two at 2 m; (5b) the floor above 0.6 m beyond
  the top landing settles it, the gap told, not moved; 2 m beyond still a guess; within the reach no gap; a floor beside
  the run (round its well) settles nothing; a copy on the upper plan that a floor near its end would settle still left out
- `EscalatorWells` (5b, no world): the slabs over a run cut (at the top's height and just above it), not those at its foot or
  far above, four bands each, the run taken out exactly, the landings still under the floor, the pieces as the slab; the
  same turned round, on a slab turned a quarter and a degree off; a well turned 30° cut on cells (nothing over the run,
  the floor round it kept, no pieces overlapping); a landing drawn 6 cm over the run not cut, 0.6 m over it cut back; no
  escalators, nothing cut; too many pieces refused
- `EscalatorWellsPlaced` (5b): in the importer, a box slab under the upper floor's walls over an escalator: cut in four, counted on
  its floor and said, nothing over the run, its landings still under it; Generate places the pieces as Floors, one Ctrl+Z
  removes all, redo puts them back
- `FloorAlignment.ShiftMaths` (5c, no world): a drawing's and a picture's metres per unit (Y down), the shift from two points
  (40 m apart: −40, 0; the reference's shift added; a picture's), the ghost offset undoing it, none without units
- `FloorAlignment.Snap` (5c, no world): a wall's end, a column's middle, grid lines' crossing; not a floor outline's middle (wider
  than a column), nothing near, another plan's point, no tolerance, no box
- `FloorAlignment.AlignFloor` (5c): in the importer: metres per mm, a floor's points (none for a side view), snapping; refused for
  one floor twice, a side view, a point off its floor, past the most (nothing changed); aligned to −40, 0 with its message, the
  offset onto the platform's plan, the floor's picture over the platform; the points following a smaller box and a removed area
- `FloorAlignment.Picture` (5c): a picture's two halves: metres per fraction (Y down), no snap points, aligned 5 m left and then
  2.5 m down too, the right half's picture moving with it (world −X for down), the offset onto the left half undoing it
- `GantriesAndEscalators` (6c-2): in the importer: counted, the guess said and labelled, placed as Gantry and Escalator (2
  lanes) actors at their scales (passage; run, width, rise), yaws and places, running down, generated, one Ctrl+Z, redo
  the same, Clear
- `Contracts` (6c-2): SiteImport's copies of the actors' sizes (escalator landing, gantry cabinet, 6d's spawn area) agree with CrowdSim's
- `LabelText` (6d): `ParseLabelText` (SPAWN with words, case and a colon, alone; a waypoint's lines joined; SPAWNER not
  SPAWN; no words), `FindDuplicateLabelNames` (case ignored, a spawner and a waypoint apart, no name not counted)
- `Matching` also (6d): `MatchByLeastCostInGroups` (least in all per group, a row without candidates unpaired, many rows in
  small groups matched exactly)
- `Dxf.Labels` (6d, no world): a text-only layer listed and counted, A-ANNO guessed Labels; two labels each on its own
  cross though one is nearer the other's (least distance in all), on a circle, at its text with nothing near; a spawner on
  its rectangle (middle, area, yaw), one 60 m long cut to 50 m, SPAWN alone; not an escalator's text, a view's title, a
  text off the floor, a note on another layer (the titles counted, a waypoint named like the area on its cross kept, a title nearer a label's cross not taking it); the
  most; guesses: notes not Labels, a plan's layer 0 with a SPAWN text still walls, WAYPOINTS Labels, a text-only wall-tag
  layer not the walls; `GetStandingHeight` (two slabs under it, only a landing, its edge line, another floor's, none)
- `Labels` (6d): in the importer: guessed, counted (the escalator's DN not a waypoint), outlined; placed (the spawner on its
  rectangle with its area, the door on its cross), a name a hand-placed waypoint has taken (said, the hand-placed one kept),
  a spawner without steps said; steps, batch and a set given, Generate again keeps them; Ctrl+Z and Ctrl+Y of that keep
  the names; saved (name, area, steps, generated in the file), loaded (generated, steps), Generate after loading keeps
  them; on a 6 m floor the labels stand on its slab; renaming the area as an unmarked label in it rebuilds the preview
  (left out as a title, said)
- `Matching` (6c-2): `MatchByLeastCost`: none, the least in all (not the cheapest first), the most pairs before the least
  cost, more rows or more columns, a row that can't be paired, each row its cheapest over the most
- `Dxf.Slabs`: a turned rectangle one slab (size, yaw, place, 20 cm), an L covered by a few (its area), a round floor
  filled row by row (its area), other layers and shapes outside the floor left out, the most, no Floors layer, one slab
  under walls
- `Floors`: two plans side by side both built, the upper one 6 m up and shifted −40 m onto the lower (walls at 0 / 6 m
  over it, the drawn slab under it, its picture over the platform), previewed on their own plans, one line per floor, only
  the lower floor's walls filling underneath for the navmesh (also after redo), one undo step for all, redo, replace,
  removing a side view before a floor (its picture follows), a slab under the walls without a Floors layer, none under a 0 m floor's walls,
  the main floor raised and shifted (its picture, floor clicks, area outline, preview), a floor with no walls refusing all
  (named), Clear taking slabs, a height or shift dirtying the preview and a rename not, sanitised and saved heights and
  shifts, a picture's two floors
- `Dxf.SectionLevels`: a section's horizontal lines (not a slope, not a line outside the side view; a box round part of
  it keeps the lines through it, cut to it), snapping (a slab's bottom to its top, a wall's top not pulled up, a short line
  over a slab its own, nothing near or beyond a line's end), adding levels (not on a top view, not twice, not a NaN),
  heights from the datum, a linked floor following a new datum, removing the datum (the next one at its height) and a level
  before a floor's, every level removed and picked again (the datum at 0 m), removing an area before the section and the
  section itself, sanitising (a dropped area and level before the linked ones, links to a top view with a level or from a
  side view undone)
- `SectionHeights`: the importer picking a slab's levels on a section, the datum at 0 m, a duplicate or a plan's level
  refused, a floor linked to 6 m built as if typed (preview due), a level no floor uses dirtying it too (6b-2), the datum's height
  and another datum, the units, saved, typing / Typed / the section turned into a top view / removing its level or a level
  before it / removing a plan before the section / removing the section, a picture's side view with no levels
- `Dxf.SectionFit`: a plan's floor and two landings against a section along its up (up, the offset, 3 of 3); each shape's
  level and height; the largest shape's level (none for a side view, or taken by another floor); the nearest of two
  levels, never another floor's unless its own; mirrored → down; right
  chosen → fewer; a shifted floor fitted at its true place; a level line in two pieces joined (one shape of three:
  uncertain); no levels / not a side view
  not found; an unknown direction read back as Auto
- `ShapeHeights`: a platform and a shifted concourse plan with landings and a section, through the importer. Picking levels
  links the platform (0 m) and later the concourse (6 m), but not while the concourse's height is typed. The fit is up,
  4 of 5. Slabs: the platform's floor at 0 m and its landing at 3 m, the concourse at 6 m, its exit landing at 11 m, an unmatched
  shape at 6 m; labels and the summary. A level added rebuilds the preview. Right chosen: fewer shapes; refused for a
  plan. Saved and read back
- `OtherFloorLevels`: stacked floors spanning the same walls. The platform is given 0 m, and the concourse (whose outline
  meets only that line) isn't. Typed floors aren't linked. The concourse outline stays at its own 6 m, drawn. A mezzanine
  whose only shape is an 11 m landing gets it and a slab under its walls, and the summary says both
- `UnderlayAndScale`: the picture on the floor (size, texture, no collision, not a layout object, opacity, hide), measuring and setting the scale, removing
- `SaveAndLoadWithLayout`: picture and settings saved and loaded, generated walls marked and replaced after loading, copied to another
  layout, folder removed when saved without, a layout without a picture takes it away, a missing picture
