---
title: 'Trees from parts'
description: 'A tree of a few branches placed many times'
date: '2026-12-28'
author: Ivan Hawkes
params:
    completionDate: null
    due: null
    dependencies:
        - p6-ft-j136i-cliffs-holes-and-caves
    references:
        - p6-ep-j136-ground-plants-and-water
        - p6-ft-j136b-plants-by-the-thousand
        - p6-ft-j136d-far-stand-ins-for-plants
---

The first tree, made in Blender, and a wood of it on the sample's hills.

<!--more-->

Asked for by the user, to follow the holes and tunnels (J136i). What others do and which tools there are is in [trees](../../../trees.md).

## What remains

- **One tree** by a script in `scripts/`, the same bytes each run: a trunk, two or three branches with leaves as real triangles, placed
  many times, and a few bones.
- **Its file** keeps the parts apart, each stored once, from Blender's glTF through the cook to the GPU. The engine knows parts,
  places and bones, and not what made them.
- **Drawing** with no record a branch on the CPU, each part by its own [meshlets](../../../rendering.md#drawing-meshlets), culled on the GPU.
- **Wind** by the bones, from the one field the grass bends to, with last frame's place for the motion, and still once the tree is
  small on the screen.
- **A leaf** lets light through, as [J133e](p4-ft-j133e-pot-plants.md) has it: whichever card is first builds that.
- **A trunk is solid.** How trees are placed and named, on a server too, is [J136b](p6-ft-j136b-plants-by-the-thousand.md)'s, of which this takes what a
  tree needs.
- **Shadows:** a tree casts one, by rays and by maps, at a cost measured first.

**Done when** the rover drives through a wood of a thousand such trees and is stopped by a trunk, they sway with no trails, a tree's parts are
stored once, and the wood is drawn within a budget set beforehand. Far off is J136d's, whose test tree this is.
