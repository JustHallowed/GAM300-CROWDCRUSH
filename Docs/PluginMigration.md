# Moving the C++ code into plugins

**Done on 2026-11-01** (`theo-plugins`): the code from `Source/Gam300` now lives in five plugins in `Plugins/`, and
`Gam300` holds only the module and the tests. This doc was the plan (written 2026-10-24); it is kept as the record
of how the move was done and why. **Adding code from now on: see [PluginDevelopment.md](PluginDevelopment.md).** The
sections from [Before you start](#before-you-start) to [Order and checks](#order-and-checks) describe the move
as it was done; [Steps for one plugin](#steps-for-one-plugin) still applies when a new plugin is added. What came up
during the move:
- `LoadObject`/`LoadClass` don't follow class/struct redirects, so old layouts lost their spawner steps until
  `FromSaveStep` applied them itself (see [Redirects](#redirects)).
- Plain structs and free functions used from another module needed the API macro: the `Controller*Fragment`
  structs, `FStationMapEntry`, `FOsmMeshSection`, the `ImGuiTheme` functions.
- Engine modules `Gam300` had listed for everything had to be named in each plugin (e.g. StationMap needed
  `InputCore` for `EKeys`). Moving NavCorridor/StateTree to CrowdSim's `.uplugin` removed the two UBT warnings.
- `Gam300` has no reflected types any more, so the `/Script/Gam300` script package doesn't exist. Every asset saved
  before the move still imports it, and the first one loaded in a session logs `VerifyImport: Failed to find script
  package for import object 'Package /Script/Gam300'` (once: the linker then remembers it as missing). Harmless:
  each type import is redirected on its own, and cooking resaves the imports. Resaving an asset in the editor
  drops it for that asset. Not silenced with `+PackageRedirects=(OldName="/Script/Gam300",Removed=true)`: that
  would hide the real package if `Gam300` ever gets a reflected type again.

- [Target layout](#target-layout)
- [Before you start](#before-you-start)
- [Steps for one plugin](#steps-for-one-plugin)
- [Redirects](#redirects)
- [Project-specific gotchas](#project-specific-gotchas)
- [Order and checks](#order-and-checks)
- [Adding features](#adding-features)

## Target layout

The code already falls into groups that only depend on each other in one direction:

```
CrowdAudio    CrowdAnalytics    CrowdSim    StationMap    SiteImport
     ↑              ↑              ↑            ↑            ↑
     └──────────────┴── LayoutEditor ───────────┴────────────┘

Gam300 (game module: tests) depends on all six (SiteImport added 2026-11-16)
```

LayoutEditor depends on all four others: it places throughput gates (`LayoutEditorSystem`, `LayoutSaveLoad`,
`ImGuiSystem` include `ThroughputTrigger`), creates the runtime heatmap, shows audio debug (`ImGuiSystem` includes
`CrowdAudioSubsystem`) and hosts the station map hooks. The four others depend on nothing of ours. SiteImport (2026-11-16,
not part of the migration) is a fifth such plugin: LayoutEditor places the walls it makes.

Since 2026-11-15 there is a sixth plugin, **CrowdReplay** (the replay timeline), between them: CrowdReplay depends on
CrowdSim and CrowdAnalytics, and LayoutEditor on CrowdReplay. Since 2026-11-16 a seventh, **LayoutAgent** (an MCP
server for AI agents, [LayoutAgent.md](LayoutAgent.md)), sits on top of LayoutEditor (and uses CrowdSim, CrowdHeatmap, CrowdAnalytics, CrowdReplay and, since 2026-12-09, SiteImport and CrowdReport directly); nothing but the tests depends on it.
On 2026-11-17 the heatmap moved out of CrowdAnalytics into an eighth base plugin, **CrowdHeatmap** (with the density
probe, [CrowdHeatmap.md](CrowdHeatmap.md)), and CrowdReplay's heatmap code into a LayoutEditor replay track, so
CrowdReplay now depends on CrowdSim only. On 2026-11-22 a tenth, **CrowdReport** (the analysis report,
[CrowdReport.md](CrowdReport.md)), was added between them: it depends on CrowdHeatmap and CrowdReplay, LayoutEditor on it. Redirects: `/Script/CrowdAnalytics.DensityHeatmap`, `EHeatmapMode` and
`EHeatmapColorScale` → `/Script/CrowdHeatmap.*`, and the older `Gam300.*` ones point straight there (redirects don't
chain). The current diagram is in [PluginDevelopment.md](PluginDevelopment.md#where-the-code-is).

| Plugin | Files (from `Source/Gam300`) | Depends on (our plugins; engine modules: see its `Build.cs`) |
|---|---|---|
| **CrowdSim** | `CrowdAgentFragment`, `CrowdAgentTrait`, `CrowdSpawner`, `CrowdSpawnerMarker`, `CrowdAgentProcessor`, `CrowdCollisionProcessor`, `CrowdGroundProcessor`, `CrowdSettingsSubsystem`, `CrowdSimulationSubsystem`, `BaseWaypoint`, `Waypoint`, `SpawnerWaypoint`, `WaypointHandlerSubsystem`, `BaseControllerProcessor`, `Controller*Processor`, `Controller*Fragment`, `ChooseWaypointTask`, `DespawnCrowdTask` (StateTree tasks), `NavmeshCallbackGenerator` | — |
| **CrowdAnalytics** | `DensityHeatmap`, `ThroughputTrigger`, `ThroughputAgentProxy`, `ThroughputAgentProxyProcessor` | — |
| **CrowdAudio** | `CrowdAudioProcessor`, `CrowdAudioSettings`, `CrowdAudioSubsystem` (+ `CrowdAudioSubsystemDebug.cpp`), `CrowdAudioSpace`, `CrowdAudioVoices` | — |
| **LayoutEditor** | `LayoutEditorSystem`, `LayoutSaveLoad`, `ImGuiSystem`, `ImGuiTheme` (+ `ThirdParty/IconsFontAwesome6.h` and its licence, `Content/UI/Fonts`), `ConfigStore`, `ProjectFiles`, `ProjectSystem`, `FileDialogs`, `FolderUtils`, `ModelImportSubsystem`, `LayoutThumbnails`, `MainMenuWidget`, `ProjectCardWidget`, `MenuWidgets` (private header), `MainMenuGameMode`, `RuntimeHeatmapSubsystem`, `RuntimeNavigationSubsystem` | CrowdSim, CrowdAnalytics, CrowdAudio, StationMap |
| **StationMap** | `OsmMapActor`, `OsmTiles`, `StationMarker`, `StationBrowserGameMode`, `StationBrowserSubsystem`, `StationMapSettings`, `StationNames`; private helpers `OsmDatabase`, `OsmProjection`, `OsmMapLog` | — |
| stays in **Gam300** | `Private/Tests/CrowdCrushTests.cpp` | all five |

Notes:
- `Gam300` has to stay: the targets (`Gam300.Target.cs`, `Gam300Editor.Target.cs`) need a game module. It becomes
  a thin module that depends on the plugins. The tests stay in it because they cover every plugin. The test
  names remain `CrowdCrush.*`, so the CI workflow's `Automation RunTests CrowdCrush` keeps working.
- `RuntimeHeatmapSubsystem` and `RuntimeNavigationSubsystem` size the heatmap and navmesh to
  `ULayoutEditorSystem::GetLayoutBounds()`, so they go in LayoutEditor (in CrowdAnalytics or CrowdSim they would
  need LayoutEditor: a cycle).
- `DensityHeatmap.cpp` included `CrowdAgentFragment.h` without using it; the include was removed, otherwise
  CrowdAnalytics would have needed to depend on CrowdSim.
- **Exports for cross-module use**: the `Controller*Fragment` structs had no API macro but `ImGuiSystem` and the
  tests use them (`StaticStruct()`), so they get `CROWDSIM_API`. The tests call `ImGuiTheme` free functions, so
  those get `LAYOUTEDITOR_API`.

## Before you start

*Historical: the checks run before the move (2026-11-01), against the old `Source/Gam300`.*

1. **Merge or finish every open branch that changes `Source/Gam300`.** Moving files under someone's open branch
   gives them painful merges.
2. **Re-check the dependency map**: which project headers each file includes. Run this from the repo root in WSL / Git Bash:
   ```bash
   cd Source/Gam300
   for f in Public/*.h Private/*.cpp Private/Tests/*.cpp; do
     inc=$(grep -ohE '#include "[A-Za-z]+\.h"' $f | sed 's/#include "//; s/\.h"//' |
           while read h; do [ -f Public/$h.h ] && [ "$h" != "$(basename ${f%.*})" ] && echo $h; done | sort -u | tr '\n' ' ')
     [ -n "$inc" ] && echo "$(basename $f): $inc"
   done
   ```
   No plugin may include a header from a plugin that depends on it. Unreal doesn't allow circular module
   dependencies.
3. **Re-list the reflected types** (they all need redirects):
   ```bash
   cd Source/Gam300/Public
   for f in *.h; do echo "$f: $(grep -A3 -E '^\s*(UCLASS|USTRUCT|UENUM)' $f |
     grep -oE '^(class|struct|enum class) ([A-Z0-9_]+_API )?[A-Za-z0-9_]+' | awk '{print $NF}' | tr '\n' ' ')"; done
   ```
4. **Agree the `Gam300.uproject` change with the team.** It's a shared file, and every new plugin gets an entry there.

## Steps for one plugin

The example is CrowdAudio. Repeat the same steps for each plugin.

### 1. Folder layout

```
Plugins/CrowdAudio/
  CrowdAudio.uplugin
  Source/CrowdAudio/
    CrowdAudio.Build.cs
    Public/     <- the headers
    Private/    <- the .cpp files + CrowdAudioModule.cpp
```

Do the move as **two separate commits**, so git can follow the files:
1. Only `git mv` the files, with no edits.
2. Everything else: macros, `Build.cs`, redirects, `.uproject`.

That way, branches that still change the old paths merge cleanly.

`Plugins/**/Binaries` and `Plugins/**/Intermediate` are already in `.gitignore`.

### 2. `CrowdAudio.uplugin`

```json
{
  "FileVersion": 3,
  "Version": 1,
  "VersionName": "1.0",
  "FriendlyName": "Crowd Audio",
  "Description": "Ambient crowd sound driven by how many Mass agents are near the camera.",
  "Category": "CrowdCrush",
  "CanContainContent": false,
  "Modules": [
    { "Name": "CrowdAudio", "Type": "Runtime", "LoadingPhase": "Default" }
  ],
  "Plugins": [
    { "Name": "MassGameplay", "Enabled": true }
  ]
}
```

- **`Type`**: use `Runtime` for everything that has to be in the `.exe`, which is all five plugins. `Editor`
  modules are left out of a packaged build.
- **`"Plugins"`** lists every engine or project plugin whose modules this plugin uses. Leaving one out produces
  a UBT warning ("does not list plugin ... as a dependency"). LayoutEditor lists the other four, `ImGui`,
  `glTFRuntime`, `MassGameplay` and `MassAI`.

### 3. `CrowdAudio.Build.cs`

```csharp
using UnrealBuildTool;

public class CrowdAudio : ModuleRules
{
	public CrowdAudio(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "DeveloperSettings", "MassEntity", "MassCommon"
		});
	}
}
```

- **Public vs private**: put a module in `Public` only if this plugin's *headers* include it. If only the
  `.cpp` files use it, it goes in `PrivateDependencyModuleNames`.
- **Starting point**: copy the relevant entries from the closest existing plugin's `Build.cs`. A missing module shows up in the build
  as `cannot open include file` or `unresolved external symbol`.
- **Trim `Gam300.Build.cs` afterwards.** Add each new plugin module that `Gam300` (the tests)
  still includes, and remove the engine modules only the moved code needed. For example, `DeveloperSettings` was
  only there for the audio settings.

### 4. Module file: `Private/CrowdAudioModule.cpp`

```cpp
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, CrowdAudio)
```

### 5. Export macro

In the moved headers, replace `GAM300_API` with `CROWDAUDIO_API`. The macro is the module name in capitals plus
`_API`, so the others are `CROWDSIM_API`, `CROWDANALYTICS_API` and `LAYOUTEDITOR_API`.

### 6. Redirects

See [Redirects](#redirects). Without them, levels and Blueprints lose their actors and parent classes.

### 7. Enable the plugin in `Gam300.uproject`

```json
{ "Name": "CrowdAudio", "Enabled": true }
```

- Plugins in the project's `Plugins` folder may also load without this entry, but listing them makes it clear
  what the project uses.
- After any merge that touches this file, check the `"Plugins"` list: git has silently merged two entries into
  one object with duplicate `"Name"` keys before, which makes UBT fail.
- Remove the `AdditionalDependencies` entries of the `Gam300` module (`AIModule`, `NavigationSystem`, ...) that
  only the moved code needed.

### 8. Build with the editor closed

Live Coding can't add modules. Close every Unreal Editor, then run `BuildProject.bat`. If Visual Studio doesn't
list the new files, right-click `Gam300.uproject` → *Generate Visual Studio project files*.

## Redirects

Saved assets refer to C++ types by module path, e.g. `/Script/Gam300.CrowdSpawner`. After a type moves to
another module, that path no longer exists. A redirect tells the engine where it went. Add the redirects in
`Config/DefaultEngine.ini` **in the same commit as the move, before anyone opens the editor**:

```ini
[CoreRedirects]
; Classes: name without the U / A prefix
+ClassRedirects=(OldName="/Script/Gam300.CrowdSpawner",NewName="/Script/CrowdSim.CrowdSpawner")
; Structs: name without the F prefix
+StructRedirects=(OldName="/Script/Gam300.CrowdAgentFragment",NewName="/Script/CrowdSim.CrowdAgentFragment")
; Enums: name as written (E prefix kept)
+EnumRedirects=(OldName="/Script/Gam300.EHeatmapMode",NewName="/Script/CrowdAnalytics.EHeatmapMode")
```

What referenced these types on 2026-11-01:
- **Placed in levels** (`Prototype1`, `Prototype2`, `MetaAudio`, `testCrowd`, external actors): `CrowdSpawner`,
  `SpawnerWaypoint`, `DensityHeatmap`, `ThroughputTrigger`, `Waypoint`, `NavmeshCallbackGenerator` (`Prototype2`).
  `/Game/OSM/StationMap` places `OsmMapActor` and `StationMarker`.
- **Blueprints and data assets**: `waypointbp` (child of `AWaypoint`), `spawnerwaypointbp` (child of `ASpawnerWaypoint`),
  `DA_CrowdAgent` (`UCrowdAgentTrait`), `ST_Crowd` (the StateTree tasks), and the menu: `BP_MainMenuGameMode`
  (`AMainMenuGameMode`), `WBP_MainMenu` (`UMainMenuWidget`), `WBP_ProjectCard` (`UProjectCardWidget`).
  `SpawnerWaypoint`'s step list (`FControllerEntry`) stores controller fragment struct paths
  (`/Script/Gam300.ControllerFloorFragment` ...), so those structs need `StructRedirects` too.

Add a redirect for **every** reflected type that moves, not just the ones above, because teammates' branches may
use others. As of 2026-11-01:

| Plugin | Classes (`ClassRedirects`) | Structs (`StructRedirects`) | Enums (`EnumRedirects`) |
|---|---|---|---|
| CrowdSim | `CrowdAgentProcessor`, `CrowdAgentTrait`, `CrowdCollisionProcessor`, `CrowdGroundProcessor`, `CrowdSettingsSubsystem`, `CrowdSimulationSubsystem`, `CrowdSpawner`, `BaseWaypoint`, `Waypoint`, `SpawnerWaypoint`, `WaypointHandlerSubsystem`, `BaseControllerProcessor`, `ControllerFloorProcessor`, `ControllerEndProcessor`, `ControllerLoopProcessor`, `ControllerQueueProcessor`, `NavmeshCallbackGenerator` | `CrowdAgentFragment`, `CrowdSettings`, `ControllerEntry`, `ControllerBaseFragment`, `ControllerFloorFragment`, `ControllerEndFragment`, `ControllerLoopFragment`, `ControllerQueueFragment`, `ControllerIndexFragment`, `ControllerStorageFragment`, `ChooseWaypointTask`, `ChooseWaypointInstanceData`, `DespawnCrowdTask`, `DespawnCrowdInstanceData` | `EControllerNameMode` |
| CrowdAnalytics | `DensityHeatmap`, `ThroughputTrigger`, `ThroughputAgentProxyComponent`, `ThroughputAgentProxyPool`, `ThroughputAgentProxyProcessor` | | `EHeatmapMode`, `EHeatmapColorScale` |
| CrowdAudio | `CrowdAudioProcessor`, `CrowdAudioSettings`, `CrowdAudioSubsystem` | | `ECrowdAudioVoiceMode` |
| StationMap | `OsmMapActor`, `StationMarker`, `StationBrowserPawn`, `StationBrowserController`, `StationBrowserGameMode`, `StationBrowserSubsystem`, `StationMapSettings` | `StationMapEntry` | |
| LayoutEditor | `ImGuiSystem`, `LayoutEditorSystem`, `ProjectSystem`, `ModelImportSubsystem`, `MainMenuWidget`, `ProjectCardWidget`, `MainMenuGameMode`, `MainMenuPlayerController`, `RuntimeHeatmapSubsystem`, `RuntimeNavigationSubsystem` | `LayoutObjectType`, `LayoutObject`, `LayoutSaveStep`, `LayoutSaveObject`, `LayoutSaveModel`, `LayoutSaveFile`, `ProjectManifest`, `ProjectInfo`, `ProjectListFile` | |

Rules:
- **Keep the redirects permanently.** They cost almost nothing, and branches or levels saved before the move
  keep loading. Resaving every World Partition actor to drop them isn't worth it.
- **Redirects don't cover config sections.** Rename those by hand in `DefaultGame.ini`:
  `[/Script/Gam300.CrowdAudioSettings]` → `[/Script/CrowdAudio.CrowdAudioSettings]` (otherwise the audio settings
  silently fall back to their defaults) and `[/Script/Gam300.StationMapSettings]` →
  `[/Script/StationMap.StationMapSettings]` (otherwise the map silently has no stations). Also search `Config/`
  for any other `/Script/Gam300.` section. If someone has saved Mass Processor CDO tunables by then, they are
  keyed by class path too.
- **Existing property redirects**: `DefaultEngine.ini` renames `/Script/Gam300.CrowdSpawner.WanderRadius` to
  `SpawnRadius`. When `CrowdSpawner` moves, add the same line with `/Script/CrowdSim.` paths next to it rather
  than relying on redirects chaining.
- **Leave the `ActiveGameNameRedirects` lines in `DefaultEngine.ini`** (`TP_Blank` → `Gam300`). They're
  unrelated.
- **JSON layout files store a few type paths** (the stations in `StationLayouts/`, user projects). Objects are stored by type name (`"Wall"`), but since version 7 a spawner's `Steps` store `/Script/Gam300.Controller*Fragment` paths and their target's class path (an `ABaseWaypoint` subclass, e.g. `/Script/Gam300.SpawnerWaypoint`). `LoadObject`/`LoadClass` only follow *package* redirects, not class/struct redirects (those are applied when assets resolve their imports), so `FromSaveStep` (`LayoutSaveLoad.cpp`) runs each path through `FCoreRedirects::GetRedirectedName` first; without that, or without the redirects above, old layouts' steps are left out on load (found when CrowdSim moved). `CrowdCrush.Projects.StationLayoutsLoad` checks that every station loads all its steps and step targets, and that they find their waypoints; `CrowdCrush.Layout.SaveLoad.SpawnerRoundTrip` loads a `/Script/Gam300.ControllerEndFragment` step. The other direction doesn't work: a build from before the move can't load the new paths, so the layout version went to 8 and such builds refuse new files ("saved by a newer version") instead of loading spawners without steps and losing them on the next save. Any other code that loads a saved type path by string needs the same treatment.

## Project-specific gotchas

- **Hard-coded `/Game/...` paths in C++**:
  - `DensityHeatmap.cpp` → `/Game/Heatmap/M_DensityHeatmap`
  - `ThroughputTrigger.cpp` → `/Game/CrowdCrush/M_ThroughputTint`
  - `ImGuiSystem.cpp` → `/Game/CrowdCrush/M_SelectionOutline`
  - `LayoutEditorSystem.cpp` → `/Game/CustomBlueprints/waypointbp` and `/Game/CustomBlueprints/spawnerwaypointbp`
  - `CrowdSpawnerMarker.cpp` (both spawners) → `/Game/Mass/Config/DA_CrowdAgent` (loaded in BeginPlay), and the throughput gate's `/Game/CrowdCrush/M_ThroughputTint` for the marker disc. If that material moves into CrowdAnalytics, give CrowdSim its own copy: CrowdSim must not depend on CrowdAnalytics.
  - `StationMarker.cpp` → `/Game/CrowdCrush/M_ThroughputTint`
  - `RuntimeHeatmapSubsystem.cpp` → `/Game/Heatmap/M_DensityHeatmap`
  - `ConfigStore.cpp` → `/Game/Mass/Config` (scans it for `DA_` entity configs)
  - `ProjectSystem.cpp` → `/Game/CrowdCrush/MainMenu` and the empty levels `/Game/CrowdCrush/EmptyStationOpenWorldNoPartition` (every station and new project opens on it) and `/Game/CrowdCrush/EmptyStationOpenWorld`

  They keep working after the move, but then the plugins only work inside this project. Leave them at first.
  If you want the plugins to be self-contained later, there are two options:
  - **Move the asset into the plugin.** Set `"CanContainContent": true` in its `.uplugin`; the path becomes
    `/CrowdAnalytics/...`. Move assets with the editor open so it leaves redirectors behind, and re-check the
    cook. `CrowdCrushTests.cpp` (the "assets load" test) also lists these paths, so update it.
  - **Make the path a setting**, either a `UDeveloperSettings` property or a property on the actor.
- **ImGui icon font**: `ImGuiTheme::GetIconFontPath` uses the project's `Content/UI/Fonts`, staged by `DirectoriesToAlwaysStageAsNonUFS`. If the font moves into LayoutEditor's `Content`, point it at `IPluginManager::Get().FindPlugin(...)->GetContentDir()` and stage that folder. `ImGuiTheme`'s free functions and `extern` colours need `LAYOUTEDITOR_API` for the `Gam300` test to link.
- **Cooking**: `DirectoriesToAlwaysCook` has `/Game/Audio` (the audio's soft reference), `/Game/CustomBlueprints`
  (`waypointbp`/`spawnerwaypointbp`, loaded by path) and `/Game/Mass/Config` (`DA_CrowdAgent`, loaded by path). If
  these move into a plugin, add the plugin's content folder there instead.
- **Staging station layouts**: `LayoutEditor.Build.cs` stages `$(ProjectDir)/StationLayouts/...` as NonUFS
  (`RuntimeDependencies`, moved there from `Gam300.Build.cs`; `$(ProjectDir)` because the layouts are project data,
  not plugin data), and `FLayoutSaveLoad::GetTeamLayoutDirectory` reads that folder. Keep the two in step.
- **`ThroughputTrigger.h` has `friend struct FThroughputTriggerTestAccess`** for the tests. That still works
  from `Gam300`, because the whole class is exported with the API macro.
- **Mass processors and subsystems register themselves** from whatever module they're in. Nothing else needs
  wiring up.

## Order and checks

*Historical: the order used on 2026-11-01. The checklist is still the one to use after moving a type.*

1. **CrowdAudio first, as a pilot.** No level or Blueprint references it, only the config section, so it
   exercises the whole process with the least risk.
2. **CrowdAnalytics**: the heatmap and throughput actors placed in levels.
3. **CrowdSim**: the most referenced (`waypointbp`, `DA_CrowdAgent`, spawners in every level).
4. **StationMap**: `/Game/OSM/StationMap` places its actors; its settings hold the station list.
5. **LayoutEditor**: depends on all four.

Commit after each plugin and check:
- [ ] `BuildProject.bat` succeeds, with no new warnings about missing plugin dependencies.
- [ ] The editor opens. Search the Output Log for `Unable to find class`, `Failed to load /Script/Gam300` and
      `CoreRedirect`.
- [ ] `Prototype1` and `MetaAudio` open with their spawner, heatmap, throughput plane and waypoints intact, and
      the crowd walks in PIE.
- [ ] `waypointbp` and `DA_CrowdAgent` open without "parent class missing" errors.
- [ ] `Automation RunTests CrowdCrush` passes.
- [ ] At the end, package the `.exe` once (command in `CLAUDE.md`) and check the crowd, layout editor, heatmap,
      throughput counter and audio.

## Adding features

Moved to **[PluginDevelopment.md](PluginDevelopment.md)**: changing an existing plugin, making a new one, moving or
renaming types, and the build/test checklist.
