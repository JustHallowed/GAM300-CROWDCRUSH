# Crowd simulation requirements and gap analysis

As of 2026-12-14. Checked against branch `stuck-fix-and-analysis` (commit `ca7a87a`).

**Bottom line.** CrowdCrush is strong where crowd tools are usually weak: route choice, queuing at station facilities, many kinds of behaviour, and analysis from replays. It falls short of what the research and standards treat as basics in five areas:

- Walking speed does not slow with density or on stairs.
- There are no trains, no boarding or alighting, and no demand that changes over time.
- There is no evacuation scenario and no check against Singapore's fire code (SCDF's 4 / 6 minute rules).
- Nothing has been validated against published test scenarios or the speed–density curve (the fundamental diagram).
- Many features are proven only by unit tests, never by a run in PIE or the packaged `.exe`.

Of the 12 items in A–F first rated done, **7 hold, all with caveats**. 3 were downgraded and 2 hold only in part. The strict check changed **11 ratings in A–F: 9 down, 2 up.** In G, the replay was also downgraded when that section was split into separate items.

## Contents

1. [Method](#1-method)
2. [Scorecard](#2-scorecard)
3. [A. Agent movement](#a-agent-movement)
4. [B. Behaviour and decisions](#b-behaviour-and-decisions)
5. [C. Transit-station domain](#c-transit-station-domain)
6. [D. Emergency evacuation](#d-emergency-evacuation)
7. [E. Validation and credibility](#e-validation-and-credibility)
8. [F. Analysis outputs](#f-analysis-outputs)
9. [G. Engineering and platform](#g-engineering-and-platform)
10. [Cross-cutting findings](#cross-cutting-findings)
11. [Documentation drift](#documentation-drift)
12. [Roadmap](#roadmap)
13. [References](#references)

## 1. Method

1. **Requirements** were collected from four kinds of source:
   - the standards for validating evacuation software (ISO 20414, the RiMEA guideline, IMO MSC.1/Circ.1238);
   - Singapore's codes (SCDF *Code of Practice for Fire Precautions in Rapid Transit Systems* §2.2 and §2.5, the LTA *Architectural Design Criteria* §2.2.3);
   - the pedestrian-dynamics literature (Fruin's levels of service, the Weidmann and Seyfried fundamental diagrams, Helbing's social force model, ORCA, Moussaïd et al. on social groups);
   - research on boarding, alighting and dwell time at stations (TU Delft, Nottingham).
2. **First pass**: the code (`Plugins/*/Source`), the tests (`Source/Gam300`) and the docs (`CLAUDE.md`, `Docs/`) were searched for each requirement.
3. **Strict pass**: two independent read-only auditors re-checked every rating.
   - A ✅ stays only if code implements the requirement *as the source defines it* and is wired in and active at runtime (not disabled, not a stub, not only a cost term, not editor-only).
   - Each ❌ or ◐ claim was also challenged by searching for synonyms, assets and Blueprint references.
   - Surprising claims were checked a third time by hand.
4. **Limits**: nothing was built or run. The editor's and the game's MCP servers were offline. Ratings come from reading code, not from watching the simulation.

**Rating key**

| Mark | Meaning |
|---|---|
| ✅ | Implemented as the source defines it, active by default, reachable in the game |
| ◐ | Partly implemented, implemented differently from the definition, or not wired in |
| ❌ | Not implemented |

A ✅ or ◐ with **"caveat"** holds but has been verified only by unit tests or by the docs' own "not yet seen" notes.

## 2. Scorecard

| Area | Items | ✅ | ◐ | ❌ |
|---|---|---|---|---|
| A. Agent movement | 9 | 1 | 5 | 3 |
| B. Behaviour and decisions | 8 | 3 | 1 | 4 |
| C. Transit-station domain | 6 | 1 | 2 | 3 |
| D. Emergency evacuation | 5 | 0 | 0 | 5 |
| E. Validation and credibility | 5 | 0 | 2 | 3 |
| F. Analysis outputs | 7 | 3 | 2 | 2 |
| G. Engineering and platform | 6 | 4 | 2 | 0 |
| **Total** | **46** | **12** | **14** | **20** |

A2 counts as ◐ (avoidance is ✅, passing ◐). B2 counts as ✅ (gantries and lifts are ✅, escalators ◐). G has more items here than in the first pass because its rows were split out.

## A. Agent movement

| # | Requirement | Source | Initial | Verified | Evidence and reason |
|---|---|---|---|---|---|
| A1 | Agents never overlap each other or walls | Helbing social force; ISO 20414 basic tests | ✅ | ✅ caveat | `UCrowdCollisionProcessor` runs after Movement (`CrowdCollisionProcessor.cpp:450-456`), with a wall sweep at `:52`. The tests (`Agents.CollisionWallsAndBodies`, `.CollisionHeadOn`) exercise the pure solver `SolveCrowdCollisions`, not the registered processor. The wall query has a budget (`WallFetchesPerFrame = 128`), and bodies can brush escalator walls by about 20 cm (`Docs/MassCrowd.md`). |
| A2 | Local avoidance and head-on passing | Social force / ORCA; RiMEA counterflow | ✅ | ✅ avoidance / ◐ passing | Mass avoidance is the engine's predictive steering (social-force-like, not ORCA). Passing is on by default (`CrowdLaneTuning.h:791`), but `Passing.*` tests cover only the maths, and the docs say "not seen by eye" (`MassCrowd.md:178-179`). The only end-to-end evidence is PunggolCoast stuck counts, where keep-left (the default) did about twice as badly as keep-right. |
| A3 | Walking speed falls with local density (fundamental diagram) | Weidmann 1993: about 1.34 m/s free, 0 at about 5.4 p/m²; Seyfried 2005; ISO 20414 test 13 | ◐ | **❌** | Density changes only route **cost** (`DensitySpeedShare`, `CrowdRouteChoice.cpp:20-23,47`). Every place that sets desired speed (`BaseControllerProcessor.cpp:207`, `CrowdMovementTask.cpp:73`, `SetWalkSpeedTask.cpp:21`, `CrowdZoneAgentProcessor.cpp:113,126-127`) uses personality, hurry or belt rules. Any slowing in crowds comes from avoidance and is never measured. |
| A4 | Slower walking on stairs and ramps | SFPE: about 0.6–0.8 m/s horizontal on stairs; ISO 20414 stairwell test; RiMEA stairs cases | ◐ | **❌** | Climbing is a route cost only (`ClimbEffortSecondsPerMetre`, `CrowdLaneTuning.h:507`; `CrowdRouteChoice.cpp:54`). Imported stairs (tilted 10 cm boxes) are walked at flat speed. Belts change the speed agents are carried at, not their walking speed. |
| A5 | Speed and body size differ by person (age, mobility, luggage) | Weidmann speed distributions; SFPE | ◐ | ◐ | Personality has `WalkSpeed` (capped at `MaxSpeed`, 2 m/s; `CrowdPersonality.h:60`), `PersonalSpace`, `Pace` and `bDisabled`. There are no age, child, luggage or stroller profiles (listed as not done in `CrowdYield.h` and `MassCrowd.md:339`), and no check against measured distributions. |
| A6 | Bidirectional and crossing flows; lanes form on their own | Helbing lane formation; RiMEA counterflow; Seyfried bidirectional | ✅ | **◐** | Lanes are drawn by hand inside Lane Zones (`CrowdZoneSubsystem`, `Zones.LaneSpreading`) rather than forming from the crowd. Open-floor counterflow relies on avoidance plus keep-left passing and is never measured. Seen in Simulate only on `LaneZoneTest` (`MassCrowd.md:204`); belts "not yet seen in Simulate" (`:231`). |
| A7 | Flow through a bottleneck matches measured values | About 1.3–1.9 persons/m/s through a door (Seyfried, Kretz); RiMEA | ◐ | ◐ (leaning ❌) | `Agents.CollisionGantry` (`CrowdCrushTests.cpp:3124-3160`) is a pure-solver test that only checks agents stream through (46 of 48 through 1.7 m in 20 s). No flow per metre per second is computed anywhere. Gantry capacity is set by rules (Max inside 1, `EntrySpacing` 150 cm), so it can't be compared with door-flow data. |
| A8 | Animated walking agents | Visual credibility (Legion, MassMotion, Pathfinder all animate) | ❌ | ❌ | No AnimToTexture or skeletal-mesh use in CrowdSim; agents are T-pose (`CLAUDE.md`). |
| A9 | Running or pushing under urgency | Helbing et al. 2000 (panic); ISO 20414 | ❌ | **◐** | Hurried agents walk faster, up to 2 m/s (`CrowdMovementTask.cpp:73-75`), and cut into queues (`MassCrowd.md:326`). There is no running gait or physical pushing. |

## B. Behaviour and decisions

| # | Requirement | Source | Initial | Verified | Evidence and reason |
|---|---|---|---|---|---|
| B1 | Route choice by perceived cost, not everyone on the shortest path | Discrete route-choice models; Hoogendoorn & Bovy | ✅ | ✅ caveat | Smart pathing is on by default (`CrowdLaneTuning.h:462`) and covered by `Routes.*` tests; it includes vision limits and reconsidering. `CLAUDE.md` still says "Not yet seen in Simulate or the `.exe`". The vision limit covers only queues and crowds: agents still know the whole layout. |
| B2 | Queuing at gantries, lifts and escalators | Fruin queuing; station design practice | ✅ | ✅ gantry and lift / ◐ escalator | Tests `Zones.Gate`, `.QueueNatural` and `Queue.Directory`; the lift was tried in PIE. Escalator queues only form at the mouth, with no gate. Belts are not seen in Simulate. Gantry Max inside is marked "not yet seen working in Simulate" (`MassCrowd.md:230`). |
| B3 | People behave differently from each other | Agent-based modelling practice | ✅ | ✅ caveat | Hurry, Hesitate and Yield are on by default (`CrowdLaneTuning.h:946,975,1005`). Dwell, Hesitate and Hurry were checked in PIE only through the layout agent and are "not seen by eye" (`MassCrowd.md:302,315,329`). `Yield.Rules` tests are pure maths. The `Sociability` trait is unused. |
| B4 | Social groups: agents walk together, keep together, share a destination | Moussaïd et al. 2010 (55–70 % of pedestrians in groups; V shapes lower the flow); Nicolas & Hassan 2021 | ❌ | ❌ | No group or formation code anywhere. `Sociability` is rolled (`CrowdPersonalityProfile.cpp:25`) and recorded in replays, but its tooltip says "Not used yet." (`ImGuiPersonalities.cpp:53`). |
| B5 | Wayfinding: partial knowledge, signs, getting lost | Wayfinding literature; signage studies | ❌ | ❌ | No signage or mental-map code. Every agent plans on the full navmesh; vision only limits what it sees of queues and crowds. |
| B6 | Activities and service points (ticket machines, top-ups, kiosks, benches) | Station simulation practice (Legion "activities", MassMotion "servers") | ◐ | ◐ | `FCrowdDwellTask` lets agents stop at general places. There are no service objects, no service-time model, and the Queue step is a stub. |
| B7 | Loop and Queue steps in spawner routes | Project's own design | ❌ | ❌ | `ControllerLoopProcessor` and `ControllerQueueProcessor` derive from `BaseControllerProcessor`, whose processor registration is off (`:46`). In `ST_Crowd` these steps only wait. |
| B8 | Urgency from a clock (train about to leave, a deadline) | Station behaviour studies | ❌ | ❌ | Hurry is a hash of the agent's seed and personality, not a clock (`CrowdHurry`, `MassCrowd.md:328`). The only "departure" in the code is the lift's (`CrowdLiftSubsystem.cpp:96`). |

## C. Transit-station domain

| # | Requirement | Source | Initial | Verified | Evidence and reason |
|---|---|---|---|---|---|
| C1 | Trains on a timetable or headway, train doors, platform screen doors | Station simulation research; Nexus platform | ❌ | ❌ | No train, timetable or screen-door symbols in `Plugins/*/Source`. "Headway" appears only as lane spacing (`CrowdLaneTuning.h:496`). The MRT models in `ImportableModels/UXGD` are static meshes at the wrong scale. |
| C2 | Alighting before boarding at doors; dwell time | TU Delft (doors as a bidirectional bottleneck); Nottingham dwell study | ❌ | ❌ | "Boarding" and "alighting" exist only for lift riders (`CrowdLiftRiding.h:18,122`). |
| C3 | Demand over time: peak profiles, surges when trains arrive, an origin–destination matrix | Transport planning practice; SCDF train peak load | ❌ | ❌ | Spawners have only `batchCount`, `spawnDelay` and `spawnDelayVariance` (`SpawnerWaypoint.h:107-113`, jitter at `SpawnerWaypoint.cpp:122`). The only other levers are `bSpawningPaused` and editing spawners by hand or through the MCP mid-run. |
| C4 | Gantries, escalators, lifts and stairs modelled as facilities | LTA ADC; Fruin | ✅ | **◐** | Gantries, escalators and lifts are real facilities. Stairs exist only as tilted boxes from DXF import: no layout-editor type, no stair speed, no zone kind (`ECrowdZoneKind` has only `StandardGate` and `Escalator`, `CrowdZoneTypes.h:35-41`). Their only effect on agents is route cost. |
| C5 | Accessibility: step-free routes, lift priority, PWD checks | SCDF CPFPRTS §2.5 | ✅ | **◐** | Lift priority for disabled agents is set at `WalkToDestinationTask.cpp:288` and ordered at `CrowdQueue.cpp:183` (tests in `CrowdDisabledTests.cpp`). Stairs are no zone kind, so disabled agents **can climb stairs** and step-free routes aren't guaranteed. No §2.5 checks. Lift riding is "not seen in PIE". |
| C6 | Level of service graded by kind of area | Fruin; LTA ADC §2.2.3 | ✅ | ✅ caveat | `FruinScale.cpp:37-39` matches Fruin's walkway, stairway and queuing tables. Escalators are graded as stairways (`HeatmapLayoutSubsystem.cpp:320-327`). Stairs are graded as stairways only if someone places a Density Area over them. Seen in PIE, not in the `.exe`. |

## D. Emergency evacuation

| # | Requirement | Source | Initial | Verified | Evidence and reason |
|---|---|---|---|---|---|
| D1 | Evacuation mode: every agent switches to leaving, chooses an exit, re-plans | ISO 20414; RiMEA; SCDF §2.2 | ❌ | ❌ | Mentioned only as a hypothetical example plugin in `Docs/PluginDevelopment.md:156`. |
| D2 | Pre-movement (reaction) times drawn from a distribution | ISO 20414 tests 1 and 22; RiMEA | ❌ | ❌ | None found. |
| D3 | SCDF checks: platform load at 0.5 m²/person plus one train's peak load; platform cleared in 4 min; 6 min to a point of safety; escalators ≤ 50 % of exit capacity per level | SCDF CPFPRTS §2.2 | ❌ | ❌ | No calculation, scenario or report section. |
| D4 | Facilities can be taken out: closed exits, stopped escalators, lifts out of service | SCDF; fire engineering practice | ◐ | **❌** | `bInService` is honoured (`CrowdLiftSubsystem.cpp:273,343`, `CrowdLift.cpp:93`), but only tests set it false (`CrowdLiftCabinTests.cpp:91`). No UI, layout field or MCP tool sets it; the MCP only reports it (`AgentTools.cpp:135`). Nothing for escalators or exits. |
| D5 | Smoke and fire coupling (FDS) for tenable conditions | SCDF fire-engineering alternative; ISO 20414 | ❌ | ❌ | None found. Reasonable to leave out of an MVP, but it is what the SCDF fire-engineering route requires. |

## E. Validation and credibility

| # | Requirement | Source | Initial | Verified | Evidence and reason |
|---|---|---|---|---|---|
| E1 | Standard verification and validation scenarios (corridor speed, stairs, room through one exit, corners, counterflow, …) | RiMEA test cases; ISO 20414; IMO MSC.1/Circ.1238 | ❌ | ❌ | There are 435 automation tests, but none reproduces a published scenario. "RiMEA" and "20414" appear nowhere in the repo. |
| E2 | Fundamental diagram measured from the simulation and compared with Weidmann / SFPE | Weidmann; Seyfried; ISO 20414 test 13 | ❌ | ❌ | "Weidmann" and "Fundamental" appear nowhere. |
| E3 | Many seeded runs, results reported with their spread | ISO 20414 (stochastic models) | ❌ | ❌ | `run_simulation` with restart (`SimulationTools.cpp:447`) could be scripted through the MCP, but nothing collects results across runs. The report covers one recording. |
| E4 | Model assumptions and parameters documented; a reporting template | ISO 20414 Annex A | ◐ | ◐ | The report's methodology section (`CrowdReportHtml.cpp:600-603`) and version (`:410`) are fixed text plus user text. Agent parameters (speed distributions, personalities) and model limits are not listed. |
| E5 | Repeatable runs | ISO 20414; good practice | ◐ | ◐ (weaker) | Spawner seeds come from `FMath::Rand32()` (`SpawnerWaypoint.cpp:59,156`) and there is no master seed, so two fresh runs differ. Seeding helps only when resuming from a replay, and even that isn't bit-identical. |

## F. Analysis outputs

| # | Requirement | Source | Initial | Verified | Evidence and reason |
|---|---|---|---|---|---|
| F1 | Density maps, LOS grading, cumulative maps | Fruin; industry tools | ✅ | ✅ caveat | Heatmap and report, both from `FDensityProbe`. Seen in PIE, not in the `.exe`. |
| F2 | Flow through gates in persons per metre per minute, graded by flow LOS | Fruin flow LOS | ✅ | ✅ caveat | `CrowdReportBuilder.cpp:601,615-616`; the HTML column is "p/m/min" (`CrowdReportHtml.cpp:694`). The width is the gate plane's, not the measured clear width. Only the walkway flow table is used, even on stairs. The report is "not yet tried in PIE". |
| F3 | Journey times and waiting times | Industry tools | ✅ | ✅ caveat | `CrowdReportTypes.h:230-234`, mean and P95 per route. "Waiting" is any time below 20 cm/s (`WaitingSpeed`), not time spent in a particular queue. |
| F4 | Queue lengths and waits per facility over time | Industry tools (MassMotion, Legion) | ◐ | ◐ | Live state only, through `get_layout`; the report has no queue entries. |
| F5 | Comparing two scenarios (layout A vs B) | Design practice | ❌ | ❌ | No compare or baseline code. |
| F6 | Speed maps, an "experienced density" map, egress-time curve | Legion, Pathfinder outputs; ISO 20414 | ❌ | ❌ | The heatmap has density modes only (`DensityHeatmap.h:100`). |
| F7 | Data export (CSV of trajectories and counts) | Validation and research practice | ❌ | **◐** | `get_metrics` and `run_simulation` return structured JSON (journeys, gates, levels, density grid; `SimulationTools.cpp:459-475`). There is still no CSV or file export from the game. |

## G. Engineering and platform

| # | Requirement | Initial | Verified | Evidence and reason |
|---|---|---|---|---|
| G1 | Scales to station crowds (thousands of agents) | ✅ | ✅ | Mass entities; `testCrowd` level with 10,000 agents; density counting measured at 1.7 ms for 10,000 agents (`CLAUDE.md`). |
| G2 | Layout editing at runtime | ✅ | ✅ | Layout editor, undo, save and load. |
| G3 | CAD / floorplan import | ✅ | ✅ caveat | DXF and picture import (SiteImport). Checked headless and in-game on `PunggolCoast.dxf`; not yet tried on a real station drawing or in the `.exe`. |
| G4 | Replay and review | ✅ | ◐ | Built and unit-tested; "not yet checked hands-on in PIE or the `.exe`" (`CLAUDE.md`). |
| G5 | Automation / scripting interface | ✅ | ✅ caveat | Layout agent MCP server; tested in `-game`, not in the `.exe`. |
| G6 | Works in the standalone packaged `.exe` (the project's own target) | ◐ | ◐ | `Packaged/Development/Windows/Gam300.exe` and `Packaged/Release/Windows/Gam300.exe` are dated 2026-11-30. There is no record of a hands-on test, and the open `.exe` items in `CLAUDE.md` are unresolved. |

## Cross-cutting findings

### Proven only by unit tests

The project targets a packaged `.exe`. These ✅ features are verified only by tests of pure functions, or by their docs' own "not yet seen" notes:

| Feature | What is verified | What is not |
|---|---|---|
| Collision (A1) | The pure solver `SolveCrowdCollisions` | The registered processor in a running world |
| Passing (A2) | The `CrowdPassing` maths | That passing helps in a run (keep-left measured worse than keep-right) |
| Belts and escalator etiquette (A6, B2) | The maths; one MRTStation measurement | "Not yet seen in Simulate" |
| Gantry Max inside (B2) | `Zones.Gate` tests | "Not yet seen working in Simulate" |
| Dwell, Hesitate, Hurry (B3) | Layout-agent counts in PIE | "Not seen by eye" |
| Yield (B3) | `Yield.Rules` maths | The processor's effect |
| Smart pathing (B1) | `Routes.*` tests | "Not yet seen in Simulate or the `.exe`" |
| Lift riding (B2, C5) | `Lift.*` tests; headless runs | "Not seen in PIE" by eye |
| Replay (G4) | Data, layout, gates, heatmap tests | PIE, `.exe` |
| Analysis report (F1–F3) | Unit tests | PIE, `.exe` |

### The movement model is not the literature's model

The behaviour layer is rich: routes, queues, personalities. The physical layer underneath it differs from the research model in three ways:

- walking speed does not slow with density (A3);
- walking speed does not slow on stairs (A4);
- bottleneck flow is set by spacing rules, not emergent (A7).

So densities, flows and journey times that the heatmap and report show cannot yet be trusted against Fruin or SCDF numbers. Fixing these comes before any validation claim.

### Personality traits that do nothing

`Sociability` is rolled, saved and replayed, but nothing reads it. It is the natural hook for social groups (B4).

## Documentation drift

These statements in `CLAUDE.md` and `Docs/` were out of date (corrected on this branch, 2026-12-15):

| Where | Says | Actually |
|---|---|---|
| `CLAUDE.md`, Packaging | "Last packaged 2026-09-28" | Development and Release builds in `Packaged/` are dated 2026-11-30 |
| `CLAUDE.md`, Lift | Lift-stop queue priority: "nothing asks it yet" | Set at `WalkToDestinationTask.cpp:288`, ordered at `CrowdQueue.cpp:183` |
| `Docs/MassCrowd.md:67` | Nervousness unused | Used by Hesitate (`CrowdHesitate`) |

## Roadmap

In order of value for an MRT crowd-analysis tool. Each item names the gaps it closes.

1. **Movement that matches the literature** (A3, A4, A7, E2)
   - Set each agent's walking speed from local density. The data exists: `FCrowdDensityField` is already sampled every 0.5 s for route choice.
   - Add a stair and ramp speed factor.
   - Add automated tests that measure the speed–density curve on a corridor and flow through a door, compared against Weidmann and the 1.3–1.9 p/m/s range.
2. **Stairs as a real facility** (C4, C5, C6, A4)
   - A stairs zone kind that disabled agents' `BlockedZones` can exclude.
   - Stairway grading without a Density Area.
   - A layout-editor type.
3. **Trains and demand** (C1, C2, C3, B8)
   - A train object with arrivals by timetable or headway, doors and screen doors.
   - Alighting before boarding at doors, and dwell time.
   - Spawners driven by demand profiles and train arrivals, and a deadline for hurry.
4. **Evacuation** (D1–D4)
   - An evacuation trigger, pre-movement time distributions and exit choice.
   - Switches to take lifts, escalators and exits out of service.
   - A report section checking SCDF §2.2: the occupant load, the 4 min platform clearance, the 6 min to a point of safety, and the escalator share.
5. **Credibility** (E1, E3, E4, E5, F7)
   - A master seed.
   - A batch-run tool that collects results across seeds, with spread.
   - RiMEA- and ISO-style scenarios as automated tests.
   - Model parameters listed in the report.
   - CSV export.
6. **Hands-on `.exe` test** (G4, G6 and every caveat above) of the features proven only by unit tests.
7. **Realism and outputs** (A5, A8, B4, B5, B6, B7, F4, F5, F6)
   - Social groups through `Sociability`.
   - Age and luggage profiles.
   - Animation.
   - Service points such as ticket machines.
   - Finishing the Loop and Queue steps.
   - Queue-over-time charts, scenario comparison, speed maps and an egress curve.

## References

- [ISO 20414:2020 — Fire safety engineering — Verification and validation protocol for building fire evacuation models](https://www.iso.org/standard/78348.html); [ISO/DIS 20414 draft (test list sample)](https://cdn.standards.iteh.ai/samples/78348/ed034ab6d52a4736ad4e606950822f50/ISO-DIS-20414.pdf)
- [Guideline for Crowd Evacuation Simulation — Validation of a Pedestrian Simulator with RiMEA Test Scenarios](https://scitepress.org/Documents/2015/54367)
- [A Comparison of Microscopic Pedestrian Simulation Models based on RiMEA Test Cases (SNE 25(1))](https://sne-journal.org/sne-volumes/volume-25/sne-251-articles/a-comparison-of-microscopic-pedestrian-simulation-models-based-on-rimea-test-cases)
- [Pedestrian and Evacuation Dynamics wiki — Test cases](https://ped.fandom.com/wiki/Test_Cases)
- [SCDF CPFPRTS clause 2.2 — Determination of exit requirements](https://www.scdf.gov.sg/fire-safety-services-listing/cpfprts-2022/table-of-content/chapter-2---station-means-of-escape/clause-2.2-determination-of-exit-requirements/)
- [SCDF CPFPRTS clause 2.5 — Special requirements for persons with disabilities](https://scdf.gov.sg/cpfprts/table-of-content/chapter-2/clause-2.5)
- [LTA Architectural Design Criteria, Section 2](https://www.lta.gov.sg/content/dam/ltagov/industry_innovations/industry_matters/development_construction_resources/architectural_standards/pdf/ADC%20Section%202_Architectural%20Design%20Requirements.pdf)
- [Moussaïd et al. (2010), The walking behaviour of pedestrian social groups and its impact on crowd dynamics](https://researchwith.njit.edu/en/publications/the-walking-behaviour-of-pedestrian-social-groups-and-its-impact-/)
- [Nicolas & Hassan (2021), Social groups in pedestrian crowds: review](https://pdf.arxiv.org/pdf/2107.13293)
- [Generating pedestrian trajectories consistent with the fundamental diagram](https://www.ncbi.nlm.nih.gov/pmc/articles/PMC4395447/)
- [Properties of pedestrians walking in line — fundamental diagrams](https://arxiv.org/pdf/1111.5708)
- [TU Delft — alighting and boarding as a bidirectional bottleneck flow](https://repository.tudelft.nl/file/File_c8aabef2-a2df-421a-9237-c201bf99df16?preview=1)
- [Nottingham — Modelling and simulation of rail passengers to evaluate methods to reduce dwell times](https://eprints.nottingham.ac.uk/36441)
- [Dwell-time modelling review (Urban Rail Transit, Springer)](https://link.springer.com/article/10.1007/s40864-021-00162-7)

Weidmann (1993), Seyfried et al. (2005), Fruin (1971), Helbing & Molnár (1995) and Helbing et al. (2000) are cited from the literature; their values above are approximate and not taken from opened pages.
