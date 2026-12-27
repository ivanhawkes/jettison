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

- **One grey mask a material,** half a metre a texel to begin with, each laid over those before it, painted in
  Blender or written by an erosion tool. The cook makes the weights, which always add up to one. A tile lists eight
  materials at most, each of the [library's](../../../rendering.md#the-material-library).
- **The blend is one function** in an include: a place and how fast it changes over the screen go in, a surface
  comes out, and it knows nothing of the camera. Whatever needs the camera stays outside it.
- **Relief in the colour's alpha,** its depth in metres a parameter of the material. The cook warns of a material
  with none.
- **A repeat divides the tile's size,** so that a texture runs on across a join.
- **Quick texture settings** for a watch: a tile's weights took 0.4 s so, and 3.8 with the usual ones (2026-12-27).
- **A ground program:** the three strongest at a pixel, the fourth's weight taken from each so that none jumps,
  blended by their relief. It picks a texture by the pixel, so its index is non-uniform, as the `slots` fixture's is.
- **Slopes:** the two nearest projections where the ground is steep, one where it is flat.
- **First weights** by slope and height, in the terrain file, with paint over them.
- **Joins:** edge texels the same in both tiles at every level. The cook refuses a material that crosses into a tile
  that does not list it, naming both.
- **Streaming its textures:** the level wanted worked out from metres a repeat. Today a program that projects has
  every level held.
- **The surface's name:** the strongest material of each square, in the collision shape, for
  [footsteps](../../03-done/audio-and-animation/p4-ft-j142-footsteps-by-surface.md) and
  [wheels](../simulation/p3-ft-j152-wheeled-vehicles.md).

**Done when** the sample has grass, gravel, rock and a track painted in Blender, no seam at a join, a cast that names
the surface under a wheel, grass into gravel judged by eye beside the same weights with no relief, and its cost
measured at 1440p with three materials and with four, on the flat and on a slope.
