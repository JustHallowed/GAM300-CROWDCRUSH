# Site import: floorplans (and later LiDAR scans) to walls

Users build a station from a floorplan instead of placing every wall by hand. A station is a layout (Wall, Waypoint,
Spawner... objects on the empty level), so the importer only **places ordinary Wall objects**. Editing, undo,
copy/paste, saving as a station and the runtime navmesh then work as for hand-placed walls.

Built in phases, each pushed on its own:

| Phase | What | Status |
|---|---|---|
| 1 | PNG/JPG/BMP floorplan → walls, typed scale | **Done** (2026-11-16) |
| 2 | The picture shown under the walls, scale measured by clicking two points, wall angle (straight walls from a turned plan), picture and settings saved with the layout | **Done** (2026-11-16) |
| 3 | DXF (CAD) floorplans: exact wall lines from the layers the user picks. DWG: the user converts it to DXF (free ODA File Converter, or Save As DXF in AutoCAD) | **Done** (2026-11-20) |
| 3b | Filters so only walls come in: a keep area drawn on the plan (both), *Ignore lines thinner than* (pictures), leaving out blocks such as doors (DXF) | **Done** (2026-11-20) |
| 4 | Phone LiDAR scans (`.glb` via the model import, PLY, OBJ): slice the points above the floor into walls | Planned |
| 5 | Survey point clouds (LAS/LAZ/E57/XYZ/TXT/PTS) via the engine's LidarPointCloud plugin | Planned |
| 6 | Hands-on test of every source in the packaged `.exe` | Planned |

PDF floorplans: export the page as PNG. Built-in PDF and IFC (BIM) reading aren't planned.

## Remaining phases

Each one builds, passes the tests, gets the two-reviewer feature review (CLAUDE.md) and its doc update, and can be pushed on
its own. A later phase isn't needed for an earlier one to work.

Phase 3 (DXF) is done: see [How a DXF drawing becomes walls](#how-a-dxf-drawing-becomes-walls-buildwallsfromdxf).

### Phase 4: Phone LiDAR scans (meshes) + PLY/OBJ
- A `.glb` scan (Polycam, Scaniverse, 3D Scanner App) loads through the existing model import (`UModelImportSubsystem::ImportModel`)
  and is shown as a model; its vertices come from the static mesh's CPU data (`bAllowCPUAccess` is already kept).
- PLY (ASCII and binary little-endian) and OBJ (`v` lines) readers of our own. Options: which axis is up (phone apps are often
  Y-up), unit scale.
- `PointCloudSource`:
  - the floor is the lowest dense peak of a Z histogram;
  - points between about 0.3 m and 2 m above it mark grid cells solid (a minimum number per cell); walls then come from
    `ExtractRects`, as for pictures;
  - several floor peaks are listed as storeys and the user picks one.
- Slicing runs on a worker thread (`UE::Tasks`), with progress in the panel: scans can have millions of points.
- Tests: PLY/OBJ readers, floor detection and slicing on made-up points.

### Phase 5: Survey point clouds (LAS/LAZ/E57/XYZ/TXT/PTS)
- `LidarPointCloud` (engine Enterprise plugin; its Runtime module reads these formats in UE 5.8) added to SiteImport's
  `.uplugin` and `LidarPointCloudRuntime` to its `Build.cs`. `Gam300.uproject` stays unchanged. Full build.
- Load with `ULidarPointCloud::CreateFromFile` (async), read the points with `GetPointsAsCopies`, slice them as in Phase 4.
  A subsample option for files of several GB.
- The cloud shown on the floor as the reference (`ALidarPointCloudActor`), saved with the layout in `_Reference`.
- Package a Development `.exe` (`PackageProject.bat`) to check the plugin ships and loads.

### Phase 6: Packaged `.exe` test and polish
- Every source in a packaged build (image, DXF, `.glb`, PLY, LAS/E57): generate, edit, add start and end points, run the
  simulation, save as a station, reopen it from the menu.
- Check the underlay's engine material (`Widget3DPassThrough_Translucent`) is cooked into the `.exe` (CLAUDE.md open item 4).
- Files of these types dragged onto the game window open the Import Floorplan panel (like models today).
- Fix what the test finds; final pass over this doc and CLAUDE.md (open items, MVP table).

## Code

- **`SiteImport` plugin** (`Plugins/SiteImport`): the conversion only, no UI, no dependency on our other plugins. LayoutEditor depends on it.
  - `OccupancyGrid.h`: `FOccupancyGrid` (top-down solid/free cells, image order: X right, Y down), plus `SiteImport::RemoveSmallMarks`,
    `CloseGaps`, `Grow`, `TrimEdgeLayers`, `Downsample` and `ExtractRects` (solid cells → rectangles that don't overlap).
    Pictures (and scans later) go through this grid; DXF drawings don't (their lines become walls directly).
  - `DxfSource.h`: `LoadDxf`/`ParseDxf` → `FDxfDrawing` (`FDxfLayer`s, lines with block transforms applied, units), `FDxfSettings`
    (wall layers, units, origin, pair gap, single-line thickness, ...; a `USTRUCT` saved with the layout), `GuessWallLayers`,
    `BuildWallsFromDxf` → `FWallBox`es, `RasterizeDxf` (the drawing as a picture for the floor), `GetDxfPlanBounds`/`GetDxfOrigin`/
    `GetDxfPlanSizeMetres`, `GetSupportedUnits`/`GetMetresPerUnit`/`GetUnitsName`.
  - `FloorplanImage.h`: `CheckFloorplanFile` (which files can be read, and what to tell the user about the rest: every later reader is decided here),
    `FGrayImage`, `LoadGrayImage`/`DecodeGrayImage` (ImageWrapper; transparent pixels count as white paper; at most 100 megapixels, checked from the header before decoding),
    `FindThreshold` (Otsu), `FindWallAngle`, `BuildWallsFromImage` → `FWallBox`es (in metres, with a yaw; the subsystem converts to cm),
    `ShrinkImage` (for display), `SaveGrayImageAsPng`.
- **`USiteImportSubsystem`** (LayoutEditor): keeps the loaded floorplan, a picture or a drawing (`IsDrawing`; `LoadFloorplan` picks by extension), and the settings
  (`GetSettings` / `SetSettings`, which resizes the picture to a new scale; `GetDrawingSettings` / `SetDrawingSettings`, which redraws the drawing when its wall
  layers or units change), shows it on the floor, and hands both to `FLayoutSaveLoad` to save with the layout. `Generate` builds the walls from either and
  places one `Wall` (`ULayoutEditorSystem::GetWallType`) per box with `ULayoutEditorSystem::SpawnObject` (`PlaceWalls`, shared). `ClearGenerated` deletes the
  generated walls. See Undo below.
- **`AFloorplanUnderlay`** (LayoutEditor): the picture on the floor (see below).
- **Panel**: File → **Import floorplan...** (`UImGuiSystem::DrawSiteImportWindow`, with `DrawPictureSettings` or `DrawDrawingSettings`, and the measuring,
  in `ImGuiSiteImport.cpp`).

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
`EndStepGroup`). Clear is one step. The generated walls are kept as **undo ids** (`GetObjectId`, `FindObjectById`) from every Generate:
undo and redo re-make walls as new actors with the same id, so walls brought back by Ctrl+Z still count and the next Generate replaces
them instead of stacking a second set. Hand-placed walls are never touched. Clearing the undo history (loading a layout, removing an imported
model) keeps the ids of objects still there, so the generated walls stay tracked. The picture, its opacity and the settings aren't undone.

## How a DXF drawing becomes walls (`BuildWallsFromDxf`)

DXF doesn't go through the occupancy grid: its lines become walls directly, at their exact positions and angles.

**Reading** (`ParseDxf`, ASCII DXF only; binary DXF is refused, saying to save as ASCII). Model space only (`67 = 1` and
`*Paper_Space` blocks skipped). Files over 300 MB, or over 2 million lines once blocks are drawn, are refused.
- `LINE`; `LWPOLYLINE` and old-style `POLYLINE`/`VERTEX`/`SEQEND` (closed flag; a curved part, a bulge, becomes chords of at most 15°;
  meshes and polyface meshes skipped). Each line remembers its whole shape's length (`FDxfSegment::ShapeLength`).
- `INSERT`s of blocks: position, X/Y scale, rotation, the block's base point, column/row arrays, nested up to 8 deep (a block that
  inserts itself is drawn once); lines on layer `0` in a block take the `INSERT`'s layer, as in CAD; extrusion `(0, 0, -1)`
  (a mirrored object coordinate system) flips X.
- Text, dimensions, hatching, `ARC` and `CIRCLE` (door swings), splines, ... are skipped and counted (shown in the panel), as are
  lines with unreadable numbers (`nan`, `1e999`).
- Units from the header's `$INSUNITS` (mm, cm, dm, m, km, inch, foot, yard: one table in `DxfSource.cpp`, `GetSupportedUnits`); none
  given or a code not in the table: millimetres, as building plans are, and the panel says "read as mm". The panel's
  **Drawing units** overrides it.
- DWG: the user converts it to DXF (free ODA File Converter, or Save As DXF in AutoCAD); opening a `.dwg` says so (`CheckFloorplanFile`).
  Reading DWG directly needs the paid ODA SDK, or LibreDWG, whose GPL licence would cover the `.exe`.

**Wall layers.** Only lines on the ticked layers become walls. A new drawing ticks the layers with `WALL` in their name (`A-WALL`,
`WALLS`, ...), or all of them if none has (`GuessWallLayers`); so does a layout whose saved wall layers are empty. The panel lists
every layer with lines and its line count.

**Blocks left out.** Lines drawn by a block inserted in model space (`FDxfSegment::Block`; blocks nested in it count as it: a door
made of a frame block and a leaf block is one door) are never walls when that block is ticked under *Leave out blocks*
(`FDxfSettings::ExcludedBlocks`), even on a wall layer. A new drawing (or one whose saved settings an older build dropped) ticks
names with DOOR, FURN, CHAIR, DESK, TABLE, TITLE, NORTH or LOGO in them (`GuessExcludedBlocks`). **Not windows:** a wall's face
lines stop at a window's jambs and the window block draws the sill across the opening, so leaving it out would make a gap agents
walk through; doors are openings anyway. Blocks that draw no line aren't listed. A line is a wall line when its layer is ticked
and its block isn't (`IsWallSegment`, `FWallFilter` in `DxfSource.cpp`: the one place the rule is); only those count for the
plan's box, the walls and the black lines on the floor. Known gap: a whole plan inserted as one block (a bound xref) is one
block, so the doors nested in it can't be left out on their own.

**Placement:** like a picture: the drawing's up (+Y) towards world +X, its right (+X) towards +Y. The drawing point at the world
origin (`FDxfSettings::Origin`) is fixed when the drawing is opened: the centre of the box round the **wall layers'** lines
(`GetDxfPlanBounds`), so stray lines on other layers far away don't move the plan. Ticking layers later doesn't move it either, so
walls generated again stay under the objects placed by hand; **Centre on the wall layers** in the panel moves it on purpose. Saved
with the layout. Walls are rotated Wall objects at the drawing's exact positions and angles, no grid.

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
to check the units, a stray line on the wall layers, or which layers are ticked.

## Filters: only walls come in

What isn't a wall (title block, tables, legend, doors, furniture, dimension lines) is kept out in these ways:

| | Picture | DXF drawing |
|---|---|---|
| Always | | Text, dimensions, hatching, arcs and circles (door swings), splines and paper space (most title blocks and tables) skipped |
| Small things | *Ignore marks smaller than* (text, numbers, symbols) | *Ignore lines shorter than* |
| Thin things | *Ignore lines thinner than* (door swings, table rules, dimension lines, frames; off by default) | |
| By kind | | Wall layers ticked; blocks such as doors and furniture left out (not windows: their sills close the wall) |
| By place | **Keep area** | **Keep area** |

**Keep area:** *Keep area → Draw* in the panel, then two clicks on the floorplan (on its plane, `GetFloorPointUnderMouse`) set the
opposite corners of a rectangle; only walls inside it are made, so a title block, tables or a legend beside the plan are cut away.
*Whole plan* clears it. It's outlined on the floor while the panel is open (`DrawFloorplanOverlay`) and needs the floorplan shown.
Stored in the floorplan's own coordinates (`USiteImportSubsystem::SetKeepAreaFromWorld`, `WorldToSource`/`SourceToWorld`):
`FFloorplanSettings::KeepArea` in fractions of the picture (X right, Y down), so it stays on the same part of the picture when the
scale changes; `FDxfSettings::KeepArea` in drawing units, cutting lines that cross it. The walls keep their places (the plan is
still centred as before); the drawing on the floor still shows everything, grey except what becomes walls (the wall lines' parts
inside the area), which is black. Saved with the layout with the other settings; not undone. Opening another picture or drawing
starts without one. Two clicks closer than 10 cm or in a line, or an area wholly off the floorplan, change nothing (the area
there was stays). With no wall inside it, Generate says so ("No walls inside the keep area"), and so does the drawing's size line
in the panel. *Detect* (the wall angle) only looks inside it, so a title block's straight text doesn't pull a turned plan's angle
to 0.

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
  (`DrawScaleMeasurement`, ImGui's background draw list via `ProjectToImGui`). Esc (the `` ` `` key) or closing the panel stops.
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
- One storey per picture. For a second floor, move the walls up afterwards (multi-storey import comes with the scan phases).
- Generating is synchronous: a very large picture freezes the app for a moment (the log has the time).
- DXF: walls drawn as `ARC`s or `SPLINE`s aren't made (only polyline bulges are curves); the layers' on/off and frozen state is
  ignored (tick the layers instead); a wall drawn with its centre line on the wall layer too gets a half-thick wall plus a
  single-line one; two separate single-line walls closer than *Two lines closer than* are taken for one thick wall (lower it).
  Dynamic blocks are inserted under anonymous names (`*U123`), listed as such; a drawing with everything on one layer and no
  blocks can only be filtered by the keep area. Not yet tried on a real station drawing.

## Tests

`CrowdCrush.SiteImport.*`:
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
- `Dxf.GenerateAndSave`: a drawing 1000 times too small refused, a `.dxf` file opened, wall layer ticked, turned Walls placed,
  one-step replace, ticking a far layer doesn't move the walls, refused without wall layers, saved and loaded with the layout, an
  unreadable `.dxf` kept, a moved-away `.dxf` fails the save
- `Floorplan.WallAngle`: angle found on rooms turned ±, 0 for straight and blank; built at the angle, one long wall per side (also
  for 1 and 2 px line drawings), turned, in place
- `Floorplan.ShrinkAndPng`: averaging, PNG written and read back
- `GenerateAndUndo`: placed as Walls, one-step replace and clear, tracking through undo/redo, hand-placed walls kept, plan-size and too-many limits
- `UnderlayAndScale`: the picture on the floor (size, texture, no collision, not a layout object, opacity, hide), measuring and setting the scale, removing
- `SaveAndLoadWithLayout`: picture and settings saved and loaded, generated walls marked and replaced after loading, copied to another
  layout, folder removed when saved without, a layout without a picture takes it away, a missing picture
