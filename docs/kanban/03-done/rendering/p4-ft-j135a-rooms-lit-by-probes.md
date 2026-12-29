---
title: 'Rooms lit by probes'
description: 'A room has its own indirect light, not the sky'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-29'
    due: null
    dependencies:
        - p4-ft-j133a-two-rooms-to-light-and-dress
    references:
        - p4-ep-j135-bounced-light
---

A grid of probes in a room, each holding the light that arrives there from every side.

<!--more-->

## Design

Settled on 2026-12-29 from the code and from Majercik et al., "[Dynamic Diffuse Global Illumination with Ray-Traced Irradiance Fields](https://jcgt.org/published/0008/02/01/)" (JCGT 2019) and
"[Scaling Probe-Based Real-Time Dynamic Global Illumination for Production](https://jcgt.org/published/0010/02/01/)" (JCGT 2021). No engine's source was read.

- **A volume** is an entity's `probes: {spacing, margin}` with the box its transform is, as a `room` has. The grid has whole cells as near the spacing as fit, and a probe in the middle of each: a room's box goes from wall to
  wall, so no probe starts in one. It moves with what it is of, and turns, as its light is kept by its own axes.
- **A probe** has two square tiles, the sphere folded flat: the light over pi on a surface that faces each way, 6 x 6, and the mean and mean square of how far off what it meets is, 14 x 14, each with an edge a texel broad for filtered reads.
  In two atlases of half floats.
- **A place** reads the eight probes about it, each by how near it is, whether it is before the surface, and how much of the place it sees by its distances (Chebyshev's inequality), from a little off the surface.
  One that sees the backs of things by more than a quarter of its rays stands in a wall, and counts for nothing. Moving a probe out of what swallows it, as the second paper does, is left until a room needs it.
- **They are filled by rays,** 128 a probe and step, each lit where it ends as a reflection's hit is: by the lamps with their shapes, the sun, what glows, and the sky where it meets nothing. A step reads the last
  one's probes where its rays end, so each is a bounce more: twelve whole ones and then the mean of 36. A frame does 512 probes at the most.
- **A lamp's own fitting** glows as brightly as the lamp shines, and would be counted twice: what glows within 2 cm of a lamp's shape brings nothing.
- **As a scene loads,** once its models are in, behind the fade that waits for them; and again by the console's `fill_probes`. What is shown stays till the new is whole.
- **Between two volumes** the deeper has the place, and both have where the two are as deep to within the margin; past a box's edge its light gives way to the sky's over the margin.
- **A device with no ray queries** keeps the sky, as today.
- **One level.** It is read by every pixel at one cost, and filled once. The two levels are [J135b](../../01-to-do/rendering/p4-ft-j135b-probes-kept-up-by-rays.md)'s, by its rays a frame; it goes on from the last step where this stops.

## What was built

- **`probes` on an entity**, and the store, the filling and the reading of them: [rooms lit by probes](../../../rendering.md#rooms-lit-by-probes) says how each works. Everything lit takes their light by the one way in that
  [a wood's own light](p4-ft-j177-a-woods-own-light.md) made, rough mirrors past the glossy reflections' reach among them.
- **The two rooms have a volume each**, and two scenes show the rest: `scene/red-wall.yaml` and `scene/lit-and-dark.yaml`, both reference views.
- **A path-traced reference**, `scripts/red-wall-reference.py`, which builds its room from the scene's own file.

What was settled, and why, is in the [decisions](../../../decisions.md#rendering).

## What it found

- **Occlusion darkened a second time** what the probes had already found dark: a white corner had two thirds of its light. It is now weighed by the surface's colour.
- **The code that reads them cost a scene with none** 0.3 ms, for the registers it takes. It is compiled in only for a scene with a volume.
- **A probe a centimetre from the tall box** of the red-wall scene leaves a faint zigzag in the light on its front, to be seen at four times its size and not at its own. Not mended.
- **The corridor's lining lets the hull behind it show** at one corner of a bay, on the right by the door. It was always there, and in the dark.

## Left out

- What a ray that meets nothing sees, a sharp mirror's among them, is the sky.
- Caves and tunnels ([J136i](p6-ft-j136i-cliffs-holes-and-caves.md)) can have a volume, and none does: a volume there has not been tried.
- The filling in the cook, for a device with no ray queries.

## Exit criterion, met

- **The red wall shows on its neighbours**, and the room is within 6.5% of Cycles' in the mean, a pixel, and 4.2% without occlusion. The far corners have 0.86 of its light, the shadow behind the tall box 0.90.
- **A lit and a dark room share a wall 0.1 m thick with no leak**: the dark one's brightest pixel is 1 of 255. In the `render` suite too, with a volume each and one over both. A margin three times the wall's thickness let 15 of 255
  through along a few centimetres of the ceiling.
- **The lounge needs no fill lamps.** Its ceiling and the walls turned from its lamps are lit.
- **The cost is measured**, roughly, as the machine was not quiet: reading 0.4 to 1.1 ms at 1440p on an RTX 5060 Ti, **over the 0.3 ms asked for**; filling 0.21 ms a frame for 48 frames; 7.5 KiB a probe, 4.2 MiB for both rooms.

**Feature doc:** [rooms lit by probes](../../../rendering.md#rooms-lit-by-probes).
