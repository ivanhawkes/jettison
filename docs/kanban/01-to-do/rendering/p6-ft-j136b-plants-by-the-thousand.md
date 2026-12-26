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
        - p6-ft-j136a-terrain
        - p6-ft-j136c-cut-out-leaves-by-meshlets
    references:
        - p6-ep-j136-ground-plants-and-water
---

Grass, bushes and trees over ground, too many to be entities.

<!--more-->

## What stands in the way

Every draw is an entity's, collected on the CPU, and every instance a ray may hit is written again each frame ([ray
tracing](../../../rendering.md#ray-tracing)). That holds for ten thousand; a meadow is a hundred times it.

## What remains

- **Placement** by masks, slope and a seed, worked out on the GPU by patch, the same every run.
- **Drawing** with no record a plant on the CPU, culled on the GPU as the meshlets are.
- **Wind** in the vertex stages, one field over the whole scene that leaves, grass and particles share. The same
  function gives last frame's position for the motion, and runs in the prepass and the shadows as in the opaque pass.
- **Rays:** the nearest plants alone, still. Their shadow start allows for the sway.
- **What the player touches**, a felled tree or a trodden bush, becomes an entity.

**Done when** a meadow with a wood behind it is drawn within a budget set beforehand, sways with no trails, and is the
same to the byte every run.
