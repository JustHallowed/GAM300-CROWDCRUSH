# CrowdCrush — UX review (2026-11-24)

## Context
A full UX review of the whole app: flow, intuitiveness and wording, from launch to the report. The review was done by reading the code (menu, ImGui editor, simulation bar, replay, report, station map, floorplan import, heatmap). The crowdcrush/unreal MCP servers were down, so nothing was clicked through live; items marked *(inferred)* need a quick PIE check. Paths are relative to `Plugins/LayoutEditor/Source/LayoutEditor/Private/` unless stated.

**Overall:** the features are deep and the wording is mostly careful, and the per-feature empty states and error messages are good (report, floorplan import, replay load). The weak spots are cross-cutting:
1. Safety: lost work without a prompt.
2. Discoverability: hidden keys, no help, jargon.
3. Controls that do nothing or say the wrong thing.
4. No feedback during long or automatic operations.

---

## Review findings (by severity)

**Status (2026-11-24):** all P0 and P1 findings (#1–15) are fixed on branch `ux-p0-p1`: confirm prompts and unsaved-change tracking, the recording-cut notice, Crowd Settings without the dead sliders, Esc, Help → Controls, the gizmo mode chip, the panel focus fix, the placement ghost and Shift+click, renaming points, Edit → Duplicate / Delete / Select all, the multi-select note, and the start menu's texts. Not yet checked in PIE or the `.exe`. P2 and P3 are still open.

### P0 — data loss / broken trust
| # | Finding | Evidence |
|---|---|---|
| 1 | **Back to Menu discards the layout with no prompt**. Exit, Back to Map, New Project and Open Recent all ask first, and Getting Started points users at Back to Menu. | `ImGuiSystem.cpp:1085` ("Unsaved changes are lost, like Exit"), top bar `:808`, File `:906` |
| 2 | **Revert to team layout** deletes the user's copy with no prompt. | `ImGuiSystem.cpp:897`, `ProjectSystem.cpp:246` |
| 3 | **Restart Simulation** wipes the recording, heatmaps and gate counts in one click, with no prompt or tooltip. | `ImGuiSystem.cpp:2238`, `LayoutSimulation.cpp:10-33` |
| 4 | **Editing during Run from Here / a guided run silently cuts the recording.** The warning is only in a tooltip, and the status quietly switches to "Recording". | `ImGuiSystem.cpp:2234, 2304`; `CrowdReplaySubsystem.cpp:528, 722` |
| 5 | **Save/Load window: Load and Overwrite** (layouts and replays) act at once, with no prompt. | `ImGuiSystem.cpp:3091-3103`, `ImGuiReplay.cpp:343, 358` |
| 6 | **Four of the five Crowd sliders do nothing**: Walking speed, Waiting time, Arrival spread, Lane spread. Only the disabled processors read them, yet their tooltips promise effects ("Applies from their next arrival"). | `ImGuiSystem.cpp:2394-2404`, `CrowdAgentProcessor.cpp:43`, `ControllerFloorProcessor.cpp:32` |
| 7 | **No dirty tracking.** Every warning says "Unsaved changes will be lost", even right after a save, so users learn to click through it. No `*` on Save, no "Save and exit" button. | grep: no dirty flag in LayoutEditor |

### P1 — discoverability and input
| # | Finding | Evidence |
|---|---|---|
| 8 | **Cancel is the backtick key**; Esc is commented out. Right-click doesn't cancel either. | `ImGuiSystem.cpp:1209` |
| 9 | **Shortcuts listed nowhere**: R (gizmo mode), 1, 3, `, Delete, M, Ctrl+Shift+Z, Ctrl+click. There is no Help menu and no keybinding card. The gizmo mode isn't shown on screen. | `ImGuiSystem.cpp:1169-1217`; BP_CCPawn |
| 10 | **Camera focus trap**: after clicking any panel, WASD/R/arrows go to ImGui keyboard navigation and the camera stops until the 3D view is clicked. Nothing shows where focus is. Key-ups swallowed over a panel may leave the camera drifting *(inferred)*. | `ImGuiContext.cpp:334` NavEnableKeyboard + `SImGuiOverlay.cpp:124,146` |
| 11 | **No placement preview.** No ghost, no rotate-before-place, placing ends after one click (3 repeats it, and only a grey hint says so). | `ImGuiSystem.cpp:1245-1257, 1407` |
| 12 | **Point names can't be renamed.** They are auto names like `Waypoint_3`, yet spawner steps target points by name. | `WaypointHandlerSubsystem.cpp:164`, `ImGuiSystem.cpp:1912` |
| 13 | **Edit menu lacks Delete / Duplicate / Select all**, and has no Ctrl+D / Ctrl+A. Copy gives no feedback on success. | `ImGuiSystem.cpp:945-961` |
| 14 | **Multi-select hides the property sections with no message.** | `ImGuiSystem.cpp:1447, 1507` |
| 15 | **Help/onboarding is thin**: Getting Started has 4 lines. It names a "Place panel" (the panel is "Place / Edit"), "waypoints and a crowd spawner" (the UI says Start/End Point) and "Press Play" (the button is "Run Simulation"). It never mentions the Station Map. "Watch Tutorial" leads nowhere. "Slogan for app" / "explanation of what…" placeholders are likely visible on Home *(check WBP_MainMenu)*. "Past Simulation Reports" is never filled. | `MainMenuWidget.cpp:57`, WBP_MainMenu |

### P2 — wording, jargon, consistency
| # | Finding | Evidence |
|---|---|---|
| 16 | **Jargon in user labels**: "Fruin", "LOS", "Reset to Fruin", "pass depth", "Defiance (personality)", "Cumulative". The **Entity Config / Avoidance** panel shows raw Mass tuning in **cm** with no tooltips, in Shipping. | `ImGuiHeatmap.cpp:312, 348`; `ImGuiSystem.cpp:744, 1871, 2414-2476` |
| 17 | **"Level" means three things**: a floor, a level of service, and the Level object type. | `ImGuiHeatmap.cpp:5` |
| 18 | **Same thing, two names**: Spawner (Start Point) vs Start Point; Sets vs "Sets / Groups"; "Back to menu" vs "Back to Menu"; "Edit Selected Block" heads gates, zones and areas too; "Crowd & Ambient Settings" has nothing ambient in it. | `ImGuiSystem.cpp:141, 1442, 2041, 487`; `StationBrowserSubsystem.cpp:322` |
| 19 | **Gantries show the "Lane zone" heading and a meaningless Belt speed.** | `ImGuiSystem.cpp:1875` (no gantry check) |
| 20 | **Rotation boxes have no unit** (degrees), are labelled X/Y/Z for roll/pitch/yaw, and silently clamp pitch to ±90. Number fields clamp silently elsewhere too. | `ImGuiSystem.cpp:1627-1643`, `LayoutEditorSystem.cpp:502` |
| 21 | **Old Loop/Queue steps show their struct name** ("ControllerLoopFragment"). | `ImGuiSystem.cpp:456` |
| 22 | **Error messages written for developers**, with full paths: "no %s.json in %s", "No Mass in this world", "nothing opens stations (no project system)". | `ProjectSystem.cpp:167`, `CrowdReplaySubsystem.cpp:543`, `StationBrowserSubsystem.cpp:230` |
| 23 | **Congestion filter**: unticking every level shows all of them; there's no reason given for offering only D–F; its tooltip is dense jargon. | `ImGuiReplay.cpp:205-284` |
| 24 | **Project card "Remove"** gives no hint that it only removes the entry from the list and doesn't delete the files. | `ProjectCardWidget.cpp:15, 70` |

### P3 — feedback and polish
| # | Finding | Evidence |
|---|---|---|
| 25 | **No heatmap legend in the 3D view** (A–F colours and meanings). Gradient mode has no colour bar. Gate labels are bare numbers. | `ImGuiHeatmap.cpp`, `ThroughputTrigger.cpp:435` |
| 26 | **No progress or status** for the navmesh build (spawners wait silently), model import or wall generation (both synchronous). "Nothing placed: nowhere to walk" is only a code comment or log line. | `RuntimeNavigationSubsystem.cpp:52, 111`, `ModelImportSubsystem.cpp:235`, `ImGuiSiteImport.cpp:201` |
| 27 | **No loading feedback** when opening a station, project, map or menu (synchronous OpenLevel). | StationMap / ProjectSystem |
| 28 | **Grey map stations** do nothing when clicked. The Station Map button fails silently if its level isn't set. | `StationMarker.cpp:207`, `MainMenuWidget.cpp:225` |
| 29 | **The top-bar status lasts 4 s** and is the only sign a save worked; long messages are clipped. Seek warnings are just an icon. Replay success messages are muted grey. | `ImGuiSystem.cpp:91, 784, 2314` |
| 30 | **The mode is shown only as small text** at the end of the simulation bar (live / past / guided / replay), and three of those states share the warning colour. A throttled speed ("4x (2.3x)") isn't highlighted. | `ImGuiSystem.cpp:2297-2351` |
| 31 | **Report order**: the LOS legend (§11) comes after sections that use it; §18/§19 come after the Conclusion. Export has no folder choice and no "Open folder". Jumping to a problem area folds the window unexpectedly. | `ImGuiReport.cpp:996-1015, 235, 305` |
| 32 | **Replays dialog**: no delete or rename, no length or date shown, no browsing outside the folder. An unknown track is only logged. | `ImGuiReplay.cpp:317-386`, `CrowdReplaySubsystem.cpp:1163` |
| 33 | **The layout agent can't be seen in the app**: no indicator that it is running or changing things. | `LayoutAgentServer.cpp` |

---

## Fix plan (phases A and B done 2026-11-24; C and D not started)

**Phase A — safety (P0).** All in LayoutEditor, reusing the existing confirm popup pattern (the "Exit?" modal at `ImGuiSystem.cpp:2122-2131` and the Open Recent confirm at `:2184`):
- Route Back to Menu and Revert through the same confirm modal.
- Add confirm modals to Restart, Load, Overwrite and Reset counts. For replays, the modal says how much recording is lost.
- Recording cut (#4): when `BranchRecordingAt` drops future samples, raise a status message, "Recording cut at m:ss (later part discarded)". Add the message in LayoutEditor where it already polls the guided run, so CrowdReplay stays UI-free.
- Dirty tracking (#7): `ULayoutUndoRedoSystem` already sees every change, so add a "change count at last save" there and expose `HasUnsavedChanges()`. Show `*` on Save and skip the prompts when the layout is clean. Add a "Save and …" button to the modals.
- Dead sliders (#6): remove Walking speed, Waiting time, Arrival spread and Lane spread from the panel (leave the settings in code for the disabled processors). Say on Personal space that it only applies to agents without a profile. Rename the panel "Crowd Settings".

**Phase B — input and discoverability (P1).**
- Esc cancels; keep backtick as an alias. Right-click cancels placing.
- Add a Help menu with a "Controls" window listing every key, and a small gizmo-mode chip (Move/Rotate/Scale) next to World/Local.
- Focus trap: clear ImGui focus when the mouse enters the 3D view or presses RMB/WASD with no text input active. Or drop `NavEnableKeyboard`, since keyboard panel navigation isn't needed.
- Add a Name field for waypoints and spawners: it writes `WaypointName` through the subsystem and updates steps that target the old name, as an undoable `RecordChange`.
- Edit menu: Delete, Duplicate (Ctrl+D, reusing the clipboard), Select all. Show a "Copied N objects" status.
- Multi-select: show "Select one object to edit its settings" in the hidden sections.
- Getting Started: fix the names, add the Station Map and the key controls. Fill or hide the Home placeholders and "Past Simulation Reports". Hide "Watch Tutorial" until a video exists.

**Phase C — wording (P2).** Pure label and tooltip pass:
- Plain-language labels with the technical term in the tooltip ("Crowd comfort (Fruin LOS)").
- Move Entity Config / Avoidance under a `#if !UE_BUILD_SHIPPING` "Advanced" header, and convert its fields to m.
- Unify names: Start Point / End Point everywhere, "Groups" vs "Sets", "Back to Menu", and the "Edit Selected" heading.
- Hide Belt speed and the "Lane zone" heading for gantries.
- Rotation (°), and say Roll/Pitch/Yaw.
- Show "Unsupported step" for Loop/Queue steps.
- Rewrite the developer-facing errors.
- Congestion filter: "Show: D E F" toggles, with none ticked meaning none.

**Phase D — feedback (P3).**
- A heatmap legend overlay (A–F swatches and meaning, or a gradient bar) while a heatmap is shown.
- A status chip in the simulation bar for "Building walkable area…" and "Nothing to walk on: place a waypoint".
- A loading overlay before OpenLevel.
- A toast on clicking a grey station ("No simulation for X yet").
- A longer status time with a log/history dropdown.
- A coloured mode badge in the simulation bar, and the throttled speed shown in the warning colour.
- Report: move §11 up and §18/§19 before the conclusion, and add an "Open folder" button.
- Layout agent: an "AI agent connected" chip.

Every phase is a feature under CLAUDE.md, so each gets the two-reviewer offer. The docs to update are LayoutEditor.md, CrowdReplay.md and CrowdReport.md.

## Verification
- Build `Gam300Editor`; run the `CrowdCrush` automation tests (230 should pass).
- PIE checklist:
  - Every destructive action asks, and doesn't ask when the layout is clean.
  - Esc cancels placing.
  - WASD works after clicking a panel then the 3D view.
  - Renaming a point updates the steps, and undo restores both.
  - Editing during a guided run shows the cut message.
  - The legend appears with the heatmap.
- Package with `PackageProject.bat` Development and repeat the menu → station → place → run → report → Back to Menu flow in the `.exe`.
- Check the *(inferred)* items first: the visible Home placeholders and the drifting camera after a key-up over a panel.
