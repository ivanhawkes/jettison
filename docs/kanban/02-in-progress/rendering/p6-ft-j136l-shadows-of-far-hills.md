---
title: 'Shadows of far hills'
description: 'A low sun past the 2 km that rays reach'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136g-ground-in-many-tiles
    references:
        - p6-ep-j136-ground-plants-and-water
---

A mountain that shades the valley, from further off than the sun's rays are traced.

<!--more-->

## Built

[As built](../../../rendering.md#shadows-of-far-hills).

- **The cook** writes each cluster's mean heights in the terrain's index, 64 by 64 squares, and `Geometry::ReliefOf` makes one field of them, of 512 a side at
  most: 16 m a square over 8 km.
- **The map** (`Render::FarHills`): the height below which a square is in shadow, and how far off its hill is. It is made by lines away from the sun on the CPU,
  a sixteenth a frame as the sun moves, for where the sun will be.
- **What is shaded:** every lit surface by its own height, particles, smoke, what a mirror's ray meets, and the haze in a light shaft.
- **By the cascades** it is the same map and the same lookups, one or two for each surface, from 320 m on, so as cheap.
- **One level and no switch**, since it is cheap, and it costs nothing where no hill shades another.

**Decided** ([rendering](../../../decisions.md#rendering)): lines on the CPU and not a march on the card; the mean height and not the highest; the light of two maps
mixed and not their heights.

**Met,** by the `render` suite on lavapipe, by rays and by the cascades:

- With the sun at 3 degrees a hill 6 km off along its way shades the plain and the foot of a tower on it, whose top is lit.
- No line where the rays or the cascades end: all of the plain is dark from 900 m to 4 km, looked at every 3%.
- As the sun sinks the shadow comes over a place evenly. In the film the most pixels to change by a frame are 520, and 552 without these shadows.
- No reference view it might have reached moved, of the 14 drawn.

**The making of a part** takes some 0.1 ms of one core a frame while the sun moves, 3 ms for all of it at once, on a busy machine.

## What remains

- **What it costs the card**, which is not measured: both cards were kept for other work on 2026-12-30. Owed at 1440p on the RTX 5060 Ti, on a quiet machine: the opaque
  pass of the ground sample at sunset, on terrain 8 km across, with the `relief` lines in its index and without them, by `--benchmark 300`, in turn. The CPU's share again, too, by the
  case "Far hills benchmark" in Release (`--no-skip`).

**Done when** at sunset a hill 5 km off shades the plain and a tower on it, with no line where the rays end, for 0.1
ms at most.

## Left out

- **Haze outside the light shafts' grid, and a planet's air,** are lit as if there were no hill: they would have to ask the map many times along a way.
- **Only the ground casts,** and only a scene's first terrain. A far bridge, wood or landform throws nothing past the rays.
- **Terrain cooked before** has no relief, and so no such shadow until it is cooked again.
