---
title: 'Ground painted and blended'
description: 'Grass into gravel, by weights painted in Blender'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p0-ft-j136a-terrain
    references:
        - p6-ep-j136-ground-plants-and-water
        - p4-ft-j142-footsteps-by-surface
        - p3-ft-j152-wheeled-vehicles
---

Several materials on one ground, painted, each running into the next (asked for by the user, 2026-12-27).

<!--more-->

## What remains

- **Weights in images,** half a metre a texel to begin with, and [not on the vertices](../../../terrain.md#materials).
  A tile lists eight materials at most, each of the [library's](../../../rendering.md#the-material-library).
- **A ground program:** the three strongest at a pixel, the fourth's weight taken from each so that none jumps,
  blended by their relief. It picks a texture by the pixel, so its index is non-uniform, as the `slots` fixture's is.
- **Slopes:** the two nearest projections where the ground is steep, one where it is flat.
- **First weights** by slope and height, in the terrain file, with paint over them.
- **Painted in Blender** as an image, or written by an erosion tool.
- **Joins:** edge texels the same in both tiles at every level. The cook refuses a material that crosses into a tile
  that does not list it, naming both.
- **Streaming its textures:** the level wanted worked out from metres a repeat. Today a program that projects has
  every level held.
- **The surface's name:** the strongest material of each square, in the collision shape, for
  [footsteps](../audio-and-animation/p4-ft-j142-footsteps-by-surface.md) and
  [wheels](../simulation/p3-ft-j152-wheeled-vehicles.md).

**Done when** the sample has grass, gravel, rock and a track painted in Blender, no seam at a join, a cast that names
the surface under a wheel, and its cost measured at 1440p with three materials and with four, on the flat and on a
slope.
