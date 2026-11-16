# Site import: floorplans (and later LiDAR scans) to walls

Users build a station from a floorplan instead of placing every wall by hand. A station is a layout (Wall, Waypoint,
Spawner... objects on the empty level), so the importer only **places ordinary Wall objects**. Editing, undo,
copy/paste, saving as a station and the runtime navmesh then work as for hand-placed walls.

Built in phases, each pushed on its own:

| Phase | What | Status |
|---|---|---|
| 1 | PNG/JPG/BMP floorplan → walls, typed scale | **Done** (2026-11-16) |
| 2 | The picture shown under the walls, measure the scale by clicking two points, picture saved with the layout | Planned |
| 3 | DXF (CAD) floorplans: exact wall lines from the layers the user picks. DWG: the user converts it to DXF (free ODA File Converter, or Save As DXF in AutoCAD) | Planned |
| 4 | Phone LiDAR scans (`.glb` via the model import, PLY, OBJ): slice the points above the floor into walls | Planned |
| 5 | Survey point clouds (LAS/LAZ/E57/XYZ/TXT/PTS) via the engine's LidarPointCloud plugin | Planned |
| 6 | Hands-on test of every source in the packaged `.exe` | Planned |

PDF floorplans: export the page as PNG. Built-in PDF and IFC (BIM) reading aren't planned.

## Code

- **`SiteImport` plugin** (`Plugins/SiteImport`): the conversion only, no UI, no dependency on our other plugins. LayoutEditor depends on it.
  - `OccupancyGrid.h`: `FOccupancyGrid` (top-down solid/free cells, image order: X right, Y down), plus `SiteImport::RemoveSmallMarks`,
    `CloseGaps`, `Downsample` and `ExtractRects` (solid cells → rectangles that don't overlap).
    Every source (images now, scans later) goes through this grid.
  - `FloorplanImage.h`: `CheckFloorplanFile` (which files can be read, and what to tell the user about the rest: every later reader is decided here),
    `FGrayImage`, `LoadGrayImage`/`DecodeGrayImage` (ImageWrapper; transparent pixels count as white paper; at most 100 megapixels, checked from the header before decoding),
    `FindThreshold` (Otsu), `BuildWallsFromImage` → `FWallBox`es (in metres; the subsystem converts to cm).
- **`USiteImportSubsystem`** (LayoutEditor): keeps the loaded picture (memory only; not saved) and the settings (`GetSettings`). `Generate` places one `Wall` (`ULayoutEditorSystem::GetWallType`) per box with
  `ULayoutEditorSystem::SpawnObject`. `ClearGenerated` deletes the generated walls. See Undo below.
- **Panel**: File → **Import floorplan...** (`UImGuiSystem::DrawSiteImportWindow`, in `ImGuiSiteImport.cpp`).

## How a picture becomes walls (`BuildWallsFromImage`)

1. **Threshold:** pixels at or below the grey level are walls (above it with *Light walls on dark background*). Automatic: Otsu's method,
   taking the middle of the best range so a black-and-white drawing splits at mid-grey.
2. **Ignore marks:** groups of touching dark pixels whose bounding box is smaller than *Ignore marks smaller than* on both sides
   are dropped (text, door numbers, symbols). This runs at full resolution. Long thin marks such as dimension lines stay, and the user deletes them.
3. **Grid cell:** each block of pixels becomes one cell, solid if any pixel in it is (thin walls aren't lost). The cell is a whole number of
   pixels, rounded up from *Grid cell* (at least `ULayoutEditorSystem::MinBlockSize`, 5 cm, so no wall is thinner than a block can be).
4. **Close gaps:** grow then shrink (morphological closing) fills gaps up to *Close gaps up to* (`MaxGapWidth`) wide, rounded down to an
   even number of cells (the message says what was used: `GapWidthFilled`), e.g. walls drawn as two lines. Walls
   don't get thicker and doorways wider than the setting stay open. Walls at the picture's edge don't shrink.
5. **Rectangles:** greedy. From each cell not yet covered, the larger of grow-right-then-down and grow-down-then-right. A straight wall is
   one Wall; an L or T is two or three. It stops at `MaxWalls` + 1, so a noisy picture is refused without building millions first.

**Placement:** centred on the world origin, the top of the picture towards +X and its right towards +Y. That is the picture as seen from
above, not mirrored (UE's top view has X up and Y right). Walls stand on Z = 0 and are *Wall height* tall (default 3 m). The level's own
floor is used; no Floor object is made.

**Limits in `Generate`** (all checked before anything is removed, so the walls already there stay): a plan over `MaxPlanSizeMetres`
(2 km) on a side is refused, since the runtime navmesh only ever grows and one wrong scale would slow it for the session; over the
300 m floor gives a warning. More than `MaxWalls` (10000) is refused, since the scale or threshold is probably wrong.
More than `WarnWalls` (2000) is placed with a warning. No walls found is also refused, keeping the previous walls.

**Undo:** a Generate is one step, also when it replaces walls: removing and placing are grouped (`ULayoutUndoRedoSystem::BeginStepGroup`/
`EndStepGroup`). Clear is one step. The generated walls are kept as **undo ids** (`GetObjectId`, `FindObjectById`) from every Generate:
undo and redo re-make walls as new actors with the same id, so walls brought back by Ctrl+Z still count and the next Generate replaces
them instead of stacking a second set. Hand-placed walls are never touched. Clearing the undo history (loading a layout, removing an imported
model) keeps the ids of objects still there, so the generated walls stay tracked.

## Scale

*Metres per pixel* = a known length in metres / its length in pixels on the picture (e.g. a platform). The panel shows the plan's
size in metres. Phase 2 replaces typing it with clicking two points.

## Known limits

- Floorplan pictures are approximate. Dimension lines, furniture, hatching and door swings can make stray walls or close a doorway.
  Fix them with the gizmo or delete them; or raise *Ignore marks* / lower *Close gaps* and generate again.
- Diagonal walls come out as staircases of small walls (Phase 2: optional rotation to the plan's main angle).
- One storey per picture. For a second floor, move the walls up afterwards (multi-storey import comes with the scan phases).
- Generating is synchronous: a very large picture freezes the app for a moment (the log has the time).

## Tests

`CrowdCrush.SiteImport.*`:
- `Grid.Rects`: exact cover, a straight wall is one rect, the MaxRects early-out
- `Grid.MarksGapsDownsample`
- `Floorplan.BuildWalls`: a room with a doorway, a pillar and a letter; area, orientation, invert
- `Floorplan.Decode`: file checks, PNG round trip, transparency, garbage
- `GenerateAndUndo`: placed as Walls, one-step replace and clear, tracking through undo/redo, hand-placed walls kept, plan-size and too-many limits
