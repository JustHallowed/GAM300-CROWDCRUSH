# Site import: floorplans (and later LiDAR scans) to walls

Users build a station from a floorplan instead of placing every wall by hand. A station is a layout (Wall, Waypoint,
Spawner... objects on the empty level), so the importer only **places ordinary Wall objects**. Editing, undo,
copy/paste, saving as a station and the runtime navmesh then work as for hand-placed walls.

Built in phases, each pushed on its own:

| Phase | What | Status |
|---|---|---|
| 1 | PNG/JPG/BMP floorplan → walls, typed scale | **Done** (2026-11-16) |
| 2 | The picture shown under the walls, scale measured by clicking two points, wall angle (straight walls from a turned plan), picture and settings saved with the layout | **Done** (2026-11-16) |
| 3 | DXF (CAD) floorplans: exact wall lines from the layers the user picks. DWG: the user converts it to DXF (free ODA File Converter, or Save As DXF in AutoCAD) | Planned |
| 4 | Phone LiDAR scans (`.glb` via the model import, PLY, OBJ): slice the points above the floor into walls | Planned |
| 5 | Survey point clouds (LAS/LAZ/E57/XYZ/TXT/PTS) via the engine's LidarPointCloud plugin | Planned |
| 6 | Hands-on test of every source in the packaged `.exe` | Planned |

PDF floorplans: export the page as PNG. Built-in PDF and IFC (BIM) reading aren't planned.

## Remaining phases

Each one builds, passes the tests, gets the two-reviewer feature review (CLAUDE.md) and its doc update, and can be pushed on
its own. A later phase isn't needed for an earlier one to work.

### Phase 3: DXF (CAD floorplans)
- `DxfSource` in SiteImport reads ASCII DXF (binary DXF is refused with a message):
  - units from the header's `$INSUNITS` (mm, cm, m → metres);
  - walls from `LINE` and `LWPOLYLINE`/`POLYLINE` (curved segments become straight chords), and `INSERT`s of blocks one level deep;
  - text, dimensions, hatching and arcs (door swings) skipped.
- The panel lists the drawing's **layers** with their entity counts; the user ticks the wall layers (e.g. `A-WALL`).
- Parallel line pairs less than about 0.6 m apart (a wall drawn as two lines) become one thick wall. Walls keep their exact
  positions and angles: rotated Wall objects, not a pixel grid.
- The drawing is shown on the floor like the picture (rasterised into the underlay) and saved with the layout in `_Reference`.
- **DWG:** the user converts it to DXF (free ODA File Converter, or Save As DXF in AutoCAD). Picking a `.dwg` says so
  (`CheckFloorplanFile`). Reading DWG directly needs the paid ODA SDK, or LibreDWG, whose GPL licence would cover the `.exe`.
- Tests: units, layer filter, polylines, block transforms, merging double lines.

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
    Every source (images now, scans later) goes through this grid.
  - `FloorplanImage.h`: `CheckFloorplanFile` (which files can be read, and what to tell the user about the rest: every later reader is decided here),
    `FGrayImage`, `LoadGrayImage`/`DecodeGrayImage` (ImageWrapper; transparent pixels count as white paper; at most 100 megapixels, checked from the header before decoding),
    `FindThreshold` (Otsu), `FindWallAngle`, `BuildWallsFromImage` → `FWallBox`es (in metres, with a yaw; the subsystem converts to cm),
    `ShrinkImage` (for display), `SaveGrayImageAsPng`.
- **`USiteImportSubsystem`** (LayoutEditor): keeps the loaded picture and the settings (`GetSettings` / `SetSettings`, which resizes the picture to a new scale), shows the picture on the floor, and
  hands both to `FLayoutSaveLoad` to save with the layout. `Generate` places one `Wall` (`ULayoutEditorSystem::GetWallType`) per box with
  `ULayoutEditorSystem::SpawnObject`. `ClearGenerated` deletes the generated walls. See Undo below.
- **`AFloorplanUnderlay`** (LayoutEditor): the picture on the floor (see below).
- **Panel**: File → **Import floorplan...** (`UImGuiSystem::DrawSiteImportWindow`, and the measuring, in `ImGuiSiteImport.cpp`).

## How a picture becomes walls (`BuildWallsFromImage`)

1. **Threshold:** pixels at or below the grey level are walls (above it with *Light walls on dark background*). Automatic: Otsu's method,
   taking the middle of the best range so a black-and-white drawing splits at mid-grey.
2. **Ignore marks:** groups of touching dark pixels whose bounding box is smaller than *Ignore marks smaller than* on both sides
   are dropped (text, door numbers, symbols). This runs at full resolution. Long thin marks such as dimension lines stay, and the user deletes them.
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
- The file work is all in `FLayoutSaveLoad` (`WriteFloorplanPicture`, `CleanReferenceDirectory`, `ReadFloorplanPicture`); the subsystem
  only gives and takes the picture, its file, the settings and the generated walls.
- The picture goes in **`<name>_Reference/`** next to the `.json` (`FLayoutSaveLoad::GetReferenceDirectoryForFile`), like `_Models`:
  copied from the file it was opened from (colours, full resolution), kept as it is when it already is that layout's copy, or written as
  `Floorplan.png` when it was made in memory. Only once the layout file is written are other files there deleted (a layout saved
  without a picture deletes the folder), so a failed save leaves the old file and its picture together.
  Not copying the picture doesn't stop the save, but the message is red. A picture over 20 MB gets a warning: `StationLayouts` is in
  git (GitHub warns at 50 MB, refuses 100 MB), and a PNG of the plan is plenty.
- Loading replaces the picture and settings with the layout's (always the settings; a layout without a picture takes it away) and counts its
  `bFromFloorplan` walls as generated, so generating again after reopening a station replaces them. A missing picture is said in the
  load message; one that's there but can't be read (damaged, over 100 MP) is said too and kept: its file stays the source
  (`KeepUnreadablePicture`), so saving doesn't drop the station's only copy. *Remove* (`ClearFloorplan`) forgets it. The walls
  load anyway. Only files inside the layout's own `_Reference` folder are read.
- Team stations ship `StationLayouts/<name>_Reference/` in the `.exe` (the existing `RuntimeDependencies` covers `StationLayouts/...`).
  **Revert to team layout** deletes the user copy's `_Reference` too.

## Known limits

- Floorplan pictures are approximate. Dimension lines, furniture, hatching and door swings can make stray walls or close a doorway.
  Fix them with the gizmo or delete them; or raise *Ignore marks* / lower *Close gaps* and generate again.
- One wall angle per plan: a plan with walls in two directions that aren't at right angles gets straight walls in one and staircases in the other.
- One storey per picture. For a second floor, move the walls up afterwards (multi-storey import comes with the scan phases).
- Generating is synchronous: a very large picture freezes the app for a moment (the log has the time).

## Tests

`CrowdCrush.SiteImport.*`:
- `Grid.Rects`: exact cover, a straight wall is one rect, the MaxRects early-out
- `Grid.MarksGapsDownsample`: small marks, closing, edge-layer trimming, downsampling
- `Floorplan.BuildWalls`: a room with a doorway, a pillar and a letter; area, orientation, invert
- `Floorplan.Decode`: file checks, PNG round trip, transparency, garbage
- `Floorplan.WallAngle`: angle found on rooms turned ±, 0 for straight and blank; built at the angle, one long wall per side (also
  for 1 and 2 px line drawings), turned, in place
- `Floorplan.ShrinkAndPng`: averaging, PNG written and read back
- `GenerateAndUndo`: placed as Walls, one-step replace and clear, tracking through undo/redo, hand-placed walls kept, plan-size and too-many limits
- `UnderlayAndScale`: the picture on the floor (size, texture, no collision, not a layout object, opacity, hide), measuring and setting the scale, removing
- `SaveAndLoadWithLayout`: picture and settings saved and loaded, generated walls marked and replaced after loading, copied to another
  layout, folder removed when saved without, a layout without a picture takes it away, a missing picture
