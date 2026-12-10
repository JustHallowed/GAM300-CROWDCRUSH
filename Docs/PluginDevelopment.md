# Developing features as plugins

How to work on CrowdCrush's C++ now that it lives in plugins (since 2026-11-01): changing an existing feature,
adding a new plugin, and what to watch for. How the code got here: [PluginMigration.md](PluginMigration.md).

- [Where the code is](#where-the-code-is)
- [Changing an existing feature](#changing-an-existing-feature)
- [Making a new plugin](#making-a-new-plugin)
- [Moving or renaming a type](#moving-or-renaming-a-type)
- [Build, test, commit](#build-test-commit)
- [Errors and what they mean](#errors-and-what-they-mean)

## Where the code is

```
Plugins/
  CrowdSim/        agents, spawners and their steps, waypoints, crowd settings, play/pause
  CrowdHeatmap/    density heatmap, density probe, congestion (breach) scanning
  CrowdAnalytics/  throughput gate
  CrowdAudio/      crowd ambience, footsteps, space reverb
  StationMap/      OSM street map, station markers, station browser
  SiteImport/      floorplans to walls: occupancy grid, wall boxes; no UI
  CrowdReplay/     recording, replay timeline (scrub, run on from the past), replay files
  CrowdReport/     pedestrian flow analysis report from a recording (probes only), HTML export; no UI (Docs/CrowdReport.md)
  LayoutEditor/    layout editor, save/load, projects + start menu, model import, ImGui panels,
                   runtime navmesh/heatmap subsystems, the layout and heatmap replay tracks,
                   congestion markers on the timeline
  LayoutAgent/     MCP server in the game: an AI agent builds and tests layouts (Docs/LayoutAgent.md)
  ImGui/, glTFRuntime/   third-party, don't edit
Source/Gam300/     the game module: Gam300.cpp and the CrowdCrush.* automation tests only
```

Each of our plugins has the same shape:

```
Plugins/<Name>/
  <Name>.uplugin                  descriptor: module list, the engine/project plugins it uses
  Source/<Name>/
    <Name>.Build.cs               module dependencies
    Public/                       headers other modules may include
    Private/                      .cpp files (+ <Name>Module.cpp), private headers
```

**Dependencies go one way:**

```
CrowdAudio  CrowdHeatmap  CrowdAnalytics  CrowdSim  StationMap  SiteImport    base plugins: nothing of ours
     ↑           ↑              ↑            ↑          ↑          ↑
     │           │              │       CrowdReplay     │          │          CrowdReplay → CrowdSim
     │           │              │            ↑          │          │
     │           ├─────── CrowdReport ───────┤          │          │          CrowdReport → CrowdHeatmap, CrowdReplay
     │           │              │            ↑          │          │
     └───────────┴──────── LayoutEditor ─────┴──────────┴──────────┘          LayoutEditor → all eight
                                ↑
                           LayoutAgent                                        LayoutAgent → LayoutEditor, CrowdSim, CrowdHeatmap, CrowdAnalytics, CrowdReplay, SiteImport, CrowdReport

Gam300 (tests) depends on all ten
```

LayoutAgent sits on top: it drives the layout editor for an AI agent, and nothing includes it except the tests.
LayoutEditor may include any of the other eight (not LayoutAgent). CrowdReplay sits in between: it records and restores
CrowdSim's agents, so it includes CrowdSim only; anything else in a replay is an `IReplayTrack` LayoutEditor registers
(the layout track, the heatmap track), and the timeline's markers are generic spans LayoutEditor fills (congestion from
CrowdHeatmap's probe). CrowdReport (2026-11-22) is another in-between plugin: it builds the analysis report from a
recording with CrowdHeatmap's probes, with no world or UI; LayoutEditor feeds it and shows it. The six base plugins (CrowdAudio, CrowdHeatmap, CrowdAnalytics, CrowdSim, StationMap, SiteImport)
include nothing of ours — not LayoutEditor, not CrowdReplay, not each other. Unreal refuses circular module dependencies, so a wrong include fails
the build.

## Changing an existing feature

### Which plugin?

Put code where its feature lives, not where it's convenient. Ask "would this still make sense if LayoutEditor
didn't exist?" — if yes, it belongs in one of the lower eight (the six base plugins, CrowdReplay or CrowdReport). Examples:

| Change | Plugin |
|---|---|
| New agent behaviour, step type, processor, spawner option | CrowdSim |
| New measurement (e.g. queue length, dwell time) | CrowdAnalytics |
| Anything about density: the heatmap, the probe, density thresholds | CrowdHeatmap |
| A panel, button or save-file field for any of the above | LayoutEditor |
| New sound behaviour | CrowdAudio |

A feature usually splits like that: the simulation part in a lower plugin, its editor UI and saving in
LayoutEditor.

### Adding files

1. Header in `Plugins/<Name>/Source/<Name>/Public/`, `.cpp` in `Private/`. A header only that plugin uses can go in
   `Private/` (e.g. `LayoutEditor/Private/MenuWidgets.h`).
2. Export what other modules use with the plugin's API macro: `CROWDSIM_API`, `CROWDANALYTICS_API`,
   `CROWDHEATMAP_API`, `CROWDAUDIO_API`, `STATIONMAP_API`, `SITEIMPORT_API`, `CROWDREPLAY_API`, `LAYOUTEDITOR_API`,
   `LAYOUTAGENT_API` (module name in capitals + `_API`; never `GAM300_API`).
   - `UCLASS`/`USTRUCT` types: `class CROWDSIM_API UMyThing`.
   - **Plain structs and free functions used from another module need it too** — including from the tests in
     `Gam300`. Without it the build fails at the link step (`LNK2019 unresolved external symbol`). Examples
     already in the code: the `Controller*Fragment` structs, `FOsmMeshSection`, the `ImGuiTheme` functions.
   - Header-only `inline` code (e.g. `FolderUtils.h`) needs nothing.
3. Live Coding picks up `.cpp` changes in an existing plugin as before. New `UPROPERTY`/`USTRUCT` fields, new
   `UFUNCTION`s, new files or new module dependencies need a full build with the editor closed.

### Using an engine module

Find the module that has the header (search the engine folder for the header name; its folder under `Source/` is
the module name), then:

1. Add it to the plugin's `Build.cs`:
   - `PublicDependencyModuleNames` if one of the plugin's **public headers** includes it,
   - otherwise `PrivateDependencyModuleNames` (most cases).
   Keep the comment above the list saying what each module is for.
2. If the module comes from an **engine plugin** (e.g. `MassCommon` is in MassGameplay, `MassNavigation` in MassAI,
   `StateTreeModule` in StateTree, `SQLiteCore` in SQLiteCore), also add that plugin to the `.uplugin`'s
   `"Plugins"` list. Missing it gives the UBT warning *"does not list plugin ... as a dependency"*.

Don't rely on getting a module "for free" through another one. The editor build often hides a missing dependency
that the packaged game then fails on (StationMap needed `InputCore` for `EKeys`; nothing showed it until its own
build).

### Using another of our plugins

Only in the direction of the arrows above (in practice: LayoutEditor using one of the other five).

1. `#include` its public header in a `.cpp` if you can, not in a public header.
2. Add its module to `PrivateDependencyModuleNames` in your `Build.cs` (`PublicDependencyModuleNames` only if
   your public headers include its headers).
3. Add it to your `.uplugin`'s `"Plugins"` list.

If a lower plugin seems to need another (e.g. CrowdAnalytics wanting a CrowdSim type), first try to avoid it:
read what you need through Mass fragments that both see, or put the code that combines them in LayoutEditor. If
it's really needed, add the dependency, check it can't form a cycle, and update the diagram here and in
`CLAUDE.md`.

### Settings, assets and files

- **A `UDeveloperSettings` class** saves to `[/Script/<Module>.<Class>]` in its config file, e.g.
  `[/Script/CrowdAudio.CrowdAudioSettings]` in `DefaultGame.ini`.
- **Asset paths:** don't hard-code new `/Game/...` paths in C++. Use a `UPROPERTY` (on the actor or a settings
  class) so a Blueprint or the project settings choose the asset. Assets loaded only by path must be cooked:
  check `DirectoriesToAlwaysCook` in `DefaultGame.ini`. The existing hard-coded paths are listed in
  [PluginMigration.md](PluginMigration.md#project-specific-gotchas).
- **Plugin content:** our plugins have `"CanContainContent": false`; assets stay in `/Game`. If a plugin should
  carry its own assets, set it to `true` and they live under `/<PluginName>/...`.
- **Loose files** for the `.exe` (like `StationLayouts/`): `RuntimeDependencies.Add(...)` in the plugin's
  `Build.cs` (see `LayoutEditor.Build.cs`) or `DirectoriesToAlwaysStageAsNonUFS` in `DefaultGame.ini`.

### Tests

The tests stay in `Source/Gam300/Private/Tests/CrowdCrushTests.cpp`, named `CrowdCrush.*` (CI runs
`Automation RunTests CrowdCrush`). A test for a new plugin's code needs:
- the plugin's module in `Source/Gam300/Gam300.Build.cs`,
- any engine module the **test itself** calls (e.g. the tests list `ImGui` because they create an ImGui context),
- the API macro on whatever plain struct or function the test calls.

## Making a new plugin

When a feature fits none of the ten, give it its own plugin (e.g. a future *Evacuation*; CrowdReplay and SiteImport were
made this way). Decide its place in the diagram first: what it needs, and who will need it.

### 1. Files

Copy the shape of the closest existing plugin. For a plugin called `Evacuation`:

`Plugins/Evacuation/Evacuation.uplugin`:
```json
{
	"FileVersion": 3,
	"Version": 1,
	"VersionName": "1.0",
	"FriendlyName": "Evacuation",
	"Description": "One sentence on what the plugin does.",
	"Category": "CrowdCrush",
	"CanContainContent": false,
	"Modules": [
		{
			"Name": "Evacuation",
			"Type": "Runtime",
			"LoadingPhase": "Default"
		}
	],
	"Plugins": [
		{
			"Name": "MassGameplay",
			"Enabled": true
		}
	]
}
```
- `"Type": "Runtime"` — everything we write ships in the `.exe`. `Editor` modules are left out of packaged
  builds; use one only for editor-only tooling, never for a feature.
- `"Plugins"`: every engine or project plugin whose modules it uses, including ours (`"CrowdSim"`, ...).

`Plugins/Evacuation/Source/Evacuation/Evacuation.Build.cs`:
```csharp
using UnrealBuildTool;

public class Evacuation : ModuleRules
{
	public Evacuation(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Used by the public headers: ...
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });

		// Only the .cpp files: ...
		PrivateDependencyModuleNames.AddRange(new string[] { "MassEntity", "MassCommon" });
	}
}
```

`Plugins/Evacuation/Source/Evacuation/Private/EvacuationModule.cpp`:
```cpp
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, Evacuation)
```

Mass processors, subsystems and settings classes register themselves; the module needs no other code.

### 2. Register it

- `Gam300.uproject` → `"Plugins"`: add `{ "Name": "Evacuation", "Enabled": true }`. The file is shared: tell the
  team, and after merges check that list (git has merged two entries into one object with duplicate `"Name"` keys
  before, which stops UBT).
  - Optional for a plugin another of ours lists in its `.uplugin`: project plugins are enabled by default, and the
    dependency enables it too. SiteImport is enabled this way (LayoutEditor lists it), so `Gam300.uproject` wasn't changed.
- `Source/Gam300/Gam300.Build.cs`: add `"Evacuation"` to the plugin list if the tests cover it.
- If LayoutEditor gets UI for it: add it to `LayoutEditor.Build.cs` and `LayoutEditor.uplugin`.

### 3. Build with the editor closed

A new module can't be loaded by Live Coding. Close every Unreal Editor, then build (command below). If Visual
Studio doesn't show the new files, right-click `Gam300.uproject` → *Generate Visual Studio project files*.

### 4. Document it

Add it to the diagram above, the plugin list in `CLAUDE.md` ("Code organisation"), and give it a
`Docs/<Feature>.md` if it has more than a few rules.

## Moving or renaming a type

Saved assets, levels, Blueprints and layout files refer to C++ types as `/Script/<Module>.<Name>`. Moving a
`UCLASS`/`USTRUCT`/`UENUM` to another plugin, or renaming it, breaks those references unless you add a redirect
to `[CoreRedirects]` in `Config/DefaultEngine.ini`, **in the same commit**:

```ini
+ClassRedirects=(OldName="/Script/CrowdSim.OldName",NewName="/Script/CrowdReplay.NewName")    ; U/A prefix dropped
+StructRedirects=(OldName="/Script/CrowdSim.OldFragment",NewName="/Script/CrowdSim.NewFragment") ; F prefix dropped
+EnumRedirects=(OldName="/Script/CrowdSim.EOldEnum",NewName="/Script/CrowdSim.ENewEnum")        ; E prefix kept
+PropertyRedirects=(OldName="/Script/CrowdSim.CrowdSpawner.OldProp",NewName="/Script/CrowdSim.CrowdSpawner.NewProp")
```

Also:
- **Settings classes:** rename their config section by hand (`[/Script/Old.X]` → `[/Script/New.X]`). Redirects
  don't cover config, and a missed section silently resets the settings to defaults.
- **Type paths stored as strings** (layout JSON stores spawner step types and target classes): `LoadObject` and
  `LoadClass` only follow *package* redirects, not class/struct ones. Run the path through
  `FCoreRedirects::GetRedirectedName` first, as `FromSaveStep` in `LayoutSaveLoad.cpp` does.
- **Layout files** whose saved paths change need a version bump in `FLayoutSaveFile::Version`, so older builds
  refuse them instead of loading them half-empty (version 8 was the plugin migration). Agree the number with the
  team; two branches have clashed before.
- Keep redirects permanently. Old branches, levels and user projects still use the old names.
- Don't move teammates' assets or levels to make a rename easier — duplicate instead.

## Build, test, commit

Commands (use the clone's own Windows path):

```powershell
# editor build (editor closed)
& 'C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat' Gam300Editor Win64 Development '-Project=<path>\Gam300.uproject' -WaitMutex
# game target: the packaged .exe's build. Run it after changing dependencies: it links everything into one
# executable, which shows missing modules and includes the editor build hides
& 'C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat' Gam300 Win64 Development '-Project=<path>\Gam300.uproject' -WaitMutex
# tests (editor closed)
& 'C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe' <path>\Gam300.uproject -ExecCmds="Automation RunTests CrowdCrush; Quit" -unattended -nullrhi -nosplash -nopause -stdout -NoSound
```

Before committing a feature:
- [ ] Editor build succeeds without new warnings (look for *"does not list plugin"*).
- [ ] Game target builds, if you touched a `Build.cs`, a `.uplugin` or includes across plugins.
- [ ] All `CrowdCrush.*` tests pass; new behaviour has a test.
- [ ] No include against the dependency arrows (`grep -rn '#include' Plugins/<Lower>/` shows no other plugin's
      headers).
- [ ] Moved or renamed types have redirects; moved settings have their section renamed.
- [ ] The feature review from `CLAUDE.md` (two reviewers) is done.
- [ ] `CLAUDE.md` and the feature's `Docs/` page are up to date.

## Errors and what they mean

| Symptom | Likely cause | Fix |
|---|---|---|
| `cannot open include file 'X.h'` | The module with X.h isn't in `Build.cs` | Add it (public if your public header includes it) |
| `LNK2019 unresolved external symbol` for an engine type | Module missing from `Build.cs` (only included through another module's headers) | Add the module itself |
| `LNK2019 unresolved external symbol` for one of our types | Missing API macro on a plain struct/function | Add `<PLUGIN>_API` |
| *"does not list plugin 'X' as a dependency"* (UBT warning) | Engine plugin not in the `.uplugin` | Add it to `"Plugins"` |
| Circular dependency error | A lower plugin includes LayoutEditor (or the arrows are crossed) | Move the code up into LayoutEditor, or the shared part down |
| *"Unable to find class"*, actor missing from a level, Blueprint "parent class missing" | Type moved/renamed without a redirect | Add the `CoreRedirects` line |
| Settings back to defaults after a move | Config section still has the old module name | Rename the section |
| Layout steps dropped on load (`isn't a step type, left out`) | Saved type path doesn't resolve | Redirect it; load string paths through `FCoreRedirects` |
| One `VerifyImport: Failed to find script package ... '/Script/Gam300'` per session | Old assets still import the old module's package | Harmless; resaving an asset removes it ([details](PluginMigration.md)) |
| Editor fails to start after a merge | `Gam300.uproject` `"Plugins"` merged into duplicate `"Name"` keys | Fix the JSON by hand |
