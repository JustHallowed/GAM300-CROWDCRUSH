# CrowdCrush — UX review (2026-11-24)

## Context
A full UX review of the whole app: flow, intuitiveness and wording, from launch to the report. The review was done by reading the code (menu, ImGui editor, simulation bar, replay, report, station map, floorplan import, heatmap). The crowdcrush/unreal MCP servers were down, so nothing was clicked through live; items marked *(inferred)* need a quick PIE check. Paths are relative to `Plugins/LayoutEditor/Source/LayoutEditor/Private/` unless stated.

**Overall:** the features are deep and the wording is mostly careful, and the per-feature empty states and error messages are good (report, floorplan import, replay load). The weak spots are cross-cutting:
1. Safety: lost work without a prompt *(fixed)*.
2. Discoverability: hidden keys, no help *(fixed)*, jargon.
3. Controls that do nothing or say the wrong thing.
4. No feedback during long or automatic operations.

---

## Review findings (by severity)

**Status (2026-11-25):** the P0 and P1 findings (#1–15: confirm prompts and unsaved-change tracking, the recording-cut notice, the dead Crowd sliders, Esc, Help → Controls, the gizmo mode chip, the panel focus trap, the placement ghost, renaming points, the Edit menu additions, the multi-select note, the start menu's texts) are fixed on branch `ux-p0-p1` and removed from this list; not yet checked in PIE or the `.exe` (see Verification). P2 and P3 are still open; their numbers are kept.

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

## Fix plan (phases A and B, for P0/P1, done 2026-11-24; C and D not started)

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
