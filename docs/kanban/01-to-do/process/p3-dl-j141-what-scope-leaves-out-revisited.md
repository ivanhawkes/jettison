---
title: 'What scope leaves out, revisited'
description: 'Each Out row judged for a full engine'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references: null
---

The rows [scope](../../../scope.md) marks Out only because no game asked, judged again now that the aim is a full
engine.

<!--more-->

## Why

The first verdicts were made for one space game. On 2026-12-27 the user set the aim higher: a fully fledged, highly
capable and performant engine, for more games than Manifest. "No consumer needs it" is no longer a reason to rule a
thing out, only to build it later. The rendering rows were changed that day
([J133](../../00-epics/rendering/p4-ep-j133-decorated-station-interiors.md) to
[J140](../../03-done/rendering/p6-ft-j140-motion-blur-and-lens-flares.md)); these are the rest.

## Recommended

| Row | Recommended | Why |
| --- | --- | --- |
| Ragdoll | In, after [joints](../../03-done/simulation/p2-ft-j143-joints-between-bodies.md) | Jolt has the constraints; a fall need not be the same on every machine if only the picture has it |
| Crowds of animated characters | In | A few dozen at most today; a station's concourse wants hundreds |
| Wind and water as forces | In, with [water](../../02-in-progress/rendering/p6-ft-j136e-water.md) | They act on the simulation, so they have to be the same on every machine |
| Root motion | Reframed | Animation still may not move the simulation; the cook could take the motion out of a clip for the controller to follow |
| VR | Out for now | Two views at a high rate change every budget; worth it only for a game made for it |
| Deferred shading, virtual shadow maps, ozz-animation | Out | Each has something better in its place already |
| Native plugins for mods | Out | Not safe to run, whatever the engine's aim |
| Animation authoring tools | Out | Blender and Unreal do it (the user's) |
| Storefronts | Out | A game's own |
| Containers, allocators | Deferred | On measurement, which a performant engine asks for more, not less |

## Taken

- Footsteps by surface, by the user on 2026-12-27: [J142](../../03-done/audio-and-animation/p4-ft-j142-footsteps-by-surface.md).
- Animation state machines ([J155](../../03-done/audio-and-animation/p3-ft-j155-animation-state-machines.md)) and navigation
  meshes ([J156](../../03-done/simulation/p3-ft-j156-navigation-meshes.md)), the same day; and streaming an open world, as a
  [design](../../03-done/process/p2-dl-j154-streaming-a-world-designed.md) first.
- Cloth on characters, by the user on 2026-12-29: [J204](../../00-epics/characters/p0-ep-j204-cloth-on-characters.md).
- Ruled out by the user on 2026-12-27: visual scripting. Whoever extends a game writes Rust or C
  ([scripts](../../../scripts.md)).

## Waiting on the user

Which of the rest to take. Each one taken gets a card of its own, and its row in scope becomes Open.
