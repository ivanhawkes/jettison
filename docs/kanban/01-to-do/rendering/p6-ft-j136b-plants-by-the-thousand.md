---
title: 'Plants by the thousand'
description: 'Grass and trees placed and swayed on the GPU'
date: '2026-12-27'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p4-ft-j133e-pot-plants
        - p0-ft-j136a-terrain
        - p6-ft-j136c-cut-out-leaves-by-meshlets
        - p6-ft-j136f-ground-painted-and-blended
    references:
        - p6-ep-j136-ground-plants-and-water
---

Grass, bushes and trees over ground, too many to be entities.

<!--more-->

## What stands in the way

Every draw is an entity's, collected on the CPU, and every instance a ray may hit is written again each frame ([ray
tracing](../../../rendering.md#ray-tracing)). That holds for ten thousand; a meadow is a hundred times it.

## What remains

- **Density** painted as a grey mask, as the ground's materials are, or taken from a material's weight, so that
  painting gravel lays pebbles. A layer names its models, spacing, sizes, and limits of slope and height. The
  [add-on](../../../terrain.md#ground-made-in-blender) paints it and shows it as a tint.
- **Placement** worked out by whole numbers from a seed, the layer and the square of ground, never from the camera:
  the same on every machine.
- **Drawn only** (grass, pebbles, leaves): placed on the GPU about the camera. A server knows nothing of it, and a
  player may thin it out.
- **Solid** (boulders, logs, trunks; as a guide 10 cm and up): placed by the cook into the cluster's definition, so
  that a server has them, a compound a tile. Named by layer, square and number, so that repainting one place renames
  nothing elsewhere ([J160](../../03-done/simulation/p1-ft-j160-authored-things-known-by-name.md)). A felled one becomes an
  entity; how it leaves the compound is to be settled here.
- **Colour** tinted by the far colour ([J136h](../../03-done/rendering/p6-ft-j136h-ground-seen-from-far-off.md)).
- **Drawing** with no record a plant on the CPU, culled on the GPU as the meshlets are.
- **Wind** in the vertex stages, one field over the whole scene that leaves, grass and particles share. The same
  function gives last frame's position for the motion, and runs in the prepass and the shadows as in the opaque pass.
- **Rays:** the nearest plants alone, still. Their shadow start allows for the sway.

**Done when** a meadow with a wood behind it is drawn within a budget set beforehand, sways with no trails, and is the
same to the byte every run; a stroke of gravel brings its pebbles; and a server and a client agree where every boulder
is.
