# CROWDCRUSH

A real-time, interactive crowd-control and pedestrian-flow simulator for MRT
(metro) stations, built in Unreal Engine 5.

## What it is

CROWDCRUSH lets you rapidly prototype a station layout and immediately see how
crowds move through it and how crowd-control measures perform. You edit the
geometry and the interventions **while the simulation is running**: draw and
move walls, platforms, fare gates, stairs, barriers and exits directly in our
editor and watch the crowd re-flow and the congestion heatmaps update in real
time.

## Why

Existing tools (MassMotion, Legion, Viswalk) require modeling geometry
externally, importing it, configuring a scenario, running an offline batch
simulation, then analyzing the results, which is a slow loop. CROWDCRUSH collapses that
loop. **Edit and see instantly** is the core idea, and it drives both the
architecture and the UX.

## How it works

- **Custom in-app layout editor.** A standalone tool with an in-app 3D editor:
  no CAD import, no Unreal Editor needed. Place, move, resize and delete station
  elements across multiple levels; set pedestrian sources, sinks and goals;
  save, load and compare alternative layouts side by side.
- **One unified agent-based model.** Every person is an agent with a navigation
  force toward its goal and a social-avoidance force. Realistic flow, queueing
  and congestion emerge from these local rules. The same agent model is designed
  to later carry a physical contact/compression + friction layer, so
  high-density crush behavior emerges from the same agents rather than a
  separate solver.
- **Simulate as agents, analyze as fields.** Each frame the agents are sampled
  onto a grid to produce live density, velocity and congestion heatmaps with
  bottleneck detection. This field layer is designed to extend from congestion
  metrics to crush-risk metrics.
- **Built for scale.** Designed around UE5's Mass Entity framework for large
  agent counts, with navigation data that updates on the fly as the layout is
  edited.

## Goals

**Primary**

1. A fast, intuitive layout editor with a tight edit -> simulate -> observe loop.
2. A general crowd-control simulation: pedestrian flow, queueing, congestion, and
   the effect of interventions (barriers, one-way routing, queue lanes, gate and
   escalator control, entrance metering).

**Secondary**

3. Identifying where dangerous high-density conditions could emerge: the
   transition from normal flow toward crowd crush. Built toward as a later phase.

## Scope

The aim is plausible, illustrative dynamics that react sensibly to geometry and
interventions, **not** physically validated accuracy. This is a design and
prototyping tool, not a research or safety-certification project.

## Status

Early planning. Target: a 6-month project delivered as a series of standalone,
working demo milestones:

1. Core agent navigation in a fixed layout
2. The layout editor with live editing while simulating, plus flow / queueing /
   congestion heatmaps
3. Interactive crowd-control tools with before/after comparison
4. High-density behavior: contact/compression layer and crush-risk
   visualization
5. MRT-specific scenarios (peak boarding/alighting, transfers) and polish

## Team

6 programmers and 1 UX designer.

## Tech

- Unreal Engine 5 (Mass Entity for agents; Niagara considered for field
  visualization)
- C++
- Packaged as a standalone application
