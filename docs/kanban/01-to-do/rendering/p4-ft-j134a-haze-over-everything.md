---
title: 'Haze over everything'
description: 'One haze for surfaces, glass, sprites and rays'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies: null
    references:
        - p4-ep-j134-fog-and-light-shafts
        - p4-ft-j27-rendering-not-yet-placed
---

One haze by distance and height, over everything the frame shows, and a planet's air over what stands in it.

<!--more-->

## The design

- **As authored**, a scene's haze is a `haze` record on an entity: its light in nits by colour, the share it stops a metre
  (its density) where the entity is, and the metres over which it thins by e up the entity's own Y, none for a haze
  alike at every height. A scene has at most one. Hidden with its layer, unlike the sky.
- **The closed form.** The density along a straight way is an exponential, so what a way of length d passes through is
  d (ρ₀ - ρ₁) / (h₁ - h₀), the densities and the heights, in the heights it thins over, being its two ends'; and a series where the
  two are nearly level. The two ends' densities are each taken from the base, so nothing is lost with the camera far
  above it or below it. It gives its light times what it does not let through.
- **One function** (`hazed.glsl`'s `VeilAlong`) gives the light added and the share let through between two points, by the
  scene's haze and by every body's air, the haze before the air. What is shown of anything that adds A and lets t of what is behind it
  through is then T A + I (1 - t): t is 0 for a surface, and what is behind has its own haze already, so the order of draws
  is as it was. A pane that refracts takes its own haze off what it reads of the opaque copy, and is then hazed whole.
- **A planet's air** is `TraceAtmosphere` over the same way, by fewer samples. `planet` lays it over its own surface, as
  before, which its descriptor says and the pass knows by its object ID; a body drawn by any other program had none, and now has it.
- **The pass** stands after the depth's copy, which it reads, and so after the glossy reflections and before the opaque
  copy; then what is transparent, the temporal resolve and the bloom. Its frame draws what is transparent in a pass of its own, as
  one with glossy reflections does. It blends, reads no colour and leaves the alpha, which is the resolve's.
- **A particle** is hazed once, at its middle, by its vertices. Hair's fringe is a blended surface.
- **The sky** takes the scene's haze along the whole way: upwards what there is of it, so stars show over a low mist, and all of it level or
  down. A haze alike at every height has no end, and hides the sky. A reflection's ray that meets nothing does the same.
- **None, no cost:** the code is compiled in at the first haze, and that of the air at the first frame with something in one
  (`PipelineCache::FitLights`).
- **Left open for J134b and J134c:** a way from the camera and one from elsewhere are asked for apart, so that a grid
  may answer the first.

## What was built

[Haze](../../../rendering.md#haze) has how it works, what it costs and its limits.

- `HazeComponent` and its scene record, `render/Haze.h`, `haze.glsl`, `hazed.glsl` and `haze.frag`, and the renderer's part in `RendererHaze.cpp`.
- The ground sample's console line [`mist on`](../../../sample-game.md#the-mist).
- The scenes and reference views `haze`, of crates, panes and smoke over a mirror floor, and `tower`, of towers in a planet's air.

**Against the closed form.** The render suite holds the wall, a blended pane, one that refracts, a particle, the sky, a mirror's picture and three boards in a
planet's air to the same sums on the CPU, within two steps of the 8 bits shown. A thousand ways through a haze are held to sums over 200,000 steps.

**With no haze.** Thirteen reference views, five with a planet's air in them, came out the same to the byte as before, and `particles`, `kit` and `effects`
took the same time to a hundredth of a millisecond, roughly.

**What it costs** is nearly all the blending's memory: a program that only writes a constant took 0.123 ms on the RTX 5060 Ti at 1440p, and this one 0.124 (a rough trial).

**Timed** (2027-01-01, [how and what](../../../rendering.md#haze)): the pass is 0.123 ms on the 5060 Ti and 0.063 on the 5070 Ti in `haze.yaml`, 0.081 and 0.045 in `tower.yaml`. **The mark of 0.1 ms is missed** on the 5060 Ti
where every pixel is hazed, by 0.023. `two-rooms` with no haze runs no haze pass: shown by the benchmark's list of passes, not by a build of the commit before.

**In a mirror** the crates fade as they do outside it. Glass and smoke are in no mirror, as before, since a ray meets neither.

## What remains

- **The user's word on the mark:** 0.123 ms against 0.1 on the RTX 5060 Ti, nearly all of it the blending's memory.

**Done when** a row of crates, panes and smoke running into haze fades evenly, and so does its reflection; a tower in
a planet's air is hazed as the ground at its foot is; a scene with no haze is the same to the byte and costs nothing;
and the cost is measured.
