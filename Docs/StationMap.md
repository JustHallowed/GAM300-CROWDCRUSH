# Station map (OSM) → simulation

The start menu's **Station Map** tab opens a map of the real streets (`/Game/OSM/StationMap`). Clicking a highlighted station opens that station (a team layout, Punggol MRT → `MRTStation`) like the start menu does. In that station, **File → Back to Map** (asks first) or the **M** key returns to the map. On the map, **Back to menu** returns to the start menu. Level changes use `OpenLevel`, so the crowd starts fresh each time a station is opened.

## Flow

- `UMainMenuWidget` (main's start menu): `StationMapButton` opens `UStationMapSettings::MapLevel` (Project Settings → Game → Station Map → Map Level; if it's empty the click logs a warning). `WBP_MainMenu` has no such button in its Designer, so `AddStationMapButton` makes one at runtime under Getting Started: same label font, colour and spacing (copied from Getting Started), `SidebarButtonStyle`. If a `StationMapButton` is added in the Designer later, that one is used. The tab opens the map; it isn't a page, so it's never shown as selected.
- `UStationBrowserSubsystem` (`StationBrowserSubsystem.h`):
  - `OpenStation(StationName)` opens the station through `OpenStationHandler`, a static delegate that `UProjectSystem` binds: the station map doesn't include the layout editor's headers, which depend on it. The station's layout loads as from the start menu, and it's recorded in Recent Projects. If it can't be opened (e.g. no such team layout) the reason is shown in the map's hint and logged (`LogStationBrowser`). Otherwise it remembers the map and the level the station opens on.
  - `CanReturnToMap` is true only in the station's world: the first world of that level to begin play after `OpenStation`. Stations share the empty level, so the level's name alone can't tell. Any later world (the start menu, a project) forgets the map in `OnWorldBeginPlay`, so a project opened from the menu has no Back to Map and **M** does nothing there; the station reopened by Revert to team layout keeps it (`NotifyStationReopening`). The memory is static but tied to the game instance, so a new PIE session starts without it.
  - `RequestReturnToMap` shows the "Unsaved changes will be lost" popup, drawn by the subsystem. File → Back to Map and **M** both use it. M works unless the user is typing in an ImGui field or a popup is open.
  - On the map it draws the how-to hint and the **Back to menu** button, which opens `GameDefaultMap` (the start menu). The map is only reached from the menu, so no project is open there.
- `UImGuiSystem` (shared code, 10 lines) skips the layout editor on the map (like on the start menu) and has File → Back to Map, which calls `RequestReturnToMap`.
- `UProjectSystem` (shared code) binds `OpenStationHandler` to a plain function that opens the station in the clicking world's game instance (the same for every game instance, e.g. PIE with several clients), and calls `NotifyStationReopening` before Revert to team layout reopens the station, so it keeps Back to Map.

## Adding a station

Project Settings → Game → **Station Map** → Stations → **+** (saved in `DefaultGame.ini` `[/Script/StationMap.StationMapSettings]`, so it ships in the `.exe`):
- **Station Name**: the label on the map.
- **Osm Building Id**: the building's "Way" number on openstreetmap.org. It must be inside the map's database (`Content/OsmData/map_extended.db`, the prof's Punggol sample).
- **Target Station**: the station to open, by the name of its layout in `StationLayouts/` (as the start menu lists it), e.g. `DemoWalk`. Empty = grey "No simulation yet". `CrowdCrush.StationMap.SettingsStationsExist` checks the layout exists.

When the map starts, `UStationBrowserSubsystem::ApplyStationList` updates the marker placed on that building (`Station_PunggolMRT` in `StationMap`), or spawns a new `AStationMarker`, which moves itself onto the footprint. The list wins over a placed marker's own Station Name / Target Station, so the map level never needs editing.

## The map level

- `StationMap` is **not World Partition**: a duplicate of `/Game/CrowdCrush/EmptyStationOpenWorldNoPartition` (the empty level stations open on) with its floor removed, since the map draws its own ground. It's one `.umap` with no external actors, and everything in it is always loaded (the map camera is about 900 m from the stations). It holds `OsmMap` (`AOsmMapActor` at the origin), `Station_PunggolMRT` (`AStationMarker`), lights and sky. World Settings → GameMode Override = `AStationBrowserGameMode`.
- The runtime navmesh and heatmap don't appear on the map: they cover `GetLayoutBounds()`, which leaves out Level objects, and the map has no layout objects.
- The branch `weixuan-osm-viewer` has the older World Partition version, `/Game/OSM/OsmPrototype`. It isn't used here.
- `AStationMarker` (`StationMarker.h`): `OsmBuildingId` (the footprint is read from the map's database and highlighted with `TintMaterial`, by default the throughput gate's `M_ThroughputTint` with its `Color`/`Opacity` parameters), `StationName`, `TargetStation` (a station layout's name; empty = grey "No simulation yet"; replaced by the station list). Hover brightens it, and a left click opens the station. The marker placed in `StationMap` still has the old `TargetLevel` saved (a soft reference to the deleted `/Game/Stations/DemoWalk`, skipped on load): resave the level in the editor and set its Target Station to `MRTStation`, so it isn't grey in the editor and the cook doesn't warn about a missing package. The label always faces the camera. Add a marker per station.
- `AStationBrowserGameMode` (`StationBrowserGameMode.h`): top-down camera pawn (800 m up, 60° down; zoom 150–3,000 m) and a controller with the mouse cursor, click and hover events. Keys are polled: WASD/arrows or right-drag pan, mouse wheel zooms. Its mouse trace (`HitResultTraceDistance`) reaches 10 km: the camera can be up to 3.5 km from the stations, and with the 1 km default only the near end of a station could be hovered or clicked. The camera starts on the first marker on the first tick, once the markers have moved onto their footprints. Nothing is hovered while the cursor is over an ImGui window (the hint), since ImGui takes the click there. Hover is traced by the controller itself each frame (`UpdateHoveredStation` → `AStationMarker::SetHovered`): the engine's mouse-over events never fired on the map, because they need the game viewport to be the widget directly under the cursor and an overlay (likely ImGui's) sits on it. `BP_CCPawn` and the gizmo aren't used on the map.
- Map colours: retail and commercial buildings are peach and tan, not the prof's blue, so blue only marks clickable stations. The ground is a dark grey-green (70, 76, 68) so roads and buildings stand out. Colours are written as sRGB bytes and converted with `FLinearColor::FromSRGBColor` (`Srgb()` in `OsmMapActor.cpp`); passing them to the material unconverted made the whole map look washed out.

## The map actor (prof's map viewer)

`AOsmMapActor` (`OsmMapActor.h`) draws the real streets from OpenStreetMap: roads, extruded buildings, POI posts and a ground plane. It's a port of Prof Parminder's `AMapViewActor` (repo `geomapr`, Phase 6). It uses the same SQLite R-tree queries, re-queries only when the camera leaves the cached area, and changes road detail with camera height.
- Data: `Content/OsmData/map_extended.db` (the prof's Punggol sample), read with the `SQLiteCore` plugin. It is staged as a loose file (`DirectoriesToAlwaysStageAsNonUFS`), because SQLite needs a real file path in the `.exe`.
- SQLiteCore's file layer opens a file with write access unless the file itself is read-only, so a read-only open fails in a folder the user can't write to (e.g. the `.exe` installed in Program Files). `OpenDatabase` then copies the `.db` to `Saved/OsmData` (again when the original is newer) and opens the copy.
- No collision, never affects the navmesh. `GetBuildingFootprint(Id)` returns a building's outline in world space.
- Geometry is in actor space (+X north, +Y east, Z 0 = street level). `OriginLat`/`OriginLon` is the point placed at the actor (default: Punggol MRT).
- Everything in the database is drawn, the stations' own buildings included. The hand-built part of a station is its interior, a separate layout (e.g. DemoWalk), so nothing on the map is hidden.
- The ground is one rectangle under the database's whole area (`GetDataBounds`: the road nodes' extent, read when the database opens) plus `GroundMarginM` (500 m). The database isn't centred on the station: the Punggol sample reaches 2.3 km north and 3.7 km east of it. Past the margin there is void, which shows when zoomed far out.
- Roads sit 10–20 cm above Z 0 and the ground 30 cm below, so they don't flicker against it.
- The generated meshes aren't saved into the level (`PreSave` clears them). They're rebuilt from the database in the editor and at BeginPlay.
- To cover more area or get newer data (e.g. Punggol Coast), rebuild the `.db` with the prof's Phase 5 pipeline.

## Status

Tested in PIE on 2026-10-20 on the branch's World Partition map: map, colours and hint; click → `Prototype1`; return to the map. The non-World Partition `StationMap`, the menu tab, Back to menu, the Back to Map popup, the MRTStation station opened from the map (Punggol MRT's target since 2026-11-03; it was DemoWalk before) and the packaged `.exe` haven't been tested yet.

**To check:** on the branch, `Prototype1` opened from the map came up without its level objects in the layout editor (only `SM_SkySphere`, "No waypoints"). That was probably World Partition streaming cells in after `ULayoutEditorSystem::OnWorldBeginPlay`. Stations open on a level without World Partition, so this shouldn't happen. Check that MRTStation's spawners, waypoints and objects are listed when it's opened from the map.
