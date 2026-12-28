---
title: 'Rooms lit by probes'
description: 'A room has its own indirect light, not the sky'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p4-ft-j133a-two-rooms-to-light-and-dress
    references:
        - p4-ep-j135-bounced-light
---

A grid of probes in a room, each holding the light that arrives there from every side.

<!--more-->

## What remains

- **One way in** is there: `SurroundingIrradiance` (`light_reach.glsl`) and `SurroundingRadiance` (`lighting.glsl`), which
  [a wood's own light](../../03-done/rendering/p4-ft-j177-a-woods-own-light.md) made. A ray that ends at the sky, and a rough mirror past the glossy reflections' reach, read the cube itself still.
- **A probe volume** is an entity: a box and a spacing. Outside every volume the sky serves, as now, and one gives way
  to the next over a margin.
- **Each probe** holds the light arriving and how far off the walls are, so light does not leak through them. To read
  first: Majercik et al., "Dynamic Diffuse Global Illumination with Ray-Traced Irradiance Fields" (JCGT 2019).
- **Caves and tunnels** are its first use out of doors. A [landform](../../../terrain.md#the-grounds-materials-on-a-model) laid of the ground has a share of the sky a corner, worked out by the cook, and so is dark
  inside; what goes in, a rover or a walker, and the ground under an overhang, are lit by the whole sky still (J136i).
- **Rough mirrors** past the glossy reflections' reach read the probes too, or a sealed room's walls reflect the
  stars.
- **To settle:** where the probes' light is worked out. By rays as a scene loads is less to build; in the cook also
  serves a device with no ray queries, which otherwise keeps the sky. Recommended: by rays first.

**Done when** a white room with one red wall shows the red on its neighbours, near a path-traced reference from
Blender; a lit room and a dark one share a wall with no leak; the lounge needs no fill lamps; and the cost a frame and
the memory are measured.
