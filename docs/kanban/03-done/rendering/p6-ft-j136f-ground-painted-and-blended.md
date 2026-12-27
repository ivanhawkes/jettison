---
title: 'Ground painted and blended'
description: 'Grass into gravel, by painted weights and relief'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: '2026-12-27'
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

The second step of the [terrain design](../../../terrain.md): [the paint, its files and its
rules](../../../terrain.md#the-paint).

- **The cook** reads a grey mask a material and the terrain file's rules by slope and height, and writes each tile a
  material and one or two images of weights. A stroke cooks no model, and the edges two tiles share are the same bytes at
  every level.
- **The `ground` program** blends the three strongest materials at a pixel by their relief, on the two nearest
  projections where it is steep and one where it is not. The blend is one function that knows nothing of the camera
  (`include/ground.glsl`), and its `fourth` variant blends four.
- **A material says how it is laid** in one parameter, `ground`: metres a repeat, and metres of relief.
- **Its textures stream** by metres a repeat (`ProgramTexture::repeats`), and a ray that hits the ground reads its
  strongest material.
- **The surface's name** is in the collision a square, through the cast a wheel or a foot makes
  ([surfaces](../../../physics.md#surfaces)).
- **The [ground sample](../../../sample-game.md#the-hills)** has grass, dirt, rock on the steep, a gravel track to the top of the hill, and
  its proving ground still on the grid. The walker's steps have a sound for each.

**Decided** ([rendering](../../../decisions.md#rendering)):

- Weights are kept as they are and not encoded in blocks, for encoding put two tiles 67 of 255 apart on their join.
- What crosses into a tile is listed there by the cook, where the design had it refused. More than eight is refused.
- Rules come before all paint, whatever the order of the materials.

**Met:**

- Two tiles' weights are the same to the byte on their join at every level, and paint cooks only the ground it is on and
  what it meets (`cook`).
- A cast under each of the rover's wheels names the grid's earth, gravel, grass and rock, and the walker's stroll is heard
  crossing from earth to gravel (`sample-ground`).
- Grass into gravel, beside the same weights with no relief: with it the stones stand among the tufts, and without it
  the two fade through one another. The `ground-track` reference view holds it.
- The cost at 1440p with one material, three and four, on the flat and at 45 degrees, is
  [measured](../../../terrain.md#measured), roughly.

**Left:** the cost was [taken again](../../../terrain.md#measured) on a quiet machine on 2026-12-28; the first figures were too low, for the script's picture cut each run short. The far hills show the rock's
repeat, 4 m, until [J136h](p6-ft-j136h-ground-seen-from-far-off.md)'s far colour, and grass is one even green from
afar. The sample's masks are a script's, as its heights are; painting them in Blender waits for
[J136q](p6-ft-j136q-ground-made-in-blender.md).
