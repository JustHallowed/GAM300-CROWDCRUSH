# Station map (OSM) → simulation

The start menu's **Station Map** tab opens a map of the real streets (`/Game/OSM/StationMap`). Clicking a highlighted station opens its crowd simulation (Punggol MRT → `/Game/Stations/DemoWalk`). In that station, **File → Back to Map** (asks first) or the **M** key returns to the map. On the map, **Back to menu** returns to the start menu. Level changes use `OpenLevel`, so the crowd starts fresh each time a station is opened.

## Flow

- `UMainMenuWidget` (main's start menu): `StationMapButton` opens `UStationMapSettings::MapLevel` (Project Settings → Game → Station Map → Map Level; if it's empty the click logs a warning). `WBP_MainMenu` has no such button in its Designer, so `AddStationMapButton` makes one at runtime under Getting Started: same label font, colour and spacing (copied from Getting Started), `SidebarButtonStyle`. If a `StationMapButton` is added in the Designer later, that one is used. The tab opens the map; it isn't a page, so it's never shown as selected.
- `UStationBrowserSubsystem` (`StationBrowserSubsystem.h`):
  - `OpenStation` remembers the map and the station it opened.
  - `CanReturnToMap` is true only in that station. Any other level (the start menu, a project) forgets the map in `OnWorldBeginPlay`, so a project opened from the menu has no Back to Map and **M** does nothing there. The memory is static but tied to the game instance, so a new PIE session starts without it.
  - `RequestReturnToMap` shows the "Unsaved changes will be lost" popup, drawn by the subsystem. File → Back to Map and **M** both use it. M works unless the user is typing in an ImGui field or a popup is open.
  - On the map it draws the how-to hint and the **Back to menu** button, which opens `GameDefaultMap` (the start menu). The map is only reached from the menu, so no project is open there, and the subsystem doesn't need `UProjectSystem`.
- `UImGuiSystem` (shared code, 10 lines) skips the layout editor on the map (like on the start menu) and has File → Back to Map, which calls `RequestReturnToMap`.

## Adding a station

Project Settings → Game → **Station Map** → Stations → **+** (saved in `DefaultGame.ini` `[/Script/Gam300.StationMapSettings]`, so it ships in the `.exe`):
- **Station Name**: the label on the map.
- **Osm Building Id**: the building's "Way" number on openstreetmap.org. It must be inside the map's database (`Content/OsmData/map_extended.db`, the prof's Punggol sample).
- **Level**: the simulation level to open, e.g. a level in `/Game/Stations` (always cooked).

When the map starts, `UStationBrowserSubsystem::ApplyStationList` updates the marker placed on that building (`Station_PunggolMRT` in `StationMap`), or spawns a new `AStationMarker`, which moves itself onto the footprint. The list wins over a placed marker's own Station Name / Target Level, so the map level never needs editing.

## The map level

- `StationMap` is **not World Partition**: a duplicate of `/Game/CrowdCrush/EmptyStationOpenWorldNoPartition` (the Basic-template base DemoWalk was made from) with its floor removed, since the map draws its own ground. It's one `.umap` with no external actors, and everything in it is always loaded (the map camera is about 900 m from the stations). It holds `OsmMap` (`AOsmMapActor` at the origin), `Station_PunggolMRT` (`AStationMarker`), lights and sky. World Settings → GameMode Override = `AStationBrowserGameMode`.
- The runtime navmesh and heatmap don't appear on the map: they cover `GetLayoutBounds()`, which leaves out Level objects, and the map has no layout objects.
- The branch `weixuan-osm-viewer` has the older World Partition version, `/Game/OSM/OsmPrototype`. It isn't used here.
- `AStationMarker` (`StationMarker.h`): `OsmBuildingId` (the footprint is read from the map's database and highlighted with `TintMaterial`, by default the throughput gate's `M_ThroughputTint` with its `Color`/`Opacity` parameters), `StationName`, `TargetLevel` (soft reference; empty = grey "No simulation yet"; replaced by the station list). Hover brightens it, and a left click opens the level. The label always faces the camera. Add a marker per station.
- `AStationBrowserGameMode` (`StationBrowserGameMode.h`): top-down camera pawn (800 m up, 60° down; zoom 150–3,000 m) and a controller with the mouse cursor, click and hover events. Keys are polled: WASD/arrows or right-drag pan, mouse wheel zooms. Its mouse trace (`HitResultTraceDistance`) reaches 10 km: the camera can be up to 3.5 km from the stations, and with the 1 km default only the near end of a station could be hovered or clicked. The camera starts on the first marker on the first tick, once the markers have moved onto their footprints. Nothing is hovered while the cursor is over an ImGui window (the hint), since ImGui takes the click there. Hover is traced by the controller itself each frame (`UpdateHoveredStation` → `AStationMarker::SetHovered`): the engine's mouse-over events never fired on the map, because they need the game viewport to be the widget directly under the cursor and an overlay (likely ImGui's) sits on it. `BP_CCPawn` and the gizmo aren't used on the map.
- Map colours: retail and commercial buildings are peach and tan, not the prof's blue, so blue only marks clickable stations. The ground is a dark grey-green (70, 76, 68) so roads and buildings stand out. Colours are written as sRGB bytes and converted with `FLinearColor::FromSRGBColor` (`Srgb()` in `OsmMapActor.cpp`); passing them to the material unconverted made the whole map look washed out.

## The map actor (prof's map viewer)

`AOsmMapActor` (`OsmMapActor.h`) draws the real streets from OpenStreetMap: roads, extruded buildings, POI posts and a ground plane. It's a port of Prof Parminder's `AMapViewActor` (repo `geomapr`, Phase 6). It uses the same SQLite R-tree queries, re-queries only when the camera leaves the cached area, and changes road detail with camera height.
- Data: `Content/OsmData/map_extended.db` (the prof's Punggol sample), read with the `SQLiteCore` plugin. It is staged as a loose file (`DirectoriesToAlwaysStageAsNonUFS`), because SQLite needs a real file path in the `.exe`.
- SQLiteCore's file layer opens a file with write access unless the file itself is read-only, so a read-only open fails in a folder the user can't write to (e.g. the `.exe` installed in Program Files). `OpenDatabase` then copies the `.db` to `Saved/OsmData` (again when the original is newer) and opens the copy.
- No collision, never affects the navmesh. `GetBuildingFootprint(Id)` returns a building's outline in world space.
- Geometry is in actor space (+X north, +Y east, Z 0 = street level). `OriginLat`/`OriginLon` is the point placed at the actor (default: Punggol MRT).
- Everything in the database is drawn, the stations' own buildings included. The hand-built part of a station is its interior, a separate level (e.g. DemoWalk), so nothing on the map is hidden.
- The ground is one rectangle under the database's whole area (`GetDataBounds`: the road nodes' extent, read when the database opens) plus `GroundMarginM` (500 m). The database isn't centred on the station: the Punggol sample reaches 2.3 km north and 3.7 km east of it. Past the margin there is void, which shows when zoomed far out.
- Roads sit 10–20 cm above Z 0 and the ground 30 cm below, so they don't flicker against it.
- The generated meshes aren't saved into the level (`PreSave` clears them). They're rebuilt from the database in the editor and at BeginPlay.
- To cover more area or get newer data (e.g. Punggol Coast), rebuild the `.db` with the prof's Phase 5 pipeline.

## Status

Tested in PIE on 2026-10-20 on the branch's World Partition map: map, colours and hint; click → `Prototype1`; return to the map. The non-World Partition `StationMap`, the menu tab, Back to menu, the Back to Map popup, DemoWalk opened from the map and the packaged `.exe` haven't been tested yet.

**To check:** on the branch, `Prototype1` opened from the map came up without its level objects in the layout editor (only `SM_SkySphere`, "No waypoints"). That was probably World Partition streaming cells in after `ULayoutEditorSystem::OnWorldBeginPlay`. DemoWalk isn't World Partition, so this shouldn't happen. Check that its waypoints and level objects are listed when it's opened from the map.
